/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "lookup-policy-fhedt-vulkan-8bit.h"
#if defined(HAVE_VULKAN)
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "gpu-palette.h"
#include "threading.h"
#include "sixel_atomic.h"
#include <pthread.h>
/* Readable source: lookup-policy-fhedt-vulkan-8bit.glsl. Its text is fixed so the
 * build-time program matrix covers it; settings travel as constants. */
static char const * const fhedt_vulkan_8bit_vulkan_chunks[] = {
#include <generated-vulkan/lookup-policy-fhedt-vulkan-8bit-shader.inc.h>
};

/* The policy owns its representation, cache key and completion protocol.
 * No other lookup can borrow this cache or depend on its table layout. */

typedef struct fhedt_vulkan_8bit_plan {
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
} fhedt_vulkan_8bit_plan_t;

typedef struct fhedt_vulkan_8bit_binding {
    sixel_gpu_lookup_binding_interface_t iface;
    sixel_atomic_u32_t ref;
    fhedt_vulkan_8bit_plan_t *plan;
    int finished;
    int rebuild;
} fhedt_vulkan_8bit_binding_t;

typedef struct fhedt_vulkan_8bit_preparer {
    sixel_gpu_lookup_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_mutex_t gate;
    fhedt_vulkan_8bit_plan_t *cached;
    sixel_lookup_policy_configuration_t configuration;
} fhedt_vulkan_8bit_preparer_t;

/* This policy always recycles through its process-wide idle cache. CPU
 * shared-instance settings never disable it. Active bindings retain exclusive
 * workspaces; neither another palette nor another in-flight frame can
 * overwrite them. One idle allocation bounds the retained cache capacity. */
static pthread_mutex_t fhedt_vulkan_8bit_idle_gate = PTHREAD_MUTEX_INITIALIZER;
static struct {
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;
    unsigned char palette[768];
    unsigned int count;
    uint32_t constants[4];
    uint32_t vulkan_constants[6];
    int valid;
} fhedt_vulkan_8bit_idle;

static void
fhedt_vulkan_8bit_borrow(fhedt_vulkan_8bit_plan_t *plan)
{
    sixel_gpu_device_interface_t *device;

    device = NULL;
    (void)pthread_mutex_lock(&fhedt_vulkan_8bit_idle_gate);
    if (fhedt_vulkan_8bit_idle.device == plan->device &&
            fhedt_vulkan_8bit_idle.workspace->vtbl->size(fhedt_vulkan_8bit_idle.workspace)
                >= plan->workspace_size) {
        plan->workspace = fhedt_vulkan_8bit_idle.workspace;
        plan->valid = fhedt_vulkan_8bit_idle.valid
            && fhedt_vulkan_8bit_idle.count == plan->count &&
            memcmp(fhedt_vulkan_8bit_idle.constants, plan->constants,
                sizeof(plan->constants)) == 0 &&
            memcmp(fhedt_vulkan_8bit_idle.vulkan_constants,
                plan->vulkan_constants,
                sizeof(plan->vulkan_constants)) == 0 &&
            memcmp(fhedt_vulkan_8bit_idle.palette, plan->palette,
                plan->count*3U) == 0;
        device = fhedt_vulkan_8bit_idle.device;
        fhedt_vulkan_8bit_idle.device = NULL;
        fhedt_vulkan_8bit_idle.workspace = NULL;
    }
    (void)pthread_mutex_unlock(&fhedt_vulkan_8bit_idle_gate);
    if (device != NULL) device->vtbl->unref(device);
}

static void
fhedt_vulkan_8bit_recycle(fhedt_vulkan_8bit_plan_t *plan)
{
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;

    if (plan->workspace == NULL ||
            plan->busy) return;
    plan->device->vtbl->ref(plan->device);
    (void)pthread_mutex_lock(&fhedt_vulkan_8bit_idle_gate);
    device = fhedt_vulkan_8bit_idle.device;
    workspace = fhedt_vulkan_8bit_idle.workspace;
    fhedt_vulkan_8bit_idle.device = plan->device;
    fhedt_vulkan_8bit_idle.workspace = plan->workspace;
    fhedt_vulkan_8bit_idle.count = plan->count;
    fhedt_vulkan_8bit_idle.valid = plan->valid;
    memcpy(fhedt_vulkan_8bit_idle.constants, plan->constants,
        sizeof(plan->constants));
    memcpy(fhedt_vulkan_8bit_idle.vulkan_constants, plan->vulkan_constants,
        sizeof(plan->vulkan_constants));
    memcpy(fhedt_vulkan_8bit_idle.palette, plan->palette, plan->count*3U);
    plan->workspace = NULL;
    plan->valid = 0;
    (void)pthread_mutex_unlock(&fhedt_vulkan_8bit_idle_gate);
    if (workspace != NULL) workspace->vtbl->unref(workspace);
    if (device != NULL) device->vtbl->unref(device);
}

