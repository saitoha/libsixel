/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "dither-policy-lso2-webgpu-8bit.h"
#if defined(HAVE_WEBGPU)
#include <string.h>
#include "sixel_atomic.h"

#include "dither-diffusion-webgpu-8bit.h"
#include "lso2-device-coefficients.h"

static void
lso2_webgpu_weights(sixel_dither_policy_prepare_request_t const *configuration,
    float *weights)
{
    size_t i, j, k, knots;
    double gain;
    float ratio;

    memset(weights, 0, 256U * 8U * sizeof(float));
    knots = sizeof(lso2_gpu_gain_knots) / sizeof(*lso2_gpu_gain_knots);
    k = 0;
    for (i = 0; i < 256; ++i) {
        gain = 1.0;
        if (configuration->options.lso2_gain ==
                SIXEL_LSO2_GAIN_SMALL_ERROR) {
            while (k + 2 < knots &&
                    (double)i > lso2_gpu_gain_knots[k + 1][0]) {
                ++k;
            }
            gain = lso2_gpu_gain_knots[k][1] +
                (lso2_gpu_gain_knots[k + 1][1] -
                 lso2_gpu_gain_knots[k][1]) *
                ((double)i - lso2_gpu_gain_knots[k][0]) /
                (lso2_gpu_gain_knots[k + 1][0] -
                 lso2_gpu_gain_knots[k][0]);
        }
        for (j = 0; j < 6; ++j) {
            /* Preserve the measured float ratio, then one double gain
             * and one float rounding. No coefficient row is edited by
             * hand. */
            ratio = (float)lso2_gpu_ratios[i][j] /
                (float)lso2_gpu_ratios[i][6];
            weights[8U * i + j] = (float)((double)ratio * gain);
        }
    }
}

static char const *const lso2_webgpu_chunks[] = {
#include <dither-policy-lso2-webgpu-8bit-wgsl.inc.h>
#include <dither-policy-lso2-webgpu-8bit-body-wgsl.inc.h>
};

typedef struct lso2_webgpu_preparer_preparer {
    sixel_gpu_dither_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_dither_policy_prepare_request_t configuration;
    int configured;
} lso2_webgpu_preparer_preparer_t;

static void
lso2_webgpu_preparer_ref(sixel_gpu_dither_preparer_interface_t *self)
{
    lso2_webgpu_preparer_preparer_t *preparer;

    preparer = (lso2_webgpu_preparer_preparer_t *)self;
    (void)sixel_atomic_fetch_add_u32(&preparer->ref, 1);
}

static void
lso2_webgpu_preparer_unref(sixel_gpu_dither_preparer_interface_t *self)
{
    lso2_webgpu_preparer_preparer_t *preparer;
    sixel_allocator_t *allocator;

    preparer = (lso2_webgpu_preparer_preparer_t *)self;
    if (sixel_atomic_fetch_sub_u32(&preparer->ref, 1) != 1) return;
    allocator = preparer->allocator;
    sixel_allocator_free(allocator, preparer);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
lso2_webgpu_preparer_configure(sixel_gpu_dither_preparer_interface_t *self,
    sixel_dither_policy_prepare_request_t const *request)
{
    lso2_webgpu_preparer_preparer_t *preparer;

    if (request == NULL ||
            request->options.method_for_diffuse != SIXEL_DIFFUSE_LSO2 ||
            request->options.ncolors < 1 || request->options.ncolors > 256 ||
            (request->options.lso2_gain != SIXEL_LSO2_GAIN_STANDARD &&
             request->options.lso2_gain != SIXEL_LSO2_GAIN_SMALL_ERROR)) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->method_for_scan != SIXEL_SCAN_SERPENTINE) {
        return SIXEL_FEATURE_ERROR;
    }
    preparer = (lso2_webgpu_preparer_preparer_t *)self;
    preparer->configuration = *request;
    preparer->configured = 1;
    return SIXEL_OK;
}

static SIXELSTATUS
lso2_webgpu_preparer_configuration(sixel_gpu_dither_preparer_interface_t const
    *self,
    sixel_dither_policy_prepare_request_t *configuration)
{
    lso2_webgpu_preparer_preparer_t const *preparer;

    if (configuration == NULL) return SIXEL_BAD_ARGUMENT;
    preparer = (lso2_webgpu_preparer_preparer_t const *)self;
    if (!preparer->configured) return SIXEL_LOGIC_ERROR;
    *configuration = preparer->configuration;
    return SIXEL_OK;
}

static SIXELSTATUS
lso2_webgpu_preparer_prepare(sixel_gpu_dither_preparer_interface_t const *self,
    sixel_gpu_dither_prepare_request_t const *request,
    sixel_gpu_dither_plan_interface_t **result)
{
    lso2_webgpu_preparer_preparer_t const *preparer;

    if (result == NULL || request == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = (lso2_webgpu_preparer_preparer_t const *)self;
    if (!preparer->configured) return SIXEL_LOGIC_ERROR;
    return sixel_diffusion_webgpu_prepare(preparer->allocator,
        &preparer->configuration, request, result, lso2_webgpu_chunks,
        sizeof(lso2_webgpu_chunks) / sizeof(lso2_webgpu_chunks[0]),
        lso2_webgpu_weights);
}

static sixel_gpu_dither_preparer_vtbl_t const lso2_webgpu_preparer_vtbl = {
    lso2_webgpu_preparer_ref,
    lso2_webgpu_preparer_unref,
    lso2_webgpu_preparer_configure,
    lso2_webgpu_preparer_configuration, lso2_webgpu_preparer_prepare
};

/* Ownership escapes through the returned component interface. */
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_dither_policy_lso2_webgpu_8bit_new(sixel_allocator_t *allocator, void
    **result)
{
    lso2_webgpu_preparer_preparer_t *preparer;

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    preparer = sixel_allocator_calloc(allocator, 1, sizeof(*preparer));
    if (preparer == NULL) return SIXEL_BAD_ALLOCATION;
    preparer->iface.vtbl = &lso2_webgpu_preparer_vtbl;
    preparer->ref = 1;
    preparer->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &preparer->iface;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif
#endif
