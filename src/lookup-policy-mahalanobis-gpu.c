/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <string.h>
#include "lookup-policy-mahalanobis-gpu.h"
#include "threading.h"
#include "sixel_atomic.h"
#if defined(HAVE_METAL)
#include <dispatch/dispatch.h>
#include "dither-policy-gpu.h"
#include "gpu-program.h"
#endif
/* The readable source is lookup-policy-mahalanobis-metal-8bit.metal. */
static char const * const mahal_chunks[] = {
#include <generated-metal/lookup-policy-mahalanobis-metal-8bit-shader.inc.h>
};
static char const *const mahal_dense_chunks[] = {
    "#define MAHAL_BYTE_DENSE_FRACTIONAL 1\n",
#include <generated-metal/lookup-policy-mahalanobis-metal-8bit-shader.inc.h>
};
#if defined(HAVE_VULKAN)
/* Readable source: lookup-policy-mahalanobis-gpu.glsl. */
static char const * const mahal_vulkan_chunks[] = {
#include <generated-vulkan/lookup-policy-mahalanobis-gpu-shader.inc.h>
};
#endif

#if defined(HAVE_WEBGPU)
static char const *const mahal_webgpu_chunks[] = {
#include <lookup-policy-mahalanobis-wgsl.inc.h>
};
#endif

/* Byte Mahalanobis retains its RGB metric and lowest-register tie rule.
 * Metal queries use cell bounds. Other backends use packed palettes.
 *
 * The policy owns its representation, cache key and completion protocol.
 * No other lookup can borrow this cache or depend on its table layout. */
typedef struct mahal_plan {
    sixel_gpu_lookup_plan_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;
    sixel_mutex_t gate;
    unsigned char palette[768];
    unsigned int count;
    uint32_t fractional;
    sixel_gpu_lookup_query_kind_t query_kind;
    int vulkan;
    int webgpu;
    int busy;
    int valid;
    sixel_gpu_lookup_build_pass_t passes[2];
} mahal_plan_t;

typedef struct mahal_binding {
    sixel_gpu_lookup_binding_interface_t iface;
    sixel_atomic_u32_t ref;
    mahal_plan_t *plan;
    int finished;
    int rebuild;
} mahal_binding_t;

typedef struct mahal_preparer {
    sixel_gpu_lookup_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_mutex_t gate;
    mahal_plan_t *cached;
} mahal_preparer_t;

static void
mahal_plan_ref(sixel_gpu_lookup_plan_interface_t *self)
{
    mahal_plan_t *plan;

    plan = (mahal_plan_t *)self;
    (void)sixel_atomic_fetch_add_u32(&plan->ref, 1);
}

static void
mahal_plan_unref(sixel_gpu_lookup_plan_interface_t *self)
{
    mahal_plan_t *plan;
    sixel_allocator_t *allocator;

    plan = (mahal_plan_t *)self;
    if (sixel_atomic_fetch_sub_u32(&plan->ref, 1) != 1) return;
    allocator = plan->allocator;
    if (plan->workspace != NULL) plan->workspace->vtbl->unref(plan->workspace);
    plan->device->vtbl->unref(plan->device);
    sixel_mutex_destroy(&plan->gate);
    sixel_allocator_free(allocator, plan);
    sixel_allocator_unref(allocator);
}

static int
mahal_metal(mahal_plan_t const *plan)
{
    return !plan->vulkan && !plan->webgpu;
}

static unsigned int
mahal_cell_count(mahal_plan_t const *plan)
{
    if (!mahal_metal(plan)) return 0;
    return plan->fractional && plan->count > 32U ? 32768U : 4096U;
}

static size_t
mahal_workspace_size(mahal_plan_t const *plan)
{
    return (256U + mahal_cell_count(plan) * 9U) *
        sizeof(uint32_t);
}

