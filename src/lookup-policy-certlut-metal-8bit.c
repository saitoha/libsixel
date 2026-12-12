/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <string.h>
#include "lookup-policy-certlut-metal-8bit.h"
#include "threading.h"
#include "sixel_atomic.h"
#if defined(HAVE_METAL)
#include <dispatch/dispatch.h>
#include <pthread.h>
#include "dither-policy-device.h"
#endif
/* The readable source is lookup-policy-certlut-metal-8bit.metal. */
static char const * const certlut_metal_8bit_chunks[] = {
#include <generated-metal/lookup-policy-certlut-metal-8bit-shader.inc.h>
#include <generated-metal/lookup-policy-certlut-metal-8bit-apply-shader.inc.h>
};

/* RGB8 certlut owns a fixed cell grid and its boundary candidates. The
 * immutable table is built on the GPU, independently of the CPU's lazy
 * pair-only certificates. Its full-competitor affine bounds preserve the
 * exhaustive RGB minimum and the first palette index at a tie.
 *
 * This component owns its shader, cache identity, exclusive workspace lease
 * and completion state. No other lookup depends on its private layout. */
enum {
    CERTLUT_PALETTE_WORDS = 256,
    CERTLUT_CELLS = 4096,
    CERTLUT_CELL_COLORS = 64,
    CERTLUT_WORDS = CERTLUT_PALETTE_WORDS
        + CERTLUT_CELLS * (CERTLUT_CELL_COLORS + 1)
};

typedef struct certlut_metal_8bit_plan {
    sixel_gpu_lookup_plan_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;
    sixel_mutex_t gate;
    unsigned char palette[768];
    unsigned int count;
    sixel_gpu_lookup_query_kind_t query_kind;
    uint32_t fractional;
    int busy;
    int valid;
    sixel_gpu_lookup_build_pass_t passes[2];
} certlut_metal_8bit_plan_t;

typedef struct certlut_metal_8bit_binding {
    sixel_gpu_lookup_binding_interface_t iface;
    sixel_atomic_u32_t ref;
    certlut_metal_8bit_plan_t *plan;
    int finished;
    int rebuild;
} certlut_metal_8bit_binding_t;

typedef struct certlut_metal_8bit_preparer {
    sixel_gpu_lookup_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_mutex_t gate;
    certlut_metal_8bit_plan_t *cached;
} certlut_metal_8bit_preparer_t;

#if defined(HAVE_METAL)
/* Keep one completed table per query domain. Live leases are exclusive,
 * and a fractional search needs the wider upper faces of its own table. */
static pthread_mutex_t certlut_metal_8bit_metal_idle_gate =
    PTHREAD_MUTEX_INITIALIZER;
static struct certlut_metal_8bit_metal_idle {
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;
    unsigned char palette[768];
    unsigned int count;
} certlut_metal_8bit_metal_idle[2];

#endif

static int
certlut_metal_8bit_metal_byte_table(certlut_metal_8bit_plan_t const *plan)
{
    return plan->query_kind == SIXEL_GPU_LOOKUP_QUERY_BYTE;
}

#if defined(HAVE_METAL)
static void
certlut_metal_8bit_metal_borrow(certlut_metal_8bit_plan_t *plan)
{
    sixel_gpu_device_interface_t *device;
    struct certlut_metal_8bit_metal_idle *idle;

    if (plan->workspace != NULL) return;
    device = NULL;
    idle = &certlut_metal_8bit_metal_idle[plan->fractional != 0U];
    (void)pthread_mutex_lock(&certlut_metal_8bit_metal_idle_gate);
    if (idle->device == plan->device) {
        plan->workspace = idle->workspace;
        plan->valid = idle->count == plan->count &&
            memcmp(idle->palette, plan->palette, plan->count * 3U) == 0;
        device = idle->device;
        idle->device = NULL;
        idle->workspace = NULL;
    }
    (void)pthread_mutex_unlock(&certlut_metal_8bit_metal_idle_gate);
    if (device != NULL) device->vtbl->unref(device);
}

