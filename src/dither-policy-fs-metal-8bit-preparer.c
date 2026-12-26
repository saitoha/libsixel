/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <math.h>
#include "dither-cost.h"
#include "dither-policy-fs-metal-8bit.h"
#include "sixel_atomic.h"

typedef struct fs_metal_preparer {
    sixel_gpu_dither_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_dither_policy_prepare_request_t configuration;
    int configured;
} fs_metal_preparer_t;

static void
fs_metal_preparer_ref(sixel_gpu_dither_preparer_interface_t *self)
{
    fs_metal_preparer_t *preparer;

    preparer = (fs_metal_preparer_t *)self;
    (void)sixel_atomic_fetch_add_u32(&preparer->ref, 1);
}

static void
fs_metal_preparer_unref(sixel_gpu_dither_preparer_interface_t *self)
{
    fs_metal_preparer_t *preparer;
    sixel_allocator_t *allocator;

    preparer = (fs_metal_preparer_t *)self;
    if (sixel_atomic_fetch_sub_u32(&preparer->ref, 1) != 1) return;
    allocator = preparer->allocator;
    sixel_allocator_free(allocator, preparer);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
fs_metal_preparer_configure(sixel_gpu_dither_preparer_interface_t *self,
    sixel_dither_policy_prepare_request_t const *request)
{
    fs_metal_preparer_t *preparer;

    if (request == NULL ||
            request->options.method_for_diffuse != SIXEL_DIFFUSE_FS ||
            request->options.ncolors < 1 || request->options.ncolors > 256 ||
            !(request->options.diffusion_perturb >= 0.0f &&
              request->options.diffusion_perturb <= 1.0f) ||
            !isfinite(request->options.clamp_threshold) ||
            request->options.clamp_threshold < 1.0 ||
            request->options.clamp_threshold > 16.0 ||
            !(request->options.diffusion_deadzone >= 0.0) ||
            request->options.clamp_policy < SIXEL_DITHER_CLAMP_AUTO ||
            request->options.clamp_policy > SIXEL_DITHER_CLAMP_NONE) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            (request->method_for_scan != SIXEL_SCAN_SERPENTINE &&
             request->method_for_scan != SIXEL_SCAN_RASTER)) {
        return SIXEL_FEATURE_ERROR;
    }
    preparer = (fs_metal_preparer_t *)self;
    preparer->configuration = *request;
    preparer->configured = 1;
    return SIXEL_OK;
}

static SIXELSTATUS
fs_metal_preparer_configuration(sixel_gpu_dither_preparer_interface_t const
    *self,
    sixel_dither_policy_prepare_request_t *configuration)
{
    fs_metal_preparer_t const *preparer;

    if (configuration == NULL) return SIXEL_BAD_ARGUMENT;
    preparer = (fs_metal_preparer_t const *)self;
    if (!preparer->configured) return SIXEL_LOGIC_ERROR;
    *configuration = preparer->configuration;
    return SIXEL_OK;
}

static SIXELSTATUS
fs_metal_preparer_prepare(sixel_gpu_dither_preparer_interface_t const *self,
    sixel_gpu_dither_prepare_request_t const *request,
    sixel_gpu_dither_plan_interface_t **result)
{
    fs_metal_preparer_t const *preparer;
#if defined(HAVE_METAL)
    SIXELSTATUS status;
#endif

    if (result == NULL || request == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = (fs_metal_preparer_t const *)self;
    if (!preparer->configured) return SIXEL_LOGIC_ERROR;
#if defined(HAVE_METAL)
    /* Without a point query in the lookup, the byte weight has no effect. */
    status = sixel_dither_cost_gpu_metal_prepare(preparer->allocator,
        &preparer->configuration, request, result);
    if (status != SIXEL_FEATURE_ERROR) return status;
    return sixel_dither_fs_gpu_metal_prepare(preparer->allocator,
        &preparer->configuration, request, result);
#else
    return SIXEL_FEATURE_ERROR;
#endif
}

static sixel_gpu_dither_preparer_vtbl_t const fs_metal_preparer_vtbl = {
    fs_metal_preparer_ref, fs_metal_preparer_unref, fs_metal_preparer_configure,
    fs_metal_preparer_configuration, fs_metal_preparer_prepare
};

/* Ownership escapes through the returned component interface. */
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_dither_policy_fs_metal_8bit_new(sixel_allocator_t *allocator, void
    **result)
{
    fs_metal_preparer_t *preparer;

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = sixel_allocator_calloc(allocator, 1, sizeof(*preparer));
    if (preparer == NULL) return SIXEL_BAD_ALLOCATION;
    preparer->iface.vtbl = &fs_metal_preparer_vtbl;
    preparer->ref = 1;
    preparer->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &preparer->iface;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif
