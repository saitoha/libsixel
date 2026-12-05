/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "lookup-policy-fhedt-webgpu-8bit.h"
#if defined(HAVE_WEBGPU)
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "gpu-palette.h"
#include "threading.h"
#include "sixel_atomic.h"

/* The policy owns its representation, cache key and completion protocol.
 * No other lookup can borrow this cache or depend on its table layout. */
static char const *const fhedt_webgpu_8bit_webgpu_chunks[] = {
#include <lookup-policy-fhedt-webgpu-8bit-table-wgsl.inc.h>
#include <lookup-policy-fhedt-webgpu-8bit-wgsl.inc.h>
};

typedef struct fhedt_webgpu_8bit_plan {
    sixel_gpu_lookup_plan_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;
    sixel_mutex_t gate;
    unsigned char palette[768];
    unsigned int count;
    sixel_gpu_lookup_query_kind_t query_kind;
    sixel_lookup_policy_configuration_t configuration;
    size_t workspace_size;
    /* Metal uses shift, refine and dist2. WebGPU also uses a packed table
     * word offset (zero for the raw labels). Vulkan uses shift, refine,
     * dist2, resolution, a table word offset and a byte-compaction flag. */
    uint32_t constants[4];
    uint32_t vulkan_constants[6];
    sixel_gpu_lookup_build_pass_t passes[6];
    size_t pass_count;
    size_t webgpu_size;
    int busy;
    int valid;
} fhedt_webgpu_8bit_plan_t;

typedef struct fhedt_webgpu_8bit_binding {
    sixel_gpu_lookup_binding_interface_t iface;
    sixel_atomic_u32_t ref;
    fhedt_webgpu_8bit_plan_t *plan;
    int finished;
    int rebuild;
} fhedt_webgpu_8bit_binding_t;

typedef struct fhedt_webgpu_8bit_preparer {
    sixel_gpu_lookup_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_mutex_t gate;
    fhedt_webgpu_8bit_plan_t *cached;
    sixel_lookup_policy_configuration_t configuration;
} fhedt_webgpu_8bit_preparer_t;

/* This policy always recycles through its process-wide idle cache. CPU
 * shared-instance settings never disable it. Active bindings retain exclusive
 * workspaces; neither another palette nor another in-flight frame can
 * overwrite them. One idle allocation bounds the retained cache capacity. */

static void
fhedt_webgpu_8bit_recycle(fhedt_webgpu_8bit_plan_t *plan)
{
    (void)plan;
}

static void
fhedt_webgpu_8bit_plan_ref(sixel_gpu_lookup_plan_interface_t *self)
{
    fhedt_webgpu_8bit_plan_t *plan;

    plan = (fhedt_webgpu_8bit_plan_t *)self;
    (void)sixel_atomic_fetch_add_u32(&plan->ref, 1);
}