static void
certlut_metal_8bit_metal_recycle(certlut_metal_8bit_plan_t *plan)
{
    sixel_gpu_device_interface_t *device;
    sixel_gpu_buffer_interface_t *workspace;
    struct certlut_metal_8bit_metal_idle *idle;

    if (!plan->valid) return;
    plan->device->vtbl->ref(plan->device);
    idle = &certlut_metal_8bit_metal_idle[plan->fractional != 0U];
    (void)pthread_mutex_lock(&certlut_metal_8bit_metal_idle_gate);
    device = idle->device;
    workspace = idle->workspace;
    idle->device = plan->device;
    idle->workspace = plan->workspace;
    idle->count = plan->count;
    memcpy(idle->palette, plan->palette, plan->count * 3U);
    plan->workspace = NULL;
    plan->valid = 0;
    (void)pthread_mutex_unlock(&certlut_metal_8bit_metal_idle_gate);
    if (workspace != NULL) workspace->vtbl->unref(workspace);
    if (device != NULL) device->vtbl->unref(device);
}
#endif

static void
certlut_metal_8bit_plan_ref(sixel_gpu_lookup_plan_interface_t *self)
{
    certlut_metal_8bit_plan_t *plan;

    plan = (certlut_metal_8bit_plan_t *)self;
    (void)sixel_atomic_fetch_add_u32(&plan->ref, 1);
}