static void
fhedt_vulkan_8bit_plan_ref(sixel_gpu_lookup_plan_interface_t *self)
{
    fhedt_vulkan_8bit_plan_t *plan;

    plan = (fhedt_vulkan_8bit_plan_t *)self;
    (void)sixel_atomic_fetch_add_u32(&plan->ref, 1);
}

static void
fhedt_vulkan_8bit_plan_unref(sixel_gpu_lookup_plan_interface_t *self)
{
    fhedt_vulkan_8bit_plan_t *plan;
    sixel_allocator_t *allocator;

    plan = (fhedt_vulkan_8bit_plan_t *)self;
    if (sixel_atomic_fetch_sub_u32(&plan->ref, 1) != 1) return;
    allocator = plan->allocator;
    fhedt_vulkan_8bit_recycle(plan);
    if (plan->workspace != NULL) plan->workspace->vtbl->unref(plan->workspace);
    plan->device->vtbl->unref(plan->device);
    sixel_mutex_destroy(&plan->gate);
    sixel_allocator_free(allocator, plan);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
fhedt_vulkan_8bit_describe(sixel_gpu_lookup_plan_interface_t const *self,
    sixel_gpu_lookup_program_view_t *view)
{
    fhedt_vulkan_8bit_plan_t const *plan;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    plan = (fhedt_vulkan_8bit_plan_t const *)self;
    memset(view, 0, sizeof(*view));
    view->program_format = "vulkan.lookup-rgb8.v1";
    view->logical_name = "fhedt";
    view->query_kind = plan->query_kind;
    view->chunks = fhedt_vulkan_8bit_vulkan_chunks;
    view->chunk_count = sizeof(fhedt_vulkan_8bit_vulkan_chunks) /
        sizeof(fhedt_vulkan_8bit_vulkan_chunks[0]);
    view->palette = plan->palette;
    view->palette_size = plan->count * 3U;
    view->ncolors = plan->count;
    view->workspace_size = plan->workspace_size;
    view->constants = plan->vulkan_constants;
    view->constants_size = sizeof(plan->vulkan_constants);
    view->build_passes = plan->passes;
    view->build_pass_count = plan->pass_count;
    return SIXEL_OK;
}

static void
fhedt_vulkan_8bit_binding_ref(sixel_gpu_lookup_binding_interface_t *self)
{
    fhedt_vulkan_8bit_binding_t *binding;

    binding = (fhedt_vulkan_8bit_binding_t *)self;
    (void)sixel_atomic_fetch_add_u32(&binding->ref, 1);
}

static void
fhedt_vulkan_8bit_binding_unref(sixel_gpu_lookup_binding_interface_t *self)
{
    fhedt_vulkan_8bit_binding_t *binding;
    fhedt_vulkan_8bit_plan_t *plan;

    binding = (fhedt_vulkan_8bit_binding_t *)self;
    if (sixel_atomic_fetch_sub_u32(&binding->ref, 1) != 1) return;
    plan = binding->plan;
    /* An unfinished lease intentionally remains busy; unref cannot certify
     * GPU completion or allow another invocation to overwrite its storage. */
    sixel_allocator_free(plan->allocator, binding);
    fhedt_vulkan_8bit_plan_unref(&plan->iface);
}

static SIXELSTATUS
fhedt_vulkan_8bit_binding_view(sixel_gpu_lookup_binding_interface_t const *self,
    sixel_gpu_lookup_binding_view_t *view)
{
    fhedt_vulkan_8bit_binding_t const *binding;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    binding = (fhedt_vulkan_8bit_binding_t const *)self;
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
fhedt_vulkan_8bit_finish(sixel_gpu_lookup_binding_interface_t *self,
    SIXELSTATUS outcome)
{
    fhedt_vulkan_8bit_binding_t *binding;
    fhedt_vulkan_8bit_plan_t *plan;

    binding = (fhedt_vulkan_8bit_binding_t *)self;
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
    if (outcome == SIXEL_OK) fhedt_vulkan_8bit_recycle(plan);
    sixel_mutex_unlock(&plan->gate);
    return SIXEL_OK;
}

static sixel_gpu_lookup_binding_vtbl_t const fhedt_vulkan_8bit_binding_vtbl = {
    fhedt_vulkan_8bit_binding_ref, fhedt_vulkan_8bit_binding_unref,
    fhedt_vulkan_8bit_binding_view, fhedt_vulkan_8bit_finish
};

static SIXELSTATUS
fhedt_vulkan_8bit_begin(sixel_gpu_lookup_plan_interface_t *self,
    sixel_gpu_lookup_binding_interface_t **result)
{
    fhedt_vulkan_8bit_plan_t *plan;
    fhedt_vulkan_8bit_binding_t *binding;
    SIXELSTATUS status;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    plan = (fhedt_vulkan_8bit_plan_t *)self;
    sixel_mutex_lock(&plan->gate);
    if (plan->busy) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    status = SIXEL_OK;
    if (plan->workspace == NULL) fhedt_vulkan_8bit_borrow(plan);
    if (plan->workspace == NULL) {
        status = plan->device->vtbl->create_buffer(plan->device,
            plan->workspace_size, &plan->workspace);
    }
    if (SIXEL_FAILED(status)) {
        sixel_mutex_unlock(&plan->gate);
        return status;
    }
    binding = sixel_allocator_calloc(plan->allocator, 1, sizeof(*binding));
    if (binding == NULL) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_BAD_ALLOCATION;
    }
    binding->iface.vtbl = &fhedt_vulkan_8bit_binding_vtbl;
    binding->ref = 1U;
    binding->plan = plan;
    binding->rebuild = !plan->valid;
    fhedt_vulkan_8bit_plan_ref(self);
    plan->busy = 1;
    sixel_mutex_unlock(&plan->gate);
    *result = &binding->iface;
    return SIXEL_OK;
}

static sixel_gpu_lookup_plan_vtbl_t const fhedt_vulkan_8bit_plan_vtbl = {
    fhedt_vulkan_8bit_plan_ref,
    fhedt_vulkan_8bit_plan_unref,
    fhedt_vulkan_8bit_describe,
    fhedt_vulkan_8bit_begin
};

static void
fhedt_vulkan_8bit_ref(sixel_gpu_lookup_preparer_interface_t *self)
{
    fhedt_vulkan_8bit_preparer_t *preparer;

    preparer = (fhedt_vulkan_8bit_preparer_t *)self;
    (void)sixel_atomic_fetch_add_u32(&preparer->ref, 1);
}

static void
fhedt_vulkan_8bit_unref(sixel_gpu_lookup_preparer_interface_t *self)
{
    fhedt_vulkan_8bit_preparer_t *preparer;
    sixel_allocator_t *allocator;

    preparer = (fhedt_vulkan_8bit_preparer_t *)self;
    if (sixel_atomic_fetch_sub_u32(&preparer->ref, 1) != 1) return;
    allocator = preparer->allocator;
    if (preparer->cached != NULL)
        fhedt_vulkan_8bit_plan_unref(&preparer->cached->iface);
    sixel_mutex_destroy(&preparer->gate);
    sixel_allocator_free(allocator, preparer);
    sixel_allocator_unref(allocator);
}

/* One 64-wide dispatch covering count invocations, folded into a second
 * group dimension past 65535 groups; the entries flatten both. */
static void
fhedt_vulkan_8bit_vulkan_pass(sixel_gpu_lookup_build_pass_t *pass, char const
    *entry,
    size_t count)
{
    size_t groups;

    groups = (count + 63U) / 64U;
    pass->entry_point = entry;
    pass->groups[0] = groups < 65535U ? groups : 65535U;
    pass->groups[1] = (groups + pass->groups[0] - 1U) / pass->groups[0];
    pass->groups[2] = 1;
    pass->threads[0] = 64;
    pass->threads[1] = pass->threads[2] = 1;
}

/* The Vulkan program's layout, described in lookup-policy-fhedt-vulkan-8bit.glsl.
 * Byte queries at R256 are exact lattice points: their stored label is
 * already nearest and corner refinement would visit it first with a strict
 * comparison, so byte R256 skips the boundary table without changing ties.
 * Fractional R256 still needs refinement between lattice points. */
static void
fhedt_vulkan_8bit_vulkan_layout(fhedt_vulkan_8bit_plan_t *plan)
{
    size_t r, cells;
    int refine, compact;

    r = (size_t)plan->configuration.fhedt_resolution;
    cells = r * r * r;
    refine = plan->configuration.fhedt_refine &&
        (plan->query_kind != SIXEL_GPU_LOOKUP_QUERY_BYTE || r != 256);
    compact = plan->query_kind == SIXEL_GPU_LOOKUP_QUERY_BYTE && r == 256;
    plan->vulkan_constants[0] = r == 64 ? 2 : r == 128 ? 1 : 0;
    plan->vulkan_constants[1] = (uint32_t)refine;
    plan->vulkan_constants[2] = (uint32_t)plan->configuration.fhedt_use_dist2;
    plan->vulkan_constants[3] = (uint32_t)r;
    plan->vulkan_constants[4] = (uint32_t)(r * r + 256U +
        ((refine || compact) ? cells : 0U));
    plan->vulkan_constants[5] = (uint32_t)compact;
    plan->workspace_size = (r * r + 256U + 2U * cells) * sizeof(uint32_t);
    fhedt_vulkan_8bit_vulkan_pass(&plan->passes[0], "fhedt_clear", r * r);
    fhedt_vulkan_8bit_vulkan_pass(&plan->passes[1], "fhedt_seed", plan->count);
    fhedt_vulkan_8bit_vulkan_pass(&plan->passes[2], "fhedt_x", cells);
    fhedt_vulkan_8bit_vulkan_pass(&plan->passes[3], "fhedt_y", r * r);
    fhedt_vulkan_8bit_vulkan_pass(&plan->passes[4], "fhedt_z", r * r);
    fhedt_vulkan_8bit_vulkan_pass(&plan->passes[5],
        compact ? "fhedt_compact" : "fhedt_pack", cells);
    plan->pass_count = (refine || compact) ? 6 : 5;
}

static SIXELSTATUS
fhedt_vulkan_8bit_prepare(sixel_gpu_lookup_preparer_interface_t const *self,
    sixel_lookup_execution_request_t const *request,
    sixel_gpu_device_interface_t *device,
    sixel_gpu_lookup_plan_interface_t **result)
{
    fhedt_vulkan_8bit_preparer_t *preparer;
    fhedt_vulkan_8bit_plan_t *plan;
    sixel_palette_entries_view_t entries;
    sixel_gpu_palette_request_t admission;
    size_t r;
    char const *format;
    SIXELSTATUS status;

    if (request == NULL || device == NULL || result == NULL ||
            request->working_palette == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = (fhedt_vulkan_8bit_preparer_t *)self;
    if (preparer->configuration.kind != SIXEL_LUT_POLICY_FHEDT)
        return SIXEL_LOGIC_ERROR;
    format = device->vtbl->program_format(device);
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->colorspace != SIXEL_COLORSPACE_SRGB ||
            format == NULL || strcmp(format, "vulkan.lookup-rgb8.v1") != 0) {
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
    preparer = (fhedt_vulkan_8bit_preparer_t *)self;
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
        plan->iface.vtbl = &fhedt_vulkan_8bit_plan_vtbl;
        plan->ref = 1U;
        plan->allocator = preparer->allocator;
        sixel_allocator_ref(plan->allocator);
        plan->device = device;
        device->vtbl->ref(device);
        plan->count = request->ncolors;
        plan->query_kind = request->query_kind;
        plan->configuration = preparer->configuration;
        r = (size_t)plan->configuration.fhedt_resolution;
        plan->constants[0] = r == 64 ? 2 : r == 128 ? 1 : 0;
        plan->constants[1] = (uint32_t)plan->configuration.fhedt_refine;
        plan->constants[2] = (uint32_t)plan->configuration.fhedt_use_dist2;
        memcpy(plan->palette, entries.entries, plan->count * 3U);
        fhedt_vulkan_8bit_vulkan_layout(plan);
        if (preparer->cached != NULL) {
            fhedt_vulkan_8bit_plan_unref(&preparer->cached->iface);
        }
        preparer->cached = plan;
    }
    fhedt_vulkan_8bit_plan_ref(&plan->iface);
    *result = &plan->iface;
    sixel_mutex_unlock(&preparer->gate);
    return SIXEL_OK;
}

static SIXELSTATUS
fhedt_vulkan_8bit_configure(sixel_gpu_lookup_preparer_interface_t *self,
    sixel_lookup_policy_configuration_t const *configuration)
{
    fhedt_vulkan_8bit_preparer_t *preparer;

    if (configuration == NULL ||
            configuration->kind != SIXEL_LUT_POLICY_FHEDT)
        return SIXEL_BAD_ARGUMENT;
    preparer = (fhedt_vulkan_8bit_preparer_t *)self;
    if (preparer->configuration.kind == SIXEL_LUT_POLICY_FHEDT)
        return SIXEL_LOGIC_ERROR;
    preparer->configuration = *configuration;
    return SIXEL_OK;
}

static sixel_gpu_lookup_preparer_vtbl_t const fhedt_vulkan_8bit_vtbl = {
    fhedt_vulkan_8bit_ref,
    fhedt_vulkan_8bit_unref,
    fhedt_vulkan_8bit_prepare,
    fhedt_vulkan_8bit_configure
};

SIXELSTATUS
sixel_lookup_policy_fhedt_vulkan_8bit_new(sixel_allocator_t *allocator, void
    **result)
{
    fhedt_vulkan_8bit_preparer_t *preparer;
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
    preparer->iface.vtbl = &fhedt_vulkan_8bit_vtbl;
    preparer->ref = 1U;
    preparer->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &preparer->iface;
    return SIXEL_OK;
}
#endif