static SIXELSTATUS
mahal_describe(sixel_gpu_lookup_plan_interface_t const *self,
    sixel_gpu_lookup_program_view_t *view)
{
    mahal_plan_t const *plan;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    plan = (mahal_plan_t const *)self;
    memset(view, 0, sizeof(*view));
    view->program_format = "metal.lookup-rgb8.v1";
    view->logical_name = "mahalanobis";
    view->chunks = mahal_chunks;
    view->chunk_count = sizeof(mahal_chunks) / sizeof(mahal_chunks[0]);
#if defined(HAVE_VULKAN)
    /* Both programs own the same packed palette and single build pass. */
    if (plan->vulkan) {
        view->program_format = "vulkan.lookup-rgb8.v1";
        view->chunks = mahal_vulkan_chunks;
        view->chunk_count = sizeof(mahal_vulkan_chunks) /
            sizeof(mahal_vulkan_chunks[0]);
    }
#endif
    view->palette = plan->palette;
    view->palette_size = plan->count * 3U;
    view->ncolors = plan->count;
    view->query_kind = plan->query_kind;
#if defined(HAVE_WEBGPU)
    /* The browser already binds packed RGB words at the palette binding.
     * The lane index supplies the original register, including short tails. */
    if (plan->webgpu) {
        view->program_format = "webgpu.lookup-rgb8.v1";
        view->chunks = mahal_webgpu_chunks;
        view->chunk_count = sizeof(mahal_webgpu_chunks) /
            sizeof(mahal_webgpu_chunks[0]);
        return SIXEL_OK;
    }
#endif
    if (mahal_metal(plan)) {
        if (mahal_cell_count(plan) == 32768U) {
            view->chunks = mahal_dense_chunks;
            view->chunk_count = sizeof(mahal_dense_chunks) /
                sizeof(*mahal_dense_chunks);
        }
        view->constants = &plan->fractional;
        view->constants_size = sizeof(plan->fractional);
        if (!plan->fractional)
            view->metal_plain_entry = "mahalanobis_apply_plain";
    }
    view->workspace_size = mahal_workspace_size(plan);
    view->build_passes = plan->passes;
    view->build_pass_count = 1;
    return SIXEL_OK;
}

static void
mahal_binding_ref(sixel_gpu_lookup_binding_interface_t *self)
{
    mahal_binding_t *binding;

    binding = (mahal_binding_t *)self;
    (void)sixel_atomic_fetch_add_u32(&binding->ref, 1);
}

static void
mahal_binding_unref(sixel_gpu_lookup_binding_interface_t *self)
{
    mahal_binding_t *binding;
    mahal_plan_t *plan;

    binding = (mahal_binding_t *)self;
    if (sixel_atomic_fetch_sub_u32(&binding->ref, 1) != 1) return;
    plan = binding->plan;
    /* An unfinished lease intentionally remains busy; unref cannot certify
     * GPU completion or allow another invocation to overwrite its storage. */
    sixel_allocator_free(plan->allocator, binding);
    mahal_plan_unref(&plan->iface);
}