static void
certlut_metal_8bit_plan_unref(sixel_gpu_lookup_plan_interface_t *self)
{
    certlut_metal_8bit_plan_t *plan;
    sixel_allocator_t *allocator;

    plan = (certlut_metal_8bit_plan_t *)self;
    if (sixel_atomic_fetch_sub_u32(&plan->ref, 1) != 1) return;
    allocator = plan->allocator;
    if (plan->workspace != NULL) plan->workspace->vtbl->unref(plan->workspace);
    plan->device->vtbl->unref(plan->device);
    sixel_mutex_destroy(&plan->gate);
    sixel_allocator_free(allocator, plan);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
certlut_metal_8bit_describe(sixel_gpu_lookup_plan_interface_t const *self,
    sixel_gpu_lookup_program_view_t *view)
{
    certlut_metal_8bit_plan_t const *plan;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    plan = (certlut_metal_8bit_plan_t const *)self;
    memset(view, 0, sizeof(*view));
    view->program_format = "metal.lookup-rgb8.v1";
    view->logical_name = "certlut";
    if (certlut_metal_8bit_metal_byte_table(plan))
        view->metal_plain_entry = "certlut_apply_plain";
    view->chunks = certlut_metal_8bit_chunks;
    view->chunk_count = sizeof(certlut_metal_8bit_chunks) /
        sizeof(certlut_metal_8bit_chunks[0]);
    view->palette = plan->palette;
    view->palette_size = plan->count * 3U;
    view->ncolors = plan->count;
    view->query_kind = plan->query_kind;
    view->constants = &plan->fractional;
    view->constants_size = sizeof(plan->fractional);
    view->workspace_size = CERTLUT_WORDS * sizeof(uint32_t);
    view->build_passes = plan->passes;
    view->build_pass_count = 2;
    return SIXEL_OK;
}

static void
certlut_metal_8bit_binding_ref(sixel_gpu_lookup_binding_interface_t *self)
{
    certlut_metal_8bit_binding_t *binding;

    binding = (certlut_metal_8bit_binding_t *)self;
    (void)sixel_atomic_fetch_add_u32(&binding->ref, 1);
}

static void
certlut_metal_8bit_binding_unref(sixel_gpu_lookup_binding_interface_t *self)
{
    certlut_metal_8bit_binding_t *binding;
    certlut_metal_8bit_plan_t *plan;

    binding = (certlut_metal_8bit_binding_t *)self;
    if (sixel_atomic_fetch_sub_u32(&binding->ref, 1) != 1) return;
    plan = binding->plan;
    /* An unfinished lease intentionally remains busy; unref cannot certify
     * GPU completion or allow another invocation to overwrite its storage. */
    sixel_allocator_free(plan->allocator, binding);
    certlut_metal_8bit_plan_unref(&plan->iface);
}

static SIXELSTATUS
certlut_metal_8bit_binding_view(sixel_gpu_lookup_binding_interface_t const
    *self,
    sixel_gpu_lookup_binding_view_t *view)
{
    certlut_metal_8bit_binding_t const *binding;

    if (view == NULL) return SIXEL_BAD_ARGUMENT;
    binding = (certlut_metal_8bit_binding_t const *)self;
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
certlut_metal_8bit_finish(sixel_gpu_lookup_binding_interface_t *self,
    SIXELSTATUS outcome)
{
    certlut_metal_8bit_binding_t *binding;
    certlut_metal_8bit_plan_t *plan;

    binding = (certlut_metal_8bit_binding_t *)self;
    plan = binding->plan;
    sixel_mutex_lock(&plan->gate);
    if (binding->finished) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    binding->finished = 1;
    if (binding->rebuild) plan->valid = outcome == SIXEL_OK;
    plan->busy = 0;
#if defined(HAVE_METAL)
    if (outcome == SIXEL_OK) certlut_metal_8bit_metal_recycle(plan);
#endif
    sixel_mutex_unlock(&plan->gate);
    return SIXEL_OK;
}

static sixel_gpu_lookup_binding_vtbl_t const certlut_metal_8bit_binding_vtbl = {
    certlut_metal_8bit_binding_ref,
    certlut_metal_8bit_binding_unref,
    certlut_metal_8bit_binding_view,
    certlut_metal_8bit_finish
};

static SIXELSTATUS
certlut_metal_8bit_begin(sixel_gpu_lookup_plan_interface_t *self,
    sixel_gpu_lookup_binding_interface_t **result)
{
    certlut_metal_8bit_plan_t *plan;
    certlut_metal_8bit_binding_t *binding;
    SIXELSTATUS status;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    plan = (certlut_metal_8bit_plan_t *)self;
    sixel_mutex_lock(&plan->gate);
    if (plan->busy) {
        sixel_mutex_unlock(&plan->gate);
        return SIXEL_LOGIC_ERROR;
    }
    status = SIXEL_OK;
#if defined(HAVE_METAL)
    certlut_metal_8bit_metal_borrow(plan);
#endif
    if (plan->workspace == NULL) {
        status = plan->device->vtbl->create_buffer(plan->device,
            CERTLUT_WORDS * sizeof(uint32_t), &plan->workspace);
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
    binding->iface.vtbl = &certlut_metal_8bit_binding_vtbl;
    binding->ref = 1U;
    binding->plan = plan;
    binding->rebuild = !plan->valid;
    certlut_metal_8bit_plan_ref(self);
    plan->busy = 1;
    sixel_mutex_unlock(&plan->gate);
    *result = &binding->iface;
    return SIXEL_OK;
}

static sixel_gpu_lookup_plan_vtbl_t const certlut_metal_8bit_plan_vtbl = {
    certlut_metal_8bit_plan_ref,
    certlut_metal_8bit_plan_unref,
    certlut_metal_8bit_describe,
    certlut_metal_8bit_begin
};

static void
certlut_metal_8bit_ref(sixel_gpu_lookup_preparer_interface_t *self)
{
    certlut_metal_8bit_preparer_t *preparer;

    preparer = (certlut_metal_8bit_preparer_t *)self;
    (void)sixel_atomic_fetch_add_u32(&preparer->ref, 1);
}

static void
certlut_metal_8bit_unref(sixel_gpu_lookup_preparer_interface_t *self)
{
    certlut_metal_8bit_preparer_t *preparer;
    sixel_allocator_t *allocator;

    preparer = (certlut_metal_8bit_preparer_t *)self;
    if (sixel_atomic_fetch_sub_u32(&preparer->ref, 1) != 1) return;
    allocator = preparer->allocator;
    if (preparer->cached != NULL)
        certlut_metal_8bit_plan_unref(&preparer->cached->iface);
    sixel_mutex_destroy(&preparer->gate);
    sixel_allocator_free(allocator, preparer);
    sixel_allocator_unref(allocator);
}

static void
certlut_metal_8bit_set_build_passes(certlut_metal_8bit_plan_t *plan)
{

    plan->passes[0].entry_point = "certlut_pack";
    /* WGSL writes one four-color vector per lane. */
    plan->passes[0].groups[0] = 8;
    plan->passes[0].threads[0] = 32;
    plan->passes[0].groups[1] = plan->passes[0].groups[2] = 1;
    plan->passes[0].threads[1] = plan->passes[0].threads[2] = 1;
    /* Select the cell domain at build time without a query binding. */
    plan->passes[1].entry_point = "certlut_build";
    plan->passes[1].groups[0] = CERTLUT_CELLS / 32;
    plan->passes[1].threads[0] = 32;
    plan->passes[1].groups[1] = plan->passes[1].groups[2] = 1;
    plan->passes[1].threads[1] = plan->passes[1].threads[2] = 1;
}

#if defined(HAVE_METAL)
static void
certlut_metal_8bit_metal_byte_precompile(void *context)
{
    certlut_metal_8bit_plan_t plan;
    sixel_gpu_lookup_program_view_t view;
    int method;

    method = (int)(uintptr_t)context;
    memset(&plan, 0, sizeof(plan));
    plan.count = 1U;
    plan.query_kind = SIXEL_GPU_LOOKUP_QUERY_BYTE;
    certlut_metal_8bit_set_build_passes(&plan);
    if (certlut_metal_8bit_describe(&plan.iface, &view) == SIXEL_OK) {
        sixel_gpu_metal_precompile_lookup(&view,
            sixel_gpu_dither_byte_program(method));
    }
}

static void
certlut_metal_8bit_metal_byte_schedule(void *context)
{
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
        context, certlut_metal_8bit_metal_byte_precompile);
}

void
sixel_lookup_certlut_metal_8bit_prepare_async(int method)
{
    static dispatch_once_t submitted[SIXEL_DIFFUSE_BLUENOISE_DITHER + 1];

    if (method < SIXEL_DIFFUSE_NONE ||
            method > SIXEL_DIFFUSE_BLUENOISE_DITHER ||
            sixel_gpu_dither_byte_program(method) == NULL) return;
    /* Fused byte pipelines include the selected positional dither shader. */
    dispatch_once_f(&submitted[method], (void *)(uintptr_t)method,
                    certlut_metal_8bit_metal_byte_schedule);
}
#endif

static SIXELSTATUS
certlut_metal_8bit_prepare(sixel_gpu_lookup_preparer_interface_t const *self,
    sixel_lookup_execution_request_t const *request,
    sixel_gpu_device_interface_t *device,
    sixel_gpu_lookup_plan_interface_t **result)
{
    certlut_metal_8bit_preparer_t *preparer;
    certlut_metal_8bit_plan_t *plan;
    sixel_palette_entries_view_t entries;
    char const *format;
    SIXELSTATUS status;

    if (request == NULL || device == NULL || result == NULL ||
            request->working_palette == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    format = device->vtbl->program_format(device);
    if (request->query_kind != SIXEL_GPU_LOOKUP_QUERY_BYTE &&
            request->query_kind != SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL) {
        return SIXEL_FEATURE_ERROR;
    }
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->colorspace != SIXEL_COLORSPACE_SRGB ||
            format == NULL || strcmp(format, "metal.lookup-rgb8.v1") != 0) {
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
    preparer = (certlut_metal_8bit_preparer_t *)self;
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
        plan->iface.vtbl = &certlut_metal_8bit_plan_vtbl;
        plan->ref = 1U;
        plan->allocator = preparer->allocator;
        sixel_allocator_ref(plan->allocator);
        plan->device = device;
        device->vtbl->ref(device);
        plan->count = request->ncolors;
        plan->query_kind = request->query_kind;
        /* The constant is a uint32 word on Metal and Vulkan alike,
         * independent of C enum storage. */
        plan->fractional = request->query_kind ==
            SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL;
        memcpy(plan->palette, entries.entries, plan->count * 3U);
        certlut_metal_8bit_set_build_passes(plan);
        if (preparer->cached != NULL) {
            certlut_metal_8bit_plan_unref(&preparer->cached->iface);
        }
        preparer->cached = plan;
    }
    certlut_metal_8bit_plan_ref(&plan->iface);
    *result = &plan->iface;
    sixel_mutex_unlock(&preparer->gate);
    return SIXEL_OK;
}

static sixel_gpu_lookup_preparer_vtbl_t const certlut_metal_8bit_vtbl = {
    certlut_metal_8bit_ref,
    certlut_metal_8bit_unref,
    certlut_metal_8bit_prepare,
    NULL
};

SIXELSTATUS
sixel_lookup_policy_certlut_metal_8bit_new(sixel_allocator_t *allocator, void
    **result)
{
    certlut_metal_8bit_preparer_t *preparer;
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
    preparer->iface.vtbl = &certlut_metal_8bit_vtbl;
    preparer->ref = 1U;
    preparer->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &preparer->iface;
    return SIXEL_OK;
}