static void
fhedt_webgpu_8bit_plan_unref(sixel_gpu_lookup_plan_interface_t *self)
{
    fhedt_webgpu_8bit_plan_t *plan;
    sixel_allocator_t *allocator;

    plan = (fhedt_webgpu_8bit_plan_t *)self;
    if (sixel_atomic_fetch_sub_u32(&plan->ref, 1) != 1) return;
    allocator = plan->allocator;
    fhedt_webgpu_8bit_recycle(plan);
    if (plan->workspace != NULL) plan->workspace->vtbl->unref(plan->workspace);
    plan->device->vtbl->unref(plan->device);
    sixel_mutex_destroy(&plan->gate);
    sixel_allocator_free(allocator, plan);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
fhedt_webgpu_8bit_describe(sixel_gpu_lookup_plan_interface_t const *self,
    sixel_gpu_lookup_program_view_t *view)
{
    fhedt_webgpu_8bit_plan_t const *plan;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    plan = (fhedt_webgpu_8bit_plan_t const *)self;
    memset(view, 0, sizeof(*view));
    view->program_format = "webgpu.lookup-rgb8.v1";
    view->logical_name = "fhedt";
    view->query_kind = plan->query_kind;
    view->chunks = fhedt_webgpu_8bit_webgpu_chunks;
    view->chunk_count = sizeof(fhedt_webgpu_8bit_webgpu_chunks) /
        sizeof(fhedt_webgpu_8bit_webgpu_chunks[0]);
    view->ncolors = plan->count;
    view->palette = plan->palette;
    view->palette_size = plan->count * 3U;
    view->constants = plan->constants;
    view->constants_size = sizeof(plan->constants);
    view->workspace_size = plan->webgpu_size;
    view->build_passes = plan->passes;
    view->build_pass_count = plan->pass_count;
    return SIXEL_OK;
}

static void
fhedt_webgpu_8bit_binding_ref(sixel_gpu_lookup_binding_interface_t *self)
{
    fhedt_webgpu_8bit_binding_t *binding;

    binding = (fhedt_webgpu_8bit_binding_t *)self;
    (void)sixel_atomic_fetch_add_u32(&binding->ref, 1);
}

static void
fhedt_webgpu_8bit_binding_unref(sixel_gpu_lookup_binding_interface_t *self)
{
    fhedt_webgpu_8bit_binding_t *binding;
    fhedt_webgpu_8bit_plan_t *plan;

    binding = (fhedt_webgpu_8bit_binding_t *)self;
    if (sixel_atomic_fetch_sub_u32(&binding->ref, 1) != 1) return;
    plan = binding->plan;
    /* An unfinished lease intentionally remains busy; unref cannot certify
     * GPU completion or allow another invocation to overwrite its storage. */
    sixel_allocator_free(plan->allocator, binding);
    fhedt_webgpu_8bit_plan_unref(&plan->iface);
}

static SIXELSTATUS
fhedt_webgpu_8bit_binding_view(sixel_gpu_lookup_binding_interface_t const *self,
    sixel_gpu_lookup_binding_view_t *view)
{
    fhedt_webgpu_8bit_binding_t const *binding;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    binding = (fhedt_webgpu_8bit_binding_t const *)self;
    sixel_mutex_lock(&binding->plan->gate);
    if (binding->finished) {
        sixel_mutex_unlock(&binding->plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    view->workspace = binding->plan->workspace;
    view->needs_build = binding->rebuild;
    sixel_mutex_unlock(&binding->plan->gate);
    return SIXEL_OK;
}

static SIXELSTATUS
fhedt_webgpu_8bit_finish(sixel_gpu_lookup_binding_interface_t *self,
    SIXELSTATUS outcome)
{
    fhedt_webgpu_8bit_binding_t *binding;
    fhedt_webgpu_8bit_plan_t *plan;

    binding = (fhedt_webgpu_8bit_binding_t *)self;
    plan = binding->plan;
    sixel_mutex_lock(&plan->gate);
    if (binding->finished) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    binding->finished = 1;
    if (binding->rebuild) plan->valid = outcome == SIXEL_OK;
    plan->busy = 0;
    /* A completed solve no longer needs the table. Return it while its
     * solution can still own the frozen plan; warm-up keeps capacity pinned. */
    if (outcome == SIXEL_OK) fhedt_webgpu_8bit_recycle(plan);
    sixel_mutex_unlock(&plan->gate);
    return SIXEL_OK;
}

static sixel_gpu_lookup_binding_vtbl_t const fhedt_webgpu_8bit_binding_vtbl = {
    fhedt_webgpu_8bit_binding_ref, fhedt_webgpu_8bit_binding_unref,
    fhedt_webgpu_8bit_binding_view, fhedt_webgpu_8bit_finish
};

static SIXELSTATUS
fhedt_webgpu_8bit_begin(sixel_gpu_lookup_plan_interface_t *self,
    sixel_gpu_lookup_binding_interface_t **result)
{
    fhedt_webgpu_8bit_plan_t *plan;
    fhedt_webgpu_8bit_binding_t *binding;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    plan = (fhedt_webgpu_8bit_plan_t *)self;
    sixel_mutex_lock(&plan->gate);
    if (plan->busy) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    binding = sixel_allocator_calloc(plan->allocator, 1, sizeof(*binding));
    if (binding == NULL) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_BAD_ALLOCATION;
    }
    binding->iface.vtbl = &fhedt_webgpu_8bit_binding_vtbl;
    binding->ref = 1U;
    binding->plan = plan;
    binding->rebuild = !plan->valid;
    fhedt_webgpu_8bit_plan_ref(self);
    plan->busy = 1;
    sixel_mutex_unlock(&plan->gate);
    *result = &binding->iface;
    return SIXEL_OK;
}

static sixel_gpu_lookup_plan_vtbl_t const fhedt_webgpu_8bit_plan_vtbl = {
    fhedt_webgpu_8bit_plan_ref,
    fhedt_webgpu_8bit_plan_unref,
    fhedt_webgpu_8bit_describe,
    fhedt_webgpu_8bit_begin
};

static void
fhedt_webgpu_8bit_ref(sixel_gpu_lookup_preparer_interface_t *self)
{
    fhedt_webgpu_8bit_preparer_t *preparer;

    preparer = (fhedt_webgpu_8bit_preparer_t *)self;
    (void)sixel_atomic_fetch_add_u32(&preparer->ref, 1);
}

static void
fhedt_webgpu_8bit_unref(sixel_gpu_lookup_preparer_interface_t *self)
{
    fhedt_webgpu_8bit_preparer_t *preparer;
    sixel_allocator_t *allocator;

    preparer = (fhedt_webgpu_8bit_preparer_t *)self;
    if (sixel_atomic_fetch_sub_u32(&preparer->ref, 1) != 1) return;
    allocator = preparer->allocator;
    if (preparer->cached != NULL)
        fhedt_webgpu_8bit_plan_unref(&preparer->cached->iface);
    sixel_mutex_destroy(&preparer->gate);
    sixel_allocator_free(allocator, preparer);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
fhedt_webgpu_8bit_prepare(sixel_gpu_lookup_preparer_interface_t const *self,
    sixel_lookup_execution_request_t const *request,
    sixel_gpu_device_interface_t *device,
    sixel_gpu_lookup_plan_interface_t **result)
{
    fhedt_webgpu_8bit_preparer_t *preparer;
    fhedt_webgpu_8bit_plan_t *plan;
    sixel_palette_entries_view_t entries;
    sixel_gpu_palette_request_t admission;
    size_t r, cells;
    char const *format;
    SIXELSTATUS status;

    if (request == NULL || device == NULL || result == NULL ||
            request->working_palette == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = (fhedt_webgpu_8bit_preparer_t *)self;
    if (preparer->configuration.kind != SIXEL_LUT_POLICY_FHEDT)
        return SIXEL_LOGIC_ERROR;
    format = device->vtbl->program_format(device);
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->colorspace != SIXEL_COLORSPACE_SRGB ||
            format == NULL || strcmp(format, "webgpu.lookup-rgb8.v1") != 0) {
        return SIXEL_FEATURE_ERROR;
    }
    if (request->query_kind != SIXEL_GPU_LOOKUP_QUERY_BYTE &&
            request->query_kind != SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL) {
        return SIXEL_FEATURE_ERROR;
    }
    if (request->ncolors < 1 || request->ncolors > 256) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = request->working_palette->vtbl->get_entries(
        request->working_palette, &entries);
    if (SIXEL_FAILED(status)) return status;
    if (entries.depth != 3 || entries.entries == NULL ||
            entries.entry_count < request->ncolors ||
            entries.entries_size < request->ncolors * 3U) {
        return SIXEL_BAD_ARGUMENT;
    }
    preparer = (fhedt_webgpu_8bit_preparer_t *)self;
    memset(&admission, 0, sizeof(admission));
    sixel_gpu_palette_set_lookup_configuration(&admission,
        &preparer->configuration);
    if (!sixel_gpu_palette_fhedt_is_supported(&admission))
        return SIXEL_FEATURE_ERROR;
    sixel_mutex_lock(&preparer->gate);
    plan = preparer->cached;
    if (plan == NULL || plan->device != device ||
            plan->count != request->ncolors ||
            plan->query_kind != request->query_kind ||
            memcmp(plan->palette, entries.entries, request->ncolors * 3U)) {
        plan = sixel_allocator_calloc(preparer->allocator, 1, sizeof(*plan));
        if (plan == NULL) {
            sixel_mutex_unlock(&preparer->gate);
            return SIXEL_BAD_ALLOCATION;
        }
#if SIXEL_ENABLE_THREADS
        status = sixel_mutex_init(&plan->gate);
        if (SIXEL_FAILED(status)) {
            sixel_allocator_free(preparer->allocator, plan);
            sixel_mutex_unlock(&preparer->gate);
            return status;
        }
#endif
        plan->iface.vtbl = &fhedt_webgpu_8bit_plan_vtbl;
        plan->ref = 1U;
        plan->allocator = preparer->allocator;
        sixel_allocator_ref(plan->allocator);
        plan->device = device;
        device->vtbl->ref(device);
        plan->count = request->ncolors;
        plan->query_kind = request->query_kind;
        plan->configuration = preparer->configuration;
        r = (size_t)plan->configuration.fhedt_resolution;
        cells = r*r*r;
        plan->constants[0] = r == 64 ? 2 : r == 128 ? 1 : 0;
        plan->constants[1] = (uint32_t)plan->configuration.fhedt_refine;
        plan->constants[2] = (uint32_t)plan->configuration.fhedt_use_dist2;
        memcpy(plan->palette, entries.entries, plan->count * 3U);
        plan->webgpu_size = 2U * cells * sizeof(uint32_t);
        plan->pass_count = 3;
        plan->passes[0] = (sixel_gpu_lookup_build_pass_t){
            "fhedt_x", { r * r / 32U, 1, 1 }, { 32, 1, 1 }
        };
        plan->passes[1] = (sixel_gpu_lookup_build_pass_t){
            "fhedt_y", { r * r / 32U, 1, 1 }, { 32, 1, 1 }
        };
        plan->passes[2] = (sixel_gpu_lookup_build_pass_t){
            "fhedt_z", { r * r / 32U, 1, 1 }, { 32, 1, 1 }
        };
        /* Z finishes in the first half. Reuse the second half for
         * packed flags only when queries can refine the seed label.
         * Tile the largest grid across two dispatch dimensions. */
        if (plan->constants[1] &&
                (plan->query_kind != SIXEL_GPU_LOOKUP_QUERY_BYTE ||
                 r != 256)) {
            plan->constants[3] = (uint32_t)cells;
            plan->passes[3] = (sixel_gpu_lookup_build_pass_t){
                "fhedt_pack", { 2048, cells / (2048U * 128U), 1 },
                { 128, 1, 1 }
            };
            plan->pass_count = 4;
        }
        if (preparer->cached != NULL) {
            fhedt_webgpu_8bit_plan_unref(&preparer->cached->iface);
        }
        preparer->cached = plan;
    }
    fhedt_webgpu_8bit_plan_ref(&plan->iface);
    *result = &plan->iface;
    sixel_mutex_unlock(&preparer->gate);
    return SIXEL_OK;
}

static SIXELSTATUS
fhedt_webgpu_8bit_configure(sixel_gpu_lookup_preparer_interface_t *self,
    sixel_lookup_policy_configuration_t const *configuration)
{
    fhedt_webgpu_8bit_preparer_t *preparer;

    if (configuration == NULL ||
            configuration->kind != SIXEL_LUT_POLICY_FHEDT)
        return SIXEL_BAD_ARGUMENT;
    preparer = (fhedt_webgpu_8bit_preparer_t *)self;
    if (preparer->configuration.kind == SIXEL_LUT_POLICY_FHEDT)
        return SIXEL_LOGIC_ERROR;
    preparer->configuration = *configuration;
    return SIXEL_OK;
}

static sixel_gpu_lookup_preparer_vtbl_t const fhedt_webgpu_8bit_vtbl = {
    fhedt_webgpu_8bit_ref,
    fhedt_webgpu_8bit_unref,
    fhedt_webgpu_8bit_prepare,
    fhedt_webgpu_8bit_configure
};

SIXELSTATUS
sixel_lookup_policy_fhedt_webgpu_8bit_new(sixel_allocator_t *allocator, void
    **result)
{
    fhedt_webgpu_8bit_preparer_t *preparer;
#if SIXEL_ENABLE_THREADS
    SIXELSTATUS status;
#endif

    if (allocator == NULL || result == NULL)
        return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = sixel_allocator_calloc(allocator, 1, sizeof(*preparer));
    if (preparer == NULL) return SIXEL_BAD_ALLOCATION;
#if SIXEL_ENABLE_THREADS
    status = sixel_mutex_init(&preparer->gate);
    if (SIXEL_FAILED(status)) {
        sixel_allocator_free(allocator, preparer);
        return status;
    }
#endif
    preparer->iface.vtbl = &fhedt_webgpu_8bit_vtbl;
    preparer->ref = 1U;
    preparer->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &preparer->iface;
    return SIXEL_OK;
}
#endif