static SIXELSTATUS
mahal_binding_view(sixel_gpu_lookup_binding_interface_t const *self,
    sixel_gpu_lookup_binding_view_t *view)
{
    mahal_binding_t const *binding;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    binding = (mahal_binding_t const *)self;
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
mahal_finish(sixel_gpu_lookup_binding_interface_t *self, SIXELSTATUS outcome)
{
    mahal_binding_t *binding;
    mahal_plan_t *plan;

    binding = (mahal_binding_t *)self;
    plan = binding->plan;
    sixel_mutex_lock(&plan->gate);
    if (binding->finished) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    binding->finished = 1;
    if (binding->rebuild) plan->valid = outcome == SIXEL_OK;
    plan->busy = 0;
    sixel_mutex_unlock(&plan->gate);
    return SIXEL_OK;
}

static sixel_gpu_lookup_binding_vtbl_t const mahal_binding_vtbl = {
    mahal_binding_ref, mahal_binding_unref, mahal_binding_view,
    mahal_finish
};

static SIXELSTATUS
mahal_begin(sixel_gpu_lookup_plan_interface_t *self,
    sixel_gpu_lookup_binding_interface_t **result)
{
    mahal_plan_t *plan;
    mahal_binding_t *binding;
    SIXELSTATUS status;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    plan = (mahal_plan_t *)self;
    sixel_mutex_lock(&plan->gate);
    if (plan->busy) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    status = SIXEL_OK;
    if (plan->workspace == NULL && !plan->webgpu) {
        status = plan->device->vtbl->create_buffer(plan->device,
            mahal_workspace_size(plan), &plan->workspace);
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
    binding->iface.vtbl = &mahal_binding_vtbl;
    binding->ref = 1U;
    binding->plan = plan;
    binding->rebuild = !plan->valid;
    mahal_plan_ref(self);
    plan->busy = 1;
    sixel_mutex_unlock(&plan->gate);
    *result = &binding->iface;
    return SIXEL_OK;
}

static sixel_gpu_lookup_plan_vtbl_t const mahal_plan_vtbl = {
    mahal_plan_ref, mahal_plan_unref, mahal_describe, mahal_begin
};

static void
mahal_ref(sixel_gpu_lookup_preparer_interface_t *self)
{
    mahal_preparer_t *preparer;

    preparer = (mahal_preparer_t *)self;
    (void)sixel_atomic_fetch_add_u32(&preparer->ref, 1);
}

static void
mahal_unref(sixel_gpu_lookup_preparer_interface_t *self)
{
    mahal_preparer_t *preparer;
    sixel_allocator_t *allocator;

    preparer = (mahal_preparer_t *)self;
    if (sixel_atomic_fetch_sub_u32(&preparer->ref, 1) != 1) return;
    allocator = preparer->allocator;
    if (preparer->cached != NULL) mahal_plan_unref(&preparer->cached->iface);
    sixel_mutex_destroy(&preparer->gate);
    sixel_allocator_free(allocator, preparer);
    sixel_allocator_unref(allocator);
}

static void
mahal_set_build_pass(mahal_plan_t *plan)
{
    unsigned int cells;

    cells = mahal_cell_count(plan);
    plan->passes[0].entry_point = "mahalanobis_build";
    plan->passes[0].groups[0] = cells != 0U ? cells / 128U : 8U;
    plan->passes[0].threads[0] = cells != 0U ? 128U : 32U;
    plan->passes[0].groups[1] = plan->passes[0].groups[2] = 1U;
    plan->passes[0].threads[1] = plan->passes[0].threads[2] = 1U;
}

#if defined(HAVE_METAL)
static void
mahal_metal_byte_precompile(void *context)
{
    mahal_plan_t plan;
    sixel_gpu_lookup_program_view_t view;

    memset(&plan, 0, sizeof(plan));
    plan.count = 256U;
    plan.query_kind = SIXEL_GPU_LOOKUP_QUERY_BYTE;
    mahal_set_build_pass(&plan);
    if (mahal_describe(&plan.iface, &view) == SIXEL_OK) {
        sixel_gpu_metal_precompile_lookup(&view,
            sixel_gpu_dither_byte_program((int)(uintptr_t)context));
    }
}

static void
mahal_metal_byte_schedule(void *context)
{
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
        context, mahal_metal_byte_precompile);
}

void
sixel_lookup_mahalanobis_metal_8bit_prepare_async(int method)
{
    static dispatch_once_t submitted[SIXEL_DIFFUSE_BLUENOISE_DITHER + 1];

    if (method < SIXEL_DIFFUSE_NONE ||
            method > SIXEL_DIFFUSE_BLUENOISE_DITHER ||
            sixel_gpu_dither_byte_program(method) == NULL) return;
    dispatch_once_f(&submitted[method], (void *)(uintptr_t)method,
        mahal_metal_byte_schedule);
}
#endif

static SIXELSTATUS
mahal_prepare(sixel_gpu_lookup_preparer_interface_t const *self,
    sixel_lookup_execution_request_t const *request,
    sixel_gpu_device_interface_t *device,
    sixel_gpu_lookup_plan_interface_t **result)
{
    mahal_preparer_t *preparer;
    mahal_plan_t *plan;
    sixel_palette_entries_view_t entries;
    char const *format;
    int vulkan;
    int webgpu;
    SIXELSTATUS status;

    if (request == NULL || device == NULL || result == NULL ||
            request->working_palette == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    format = device->vtbl->program_format(device);
    vulkan = strcmp(format, "vulkan.lookup-rgb8.v1") == 0;
#if !defined(HAVE_VULKAN)
    vulkan = 0;
#endif
    webgpu = 0;
#if defined(HAVE_WEBGPU)
    webgpu = strcmp(format, "webgpu.lookup-rgb8.v1") == 0;
#endif
    if (request->query_kind != SIXEL_GPU_LOOKUP_QUERY_BYTE &&
            request->query_kind != SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL) {
        return SIXEL_FEATURE_ERROR;
    }
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->colorspace != SIXEL_COLORSPACE_SRGB ||
            (!vulkan && !webgpu &&
             strcmp(format, "metal.lookup-rgb8.v1") != 0)) {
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
    preparer = (mahal_preparer_t *)self;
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
        plan->iface.vtbl = &mahal_plan_vtbl;
        plan->ref = 1U;
        plan->allocator = preparer->allocator;
        sixel_allocator_ref(plan->allocator);
        plan->device = device;
        device->vtbl->ref(device);
        plan->count = request->ncolors;
        plan->query_kind = request->query_kind;
        plan->fractional = request->query_kind ==
            SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL;
        plan->vulkan = vulkan;
        plan->webgpu = webgpu;
        memcpy(plan->palette, entries.entries, plan->count * 3U);
        mahal_set_build_pass(plan);
        if (preparer->cached != NULL) {
            mahal_plan_unref(&preparer->cached->iface);
        }
        preparer->cached = plan;
    }
    mahal_plan_ref(&plan->iface);
    *result = &plan->iface;
    sixel_mutex_unlock(&preparer->gate);
    return SIXEL_OK;
}

static sixel_gpu_lookup_preparer_vtbl_t const mahal_vtbl = {
    mahal_ref, mahal_unref, mahal_prepare
};

SIXELSTATUS
sixel_gpu_lookup_mahalanobis_create(sixel_allocator_t *allocator,
    sixel_gpu_lookup_preparer_interface_t **result)
{
    mahal_preparer_t *preparer;
#if SIXEL_ENABLE_THREADS
    SIXELSTATUS status;
#endif

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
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
    preparer->iface.vtbl = &mahal_vtbl;
    preparer->ref = 1U;
    preparer->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &preparer->iface;
    return SIXEL_OK;
}
