/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat_stub.h"
#include "factory.h"
#include "dither-policy-fs-metal-float32.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "dither-policy-jajuni-metal-float32.h"
#include "dither-policy-stucki-metal-float32.h"
#include "dither-policy-burkes-metal-float32.h"
#include "dither-policy-sierra1-metal-float32.h"
#include "dither-policy-sierra2-metal-float32.h"
#include "dither-policy-sierra3-metal-float32.h"
#include "dither-policy-lso2-metal-float32.h"
#include "gpu-palette.h"
#include "pixelformat.h"
#include "lookup-policy-device.h"
#include "lookup-policy-fhedt-metal-float32.h"
#include "dither-policy-device.h"
#include "options.h"
#include "dither-common-pipeline.h"
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
#include "gpu-palette-vulkan.h"
#define SIXEL_GPU_PALETTE_USE_VULKAN 1
#endif

#if defined(HAVE_METAL) || defined(SIXEL_GPU_PALETTE_USE_VULKAN) || \
    defined(HAVE_WEBGPU)
SIXELSTATUS
sixel_gpu_lookup_compat_apply(sixel_gpu_palette_request_t const *request);
#endif
#if defined(HAVE_METAL)
int
sixel_gpu_palette_metal_is_available(void);
#endif

static int
sixel_gpu_palette_policy_is_force(int policy)
{
    return policy == SIXEL_GPU_POLICY_FORCE;
}

void
sixel_gpu_palette_set_lookup_configuration(sixel_gpu_palette_request_t *request,
    sixel_lookup_policy_configuration_t const *configuration)
{
    request->fhedt_configured = configuration->kind == SIXEL_LUT_POLICY_FHEDT
        && (configuration->pixelformat == SIXEL_PIXELFORMAT_RGB888 ||
            SIXEL_WORKFORMAT_IS_FLOAT32(configuration->pixelformat));
    request->fhedt_resolution = configuration->fhedt_resolution;
    request->fhedt_refine = configuration->fhedt_refine;
    request->fhedt_use_dist2 = configuration->fhedt_use_dist2;
    request->fhedt_use_cache = configuration->fhedt_use_cache;
    memcpy(request->fhedt_weights, configuration->fhedt_weights,
        sizeof(request->fhedt_weights));
}

int
sixel_gpu_palette_fhedt_is_supported(
    sixel_gpu_palette_request_t const *request)
{
    return request != NULL && request->fhedt_configured &&
        (request->fhedt_resolution == 64 ||
         request->fhedt_resolution == 128 ||
         request->fhedt_resolution == 256) &&
        (request->fhedt_refine == 0 || request->fhedt_refine == 1) &&
        (request->fhedt_use_dist2 == 0 || request->fhedt_use_dist2 == 1) &&
        request->fhedt_use_cache == 0 &&
        request->fhedt_weights[0] > 0.0 &&
        request->fhedt_weights[0] <= DBL_MAX &&
        request->fhedt_weights[0] == request->fhedt_weights[1] &&
        request->fhedt_weights[0] == request->fhedt_weights[2];
}

static int
sixel_gpu_palette_lut_policy_is_supported(
    sixel_gpu_palette_request_t const *request)
{
    if (request == NULL) {
        return 0;
    }

    /*
     * The Metal kernels preserve each admitted lookup mode. NONE keeps the
     * direct scan, while EYTZINGER uses the one-dimensional projected search.
     * BLOCKCULL culls each pixel block's candidates before the same exact
     * scan; GRIDLUT reuses fixed-cell candidates and ORDERED scans
     * distance-sorted rows. DELAUNAY walks closed-cell adjacency. The byte
     * 5bit/6bit GPU contract uses immutable cell-center tables, deliberately
     * independent of the CPU first-query memo's traversal history.
     * Keep AUTO conservative for other policies because
     * the GPU path does not reproduce their output semantics.
     */
    if (request->lut_policy == SIXEL_LUT_POLICY_FHEDT)
        return sixel_gpu_palette_fhedt_is_supported(request);
    if (sixel_gpu_lookup_registered(request->lut_policy) ||
            request->lut_policy == SIXEL_LUT_POLICY_5BIT ||
            request->lut_policy == SIXEL_LUT_POLICY_6BIT ||
            request->lut_policy == SIXEL_LUT_POLICY_NONE ||
            request->lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
            request->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL ||
            request->lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
            request->lut_policy == SIXEL_LUT_POLICY_ORDERED ||
            request->lut_policy == SIXEL_LUT_POLICY_DELAUNAY) {
        return 1;
    }
    return sixel_gpu_palette_policy_is_force(request->policy);
}

/* All admitted methods select independently at each pixel. */
static int
sixel_gpu_palette_method_is_supported(int method)
{
    return method == SIXEL_DIFFUSE_NONE ||
        sixel_gpu_dither_byte_program(method) != NULL;
}

static int
sixel_gpu_palette_accumulation_is_supported(
    sixel_gpu_palette_request_t const *request)
{
    size_t expected_size;
    size_t plane_pixels;
    int width;
    int height;

    expected_size = 0u;
    if (request == NULL) {
        return 0;
    }

    /*
     * 6delta accumulation is a byte-size optimization layered on top of
     * alpha-policy=keep.  The GPU path can participate only
     * when the caller gives it the retained RGB plane and the optional
     * result mask that the encoder later uses to keep the retained plane
     * honest.
     */
    if (request->has_6delta_accumulation == 0) {
        /*
         * All admitted GPU policies implement the keep gate. Missing retained
         * history cannot be interpreted as permission to paint every pixel.
         */
        if (request->sixdelta_enabled != 0 &&
                sixel_gpu_palette_method_is_supported(
                    request->method_for_diffuse)) {
            return 0;
        }
        return 1;
    }
    /*
     * A retained plane describes capability, while sixdelta_enabled carries
     * the caller's intent.  Reject contradictory internal requests instead of
     * letting the Metal kernel turn availability into an unsolicited keep.
     */
    if (request->sixdelta_enabled == 0) {
        return 0;
    }
    if (!sixel_gpu_palette_method_is_supported(request->method_for_diffuse)) {
        return 0;
    }
    if (request->accumulation_pixels == NULL ||
            request->accumulation_keycolor < 0 ||
            request->accumulation_keycolor >= SIXEL_PALETTE_MAX ||
            request->sixdelta_threshold > 255u) {
        return 0;
    }
    width = request->accumulation_width;
    height = request->accumulation_height;
    if (width == 0 && height == 0) {
        width = request->width;
        height = request->height;
    }
    /* Check subtraction before computing row offsets or upload sizes. The
     * canvas buffers include every row, while result masks stay frame-local. */
    if (width < request->width || height < request->height ||
            request->accumulation_origin_x < 0 ||
            request->accumulation_origin_y < 0 ||
            request->accumulation_origin_x > width - request->width ||
            request->accumulation_origin_y > height - request->height ||
            (size_t)height > SIZE_MAX / 3u / (size_t)width) {
        return 0;
    }
    plane_pixels = (size_t)width * (size_t)height;
    if (request->sixdelta_compare != SIXEL_DELTA_COMPARE_TARGET &&
            request->sixdelta_compare != SIXEL_DELTA_COMPARE_QUERY) return 0;
    if (request->sixdelta_metric < SIXEL_DELTA_METRIC_AUTO ||
            request->sixdelta_metric > SIXEL_DELTA_METRIC_RGB241) return 0;
    if (request->residual_mask != NULL &&
            request->residual_mask->columns != 0u &&
            (request->residual_mask->columns > 64u ||
             request->residual_mask->rows == 0u ||
             request->residual_mask->rows > 64u ||
             request->residual_mask->width != request->width ||
             request->residual_mask->height != request->height ||
             request->residual_mask->threshold > 255u)) return 0;
    expected_size = plane_pixels * 3u;
    if (request->accumulation_pixels_size < expected_size) {
        return 0;
    }
    if (request->accumulation_valid_mask != NULL &&
            request->accumulation_valid_mask_size < plane_pixels) {
        return 0;
    }
    if (request->accumulation_result_mask != NULL &&
            request->accumulation_result_mask_size < request->pixel_count) {
        return 0;
    }

    return 1;
}

SIXEL_INTERNAL_API size_t
sixel_gpu_palette_auto_threshold(void)
{
    size_t value;

    value = (size_t)SIXEL_GPU_PALETTE_AUTO_THRESHOLD_DEFAULT;
    (void)sixel_option_resolve_registered_size_binding(
        SIXEL_OPTION_SCHEMA_GPU_POLICY,
        NULL,
        SIXEL_SUBOPTION_BINDING_ID_2(
            gpu_palette_threshold,
            gpu_palette_threshold_override),
        &value);
    return value;
}

static int
sixel_gpu_palette_request_is_supported(
    sixel_gpu_palette_request_t const *request)
{
    size_t required_palette_size;

    required_palette_size = 0u;
    if (request == NULL || request->dest == NULL ||
            request->pixels == NULL || request->palette == NULL) {
        return 0;
    }
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            request->rows_per_chunk < 0 ||
            request->width <= 0 || request->height <= 0 ||
            request->pixel_count == 0u ||
            request->pixel_count > UINT32_MAX) {
        return 0;
    }
    if ((size_t)request->height > SIZE_MAX / 3u / (size_t)request->width ||
            request->pixel_count !=
                (size_t)request->width * (size_t)request->height) {
        return 0;
    }
    if (request->ncolors <= 0 || request->ncolors > SIXEL_PALETTE_MAX ||
            request->palette_depth != 3) {
        return 0;
    }
    if (request->program == NULL &&
            !sixel_gpu_palette_lut_policy_is_supported(request)) {
        return 0;
    }
    required_palette_size =
        (size_t)request->ncolors * (size_t)request->palette_depth;
    if (request->palette_size < required_palette_size) {
        return 0;
    }
    if (request->sixdelta_comparison_palette != NULL &&
            request->sixdelta_comparison_palette_size <
                required_palette_size) {
        return 0;
    }
    if (!sixel_gpu_palette_method_is_supported(request->method_for_diffuse)) {
        return 0;
    }
    if (request->method_for_scan != SIXEL_SCAN_RASTER &&
            request->method_for_scan != SIXEL_SCAN_SERPENTINE) {
        return 0;
    }
    if (request->transparent_mask != NULL &&
            request->transparent_mask_size < request->pixel_count) {
        return 0;
    }
    if (!sixel_gpu_palette_accumulation_is_supported(request)) {
        return 0;
    }

    return 1;
}

static int
sixel_gpu_palette_has_engine(void)
{
#if defined(HAVE_METAL)
    return sixel_gpu_palette_metal_is_available();
#elif defined(SIXEL_GPU_PALETTE_USE_VULKAN)
    return sixel_gpu_palette_vulkan_is_available();
#elif defined(HAVE_WEBGPU)
    return sixel_webgpu_available();
#else
    return 0;
#endif
}

static int
sixel_gpu_palette_policy_may_apply(int policy,
                                   size_t auto_threshold,
                                   size_t pixel_count)
{
    if (policy == SIXEL_GPU_POLICY_OFF) {
        return 0;
    }
    if (sixel_gpu_palette_policy_is_force(policy)) {
        return 1;
    }
    if (policy != SIXEL_GPU_POLICY_AUTO &&
            policy != SIXEL_GPU_POLICY_OFFLOAD) {
        return 0;
    }
    /* OFFLOAD has no size floor; only AUTO weighs the submission cost. */
    if (policy == SIXEL_GPU_POLICY_AUTO && pixel_count < auto_threshold) {
        return 0;
    }

    return sixel_gpu_palette_has_engine();
}

SIXEL_INTERNAL_API int
sixel_gpu_palette_policy_claims_apply_stage(int gpu_policy,
                                            size_t auto_threshold,
                                            int lut_policy,
                                            int method_for_diffuse,
                                            int method_for_scan,
                                            size_t pixel_count)
{
    int effective_scan;

    effective_scan = SIXEL_SCAN_AUTO;
#if defined(HAVE_WEBGPU)
    /* Resolve the default before checking for a WebGPU lookup class. */
    if (lut_policy == SIXEL_LUT_POLICY_AUTO) lut_policy = SIXEL_LUT_POLICY_NONE;
    if (!sixel_gpu_palette_policy_is_force(gpu_policy) &&
            !sixel_gpu_lookup_has_program(lut_policy,
                "webgpu.lookup-rgb8.v1")) return 0;
#endif
#if defined(SIXEL_GPU_PALETTE_USE_VULKAN)
    /* Decide before probing the device: a lookup policy without its own
     * Vulkan program never runs there, so AUTO must not pay for instance
     * creation. */
    if (!sixel_gpu_palette_policy_is_force(gpu_policy) &&
            !sixel_gpu_lookup_has_program(lut_policy,
                "vulkan.lookup-rgb8.v1")) {
        return 0;
    }
#endif
    if (!sixel_gpu_palette_policy_may_apply(gpu_policy,
                                            auto_threshold,
                                            pixel_count)) {
        return 0;
    }
    if (sixel_gpu_palette_policy_is_force(gpu_policy)) {
        return 1;
    }
    if (!sixel_gpu_lookup_registered(lut_policy) &&
            lut_policy != SIXEL_LUT_POLICY_5BIT &&
            lut_policy != SIXEL_LUT_POLICY_6BIT &&
            lut_policy != SIXEL_LUT_POLICY_NONE &&
            lut_policy != SIXEL_LUT_POLICY_EYTZINGER &&
            lut_policy != SIXEL_LUT_POLICY_BLOCKCULL &&
            lut_policy != SIXEL_LUT_POLICY_GRIDLUT &&
            lut_policy != SIXEL_LUT_POLICY_ORDERED &&
            lut_policy != SIXEL_LUT_POLICY_DELAUNAY &&
            lut_policy != SIXEL_LUT_POLICY_FHEDT) {
        return 0;
    }
    if (!sixel_gpu_palette_method_is_supported(method_for_diffuse)) {
        return 0;
    }

    effective_scan = method_for_scan;
    if (effective_scan == SIXEL_SCAN_AUTO) {
        effective_scan = SIXEL_SCAN_RASTER;
    }
    if (effective_scan != SIXEL_SCAN_RASTER &&
            effective_scan != SIXEL_SCAN_SERPENTINE) {
        return 0;
    }

    return 1;
}

int
sixel_gpu_palette_supports_rgbf32(int lut_policy, int method_for_diffuse)
{
#if defined(HAVE_METAL) || defined(SIXEL_GPU_PALETTE_USE_VULKAN)
#if defined(SIXEL_GPU_PALETTE_USE_VULKAN)
    if (lut_policy == SIXEL_LUT_POLICY_AUTO)
        lut_policy = SIXEL_LUT_POLICY_VPTREE;
#endif
    if (lut_policy != SIXEL_LUT_POLICY_NONE &&
            lut_policy != SIXEL_LUT_POLICY_FHEDT &&
            lut_policy != SIXEL_LUT_POLICY_ORDERED &&
            lut_policy != SIXEL_LUT_POLICY_BLOCKCULL &&
            lut_policy != SIXEL_LUT_POLICY_5BIT &&
            lut_policy != SIXEL_LUT_POLICY_6BIT &&
            lut_policy != SIXEL_LUT_POLICY_GRIDLUT &&
            lut_policy != SIXEL_LUT_POLICY_CERTLUT &&
            lut_policy != SIXEL_LUT_POLICY_EYTZINGER &&
            lut_policy != SIXEL_LUT_POLICY_VPTREE &&
            lut_policy != SIXEL_LUT_POLICY_RBC &&
            lut_policy != SIXEL_LUT_POLICY_MAHALANOBIS &&
            lut_policy != SIXEL_LUT_POLICY_DELAUNAY) {
        return 0;
    }
    switch (method_for_diffuse) {
    case SIXEL_DIFFUSE_NONE:
    case SIXEL_DIFFUSE_FS:
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
    case SIXEL_DIFFUSE_SIERRA3:
    case SIXEL_DIFFUSE_LSO2:
    case SIXEL_DIFFUSE_A_DITHER:
    case SIXEL_DIFFUSE_X_DITHER:
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return 1;
    default:
        return 0;
    }
#else
    (void)lut_policy;
    (void)method_for_diffuse;
    return 0;
#endif
}

#if defined(HAVE_METAL) || defined(SIXEL_GPU_PALETTE_USE_VULKAN)
static void
sixel_gpu_palette_blue_request(sixel_gpu_palette_request_t const *request,
    sixel_gpu_bluenoise_rgbf32_request_t *blue)
{
    blue->pixels = (float const *)request->pixels;
    blue->width = request->width;
    blue->height = request->height;
    blue->palette = request->palette_float;
    blue->ncolors = request->ncolors;
    blue->options = request->bluenoise_fp32_options;
    blue->gradient = request->bluenoise_gradient_map;
    blue->gradient_size = request->bluenoise_gradient_map_size;
    blue->gradient_width = request->bluenoise_gradient_width;
    blue->gradient_height = request->bluenoise_gradient_height;
}
#endif

#if defined(HAVE_METAL)
static char const *
sixel_gpu_palette_rgbf32_positional_class(int method)
{
    switch (method) {
    case SIXEL_DIFFUSE_A_DITHER:
        return "dither/a_dither.metal.float32";
    case SIXEL_DIFFUSE_X_DITHER:
        return "dither/x_dither.metal.float32";
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return "dither/bluenoise.metal.float32";
    default:
        return NULL;
    }
}

SIXELSTATUS
sixel_gpu_palette_describe_rgbf32_lookup(sixel_factory_t *factory,
    sixel_allocator_t *allocator, int lut_policy, int ncolors,
    sixel_gpu_lookup_rgbf32_program_view_t *program)
{
    sixel_gpu_lookup_rgbf32_interface_t *ordered;
    sixel_gpu_blockcull_rgbf32_interface_t *blockcull;
    sixel_gpu_cell_lookup_rgbf32_interface_t *cell;
    sixel_gpu_point_lookup_rgbf32_interface_t *point;
    char const *class_id;
    void *object;
    SIXELSTATUS status;

    if (lut_policy == SIXEL_LUT_POLICY_BLOCKCULL) {
        status = factory->vtbl->create(factory,
            "lookup/blockcull.metal.float32", allocator, &object);
        if (status == SIXEL_OK) {
            blockcull = object;
            status = blockcull->vtbl->describe_program(blockcull, ncolors,
                                                        program);
            blockcull->vtbl->unref(blockcull);
        }
    } else if (lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
               lut_policy == SIXEL_LUT_POLICY_VPTREE ||
               lut_policy == SIXEL_LUT_POLICY_RBC ||
               lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
               lut_policy == SIXEL_LUT_POLICY_DELAUNAY) {
        class_id = "lookup/eytzinger.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_VPTREE)
            class_id = "lookup/vptree.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_RBC)
            class_id = "lookup/rbc.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS)
            class_id = "lookup/mahalanobis.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_DELAUNAY)
            class_id = "lookup/delaunay.metal.float32";
        status = factory->vtbl->create(factory, class_id, allocator, &object);
        if (status == SIXEL_OK) {
            point = object;
            status = point->vtbl->describe_program(point, ncolors, program);
            point->vtbl->unref(point);
        }
    } else if (lut_policy == SIXEL_LUT_POLICY_5BIT ||
               lut_policy == SIXEL_LUT_POLICY_6BIT ||
               lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
               lut_policy == SIXEL_LUT_POLICY_CERTLUT) {
        class_id = "lookup/gridlut.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_CERTLUT)
            class_id = "lookup/certlut.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_5BIT)
            class_id = "lookup/5bit.metal.float32";
        if (lut_policy == SIXEL_LUT_POLICY_6BIT)
            class_id = "lookup/6bit.metal.float32";
        status = factory->vtbl->create(factory, class_id, allocator, &object);
        if (status == SIXEL_OK) {
            cell = object;
            status = cell->vtbl->describe_program(cell, ncolors, program);
            cell->vtbl->unref(cell);
        }
    } else {
        status = factory->vtbl->create(factory, "lookup/ordered.metal.float32",
                                       allocator, &object);
        if (status == SIXEL_OK) {
            ordered = object;
            status = ordered->vtbl->describe_program(ordered, ncolors, program);
            ordered->vtbl->unref(ordered);
        }
    }
    return status;
}

int
sixel_gpu_palette_rgbf32_cell_lookup(int policy)
{
    return policy == SIXEL_LUT_POLICY_5BIT ||
           policy == SIXEL_LUT_POLICY_6BIT ||
           policy == SIXEL_LUT_POLICY_GRIDLUT ||
           policy == SIXEL_LUT_POLICY_CERTLUT ||
           policy == SIXEL_LUT_POLICY_EYTZINGER ||
           policy == SIXEL_LUT_POLICY_VPTREE ||
           policy == SIXEL_LUT_POLICY_RBC ||
           policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
           policy == SIXEL_LUT_POLICY_DELAUNAY ||
           policy == SIXEL_LUT_POLICY_FHEDT;
}

/* Precompile the same per-component solver used by explicit FP32 offload. */
static void (*
sixel_gpu_palette_rgbf32_diffusion_prepare(int method, int cell))(
    sixel_gpu_lookup_rgbf32_program_view_t const *)
{
    switch (method) {
    case SIXEL_DIFFUSE_FS:
        return cell ? sixel_fs_rgbf32_prepare_cell_lookup
                    : sixel_fs_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_ATKINSON:
        return cell ? sixel_atkinson_rgbf32_prepare_cell_lookup
                    : sixel_atkinson_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_JAJUNI:
        return cell ? sixel_jajuni_rgbf32_prepare_cell_lookup
                    : sixel_jajuni_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_STUCKI:
        return cell ? sixel_stucki_rgbf32_prepare_cell_lookup
                    : sixel_stucki_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_BURKES:
        return cell ? sixel_burkes_rgbf32_prepare_cell_lookup
                    : sixel_burkes_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_SIERRA1:
        return cell ? sixel_sierra1_rgbf32_prepare_cell_lookup
                    : sixel_sierra1_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_SIERRA2:
        return cell ? sixel_sierra2_rgbf32_prepare_cell_lookup
                    : sixel_sierra2_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_SIERRA3:
        return cell ? sixel_sierra3_rgbf32_prepare_cell_lookup
                    : sixel_sierra3_rgbf32_prepare_lookup;
    case SIXEL_DIFFUSE_LSO2:
        return cell ? sixel_lso2_rgbf32_prepare_cell_lookup
                    : sixel_lso2_rgbf32_prepare_lookup;
    default:
        return NULL;
    }
}

void
sixel_gpu_palette_prepare_rgbf32(int method, int lut_policy)
{
    char const *class_id;
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_gpu_positional_dither_rgbf32_interface_t *positional;
    sixel_gpu_bluenoise_dither_rgbf32_interface_t *bluenoise;
    void *service, *object;
    void (*prepare)(sixel_gpu_lookup_rgbf32_program_view_t const *);
    SIXELSTATUS status;

    class_id = sixel_gpu_palette_rgbf32_positional_class(method);
    prepare = sixel_gpu_palette_rgbf32_diffusion_prepare(method,
        lut_policy == SIXEL_LUT_POLICY_5BIT ||
        lut_policy == SIXEL_LUT_POLICY_6BIT ||
        lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
        lut_policy == SIXEL_LUT_POLICY_CERTLUT ||
        lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
        lut_policy == SIXEL_LUT_POLICY_VPTREE ||
        lut_policy == SIXEL_LUT_POLICY_RBC ||
        lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
        lut_policy == SIXEL_LUT_POLICY_DELAUNAY);
    if (class_id == NULL && prepare == NULL) return;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return;
    status = sixel_factory_get_default(&service);
    if (status != SIXEL_OK) goto end;
    factory = service;
    /* Only the shader and entry points are needed for precompilation. */
    status = sixel_gpu_palette_describe_rgbf32_lookup(factory, allocator,
                                                       lut_policy, 1, &program);
    if (prepare != NULL) {
        if (status == SIXEL_OK) prepare(&program);
        factory->vtbl->unref(factory);
        goto end;
    }
    if (status == SIXEL_OK) {
        status = factory->vtbl->create(factory, class_id, allocator, &object);
    }
    if (status == SIXEL_OK && method == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
        bluenoise = object;
        bluenoise->vtbl->prepare_lookup(bluenoise, &program);
        bluenoise->vtbl->unref(bluenoise);
    } else if (status == SIXEL_OK) {
        positional = object;
        positional->vtbl->prepare_lookup(positional, &program);
        positional->vtbl->unref(positional);
    }
    factory->vtbl->unref(factory);
end:
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
sixel_gpu_palette_apply_rgbf32(sixel_gpu_palette_request_t const *request)
{
    char const *class_id;
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_gpu_dither_rgbf32_interface_t *component;
    sixel_gpu_point_lookup_rgbf32_interface_t *point;
    sixel_gpu_fhedt_rgbf32_interface_t *fhedt;
    sixel_gpu_fhedt_positional_rgbf32_t fhedt_positional;
    sixel_fhedt_feedback_program_t fhedt_feedback;
    sixel_gpu_lookup_rgbf32_interface_t *lookup;
    sixel_gpu_cell_lookup_rgbf32_interface_t *cell;
    sixel_gpu_blockcull_rgbf32_interface_t *blockcull;
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup_program;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_gpu_positional_dither_rgbf32_interface_t *positional;
    sixel_gpu_bluenoise_dither_rgbf32_interface_t *bluenoise;
    sixel_gpu_bluenoise_rgbf32_request_t blue_request;
    sixel_gpu_fs_dither_rgbf32_interface_t *fs;
    sixel_gpu_fs_rgbf32_request_t fs_request;
    sixel_gpu_atkinson_dither_rgbf32_interface_t *atkinson;
    sixel_gpu_atkinson_rgbf32_request_t atkinson_request;
    sixel_gpu_jajuni_dither_rgbf32_interface_t *jajuni;
    sixel_gpu_jajuni_rgbf32_request_t jajuni_request;
    sixel_gpu_stucki_dither_rgbf32_interface_t *stucki;
    sixel_gpu_stucki_rgbf32_request_t stucki_request;
    sixel_gpu_burkes_dither_rgbf32_interface_t *burkes;
    sixel_gpu_burkes_rgbf32_request_t burkes_request;
    sixel_gpu_sierra1_dither_rgbf32_interface_t *sierra1;
    sixel_gpu_sierra1_rgbf32_request_t sierra1_request;
    sixel_gpu_sierra2_dither_rgbf32_interface_t *sierra2;
    sixel_gpu_sierra2_rgbf32_request_t sierra2_request;
    sixel_gpu_sierra3_dither_rgbf32_interface_t *sierra3;
    sixel_gpu_sierra3_rgbf32_request_t sierra3_request;
    sixel_gpu_lso2_dither_rgbf32_interface_t *lso2;
    sixel_gpu_lso2_rgbf32_request_t lso2_request;
    void *service;
    void *object;
    int cell_feedback, use_fhedt_feedback;
    SIXELSTATUS status;

    switch (request->method_for_diffuse) {
    case SIXEL_DIFFUSE_NONE:
        class_id = "dither/none.metal.float32";
        if (request->lut_policy == SIXEL_LUT_POLICY_ORDERED) {
            class_id = "lookup/ordered.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL) {
            class_id = "lookup/blockcull.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_5BIT) {
            class_id = "lookup/5bit.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_6BIT) {
            class_id = "lookup/6bit.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_CERTLUT) {
            class_id = "lookup/certlut.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_EYTZINGER) {
            class_id = "lookup/eytzinger.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_VPTREE) {
            class_id = "lookup/vptree.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_RBC) {
            class_id = "lookup/rbc.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS) {
            class_id = "lookup/mahalanobis.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_DELAUNAY) {
            class_id = "lookup/delaunay.metal.float32";
        } else if (request->lut_policy == SIXEL_LUT_POLICY_GRIDLUT) {
            class_id = "lookup/gridlut.metal.float32";
        }
        break;
    case SIXEL_DIFFUSE_A_DITHER:
    case SIXEL_DIFFUSE_X_DITHER:
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        class_id = sixel_gpu_palette_rgbf32_positional_class(
            request->method_for_diffuse);
        break;
    case SIXEL_DIFFUSE_FS:
        if (request->has_parallel_bands || request->fs_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 FS needs whole-frame scanning"
                " without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/fs.metal.float32";
        break;
    case SIXEL_DIFFUSE_ATKINSON:
        if (request->has_parallel_bands ||
                request->atkinson_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 atkinson needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/atkinson.metal.float32";
        break;
    case SIXEL_DIFFUSE_JAJUNI:
        if (request->has_parallel_bands ||
                request->jajuni_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 jajuni needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/jajuni.metal.float32";
        break;
    case SIXEL_DIFFUSE_STUCKI:
        if (request->has_parallel_bands ||
                request->stucki_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 stucki needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/stucki.metal.float32";
        break;
    case SIXEL_DIFFUSE_BURKES:
        if (request->has_parallel_bands ||
                request->burkes_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 burkes needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/burkes.metal.float32";
        break;
    case SIXEL_DIFFUSE_SIERRA1:
        if (request->has_parallel_bands ||
                request->sierra1_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 sierra1 needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/sierra1.metal.float32";
        break;
    case SIXEL_DIFFUSE_SIERRA2:
        if (request->has_parallel_bands ||
                request->sierra2_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 sierra2 needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/sierra2.metal.float32";
        break;
    case SIXEL_DIFFUSE_SIERRA3:
        if (request->has_parallel_bands ||
                request->sierra3_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 sierra3 needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/sierra3.metal.float32";
        break;
    case SIXEL_DIFFUSE_LSO2:
        if (request->has_parallel_bands ||
                request->lso2_fp32_target_offset) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal FP32 lso2 needs"
                " whole-frame scanning without a target color offset.");
            return SIXEL_FEATURE_ERROR;
        }
        class_id = "dither/lso2.metal.float32";
        break;
    default:
        return SIXEL_FEATURE_ERROR;
    }
    use_fhedt_feedback = request->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
        (request->method_for_diffuse == SIXEL_DIFFUSE_FS ||
         request->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON ||
         request->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI ||
         request->method_for_diffuse == SIXEL_DIFFUSE_STUCKI ||
         request->method_for_diffuse == SIXEL_DIFFUSE_BURKES ||
         request->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1 ||
         request->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2 ||
         request->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3 ||
         request->method_for_diffuse == SIXEL_DIFFUSE_LSO2);
    if (request->lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        if (!sixel_gpu_palette_fhedt_is_supported(request)) {
            sixel_helper_set_additional_message(
                "Metal FP32 FHEDT requires uniform weights and cache=0.");
            return SIXEL_FEATURE_ERROR;
        }
        if (!use_fhedt_feedback)
            class_id = "lookup/fhedt.metal.float32";
    }
    cell_feedback = sixel_gpu_palette_rgbf32_cell_lookup(request->lut_policy);
    allocator = request->allocator;
    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (status != SIXEL_OK) return status;
    }

    status = sixel_factory_get_default(&service);
    if (status == SIXEL_OK) {
        factory = service;
        lookup_program = NULL;
        if (use_fhedt_feedback) {
            status = sixel_lookup_fhedt_metal_float32_feedback(
                request->palette_float, request->ncolors,
                request->fhedt_resolution, request->fhedt_refine,
                request->fhedt_use_dist2, &fhedt_feedback, &program);
            if (status == SIXEL_OK) lookup_program = &program;
        } else if (request->lut_policy != SIXEL_LUT_POLICY_NONE &&
                request->lut_policy != SIXEL_LUT_POLICY_FHEDT &&
                request->method_for_diffuse != SIXEL_DIFFUSE_NONE) {
            status = sixel_gpu_palette_describe_rgbf32_lookup(factory,
                allocator, request->lut_policy, request->ncolors, &program);
            if (status == SIXEL_OK) lookup_program = &program;
        }
        if (status == SIXEL_OK) {
            status = factory->vtbl->create(factory, class_id,
                                           allocator, &object);
        }
        if (status == SIXEL_OK &&
                request->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
                lookup_program == NULL) {
            fhedt_positional.method = request->method_for_diffuse;
            fhedt_positional.width = request->width;
            fhedt_positional.strength = request->positional_strength;
            if (!request->positional_strength_override) {
                fhedt_positional.strength =
                    sixel_dither_positional_auto_strength(
                        request->method_for_diffuse, request->ncolors);
                if (request->method_for_diffuse == SIXEL_DIFFUSE_A_DITHER)
                    (void)sixel_option_resolve_registered_float_binding(
                        SIXEL_OPTION_SCHEMA_DIFFUSION, "a_dither",
                        SIXEL_SUBOPTION_BINDING_ID_2(a_dither_strength,
                            a_dither_strength_override),
                        &fhedt_positional.strength);
                else if (request->method_for_diffuse == SIXEL_DIFFUSE_X_DITHER)
                    (void)sixel_option_resolve_registered_float_binding(
                        SIXEL_OPTION_SCHEMA_DIFFUSION, "x_dither",
                        SIXEL_SUBOPTION_BINDING_ID_2(x_dither_strength,
                            x_dither_strength_override),
                        &fhedt_positional.strength);
            }
            fhedt_positional.options = request->bluenoise_fp32_options;
            fhedt_positional.gradient = request->bluenoise_gradient_map;
            fhedt_positional.gradient_size =
                request->bluenoise_gradient_map_size;
            fhedt_positional.gradient_width =
                request->bluenoise_gradient_width;
            fhedt_positional.gradient_height =
                request->bluenoise_gradient_height;
            fhedt = object;
            status = fhedt->vtbl->map_native(fhedt,
                (float const *)request->pixels, request->pixel_count,
                request->palette_float, request->ncolors,
                request->fhedt_resolution, request->fhedt_refine,
                request->fhedt_use_dist2,
                request->method_for_diffuse == SIXEL_DIFFUSE_NONE ? NULL :
                    &fhedt_positional,
                request->dest, request->dest_scratch, request->metal_input);
            fhedt->vtbl->unref(fhedt);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
                request->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL) {
            blockcull = object;
            status = blockcull->vtbl->map(blockcull,
                (float const *)request->pixels, request->width, request->height,
                request->palette_float, request->ncolors, request->dest);
            blockcull->vtbl->unref(blockcull);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
                (request->lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
                 request->lut_policy == SIXEL_LUT_POLICY_VPTREE ||
                 request->lut_policy == SIXEL_LUT_POLICY_RBC ||
                 request->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
                 request->lut_policy == SIXEL_LUT_POLICY_DELAUNAY)) {
            point = object;
            status = point->vtbl->map_native(point,
                (float const *)request->pixels, request->pixel_count,
                request->palette_float, request->ncolors, request->dest,
                request->dest_scratch, request->metal_input);
            point->vtbl->unref(point);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
                (request->lut_policy == SIXEL_LUT_POLICY_5BIT ||
                 request->lut_policy == SIXEL_LUT_POLICY_6BIT ||
                 request->lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
                 request->lut_policy == SIXEL_LUT_POLICY_CERTLUT)) {
            cell = object;
            status = cell->vtbl->map_native(cell,
                (float const *)request->pixels, request->pixel_count,
                request->palette_float, request->ncolors, request->dest,
                request->dest_scratch, request->metal_input);
            cell->vtbl->unref(cell);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
                request->lut_policy == SIXEL_LUT_POLICY_ORDERED) {
            lookup = object;
            status = lookup->vtbl->map(lookup,
                (float const *)request->pixels, request->pixel_count,
                request->palette_float, request->ncolors, request->dest);
            lookup->vtbl->unref(lookup);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_FS) {
            fs_request.pixels = (float const *)request->pixels;
            fs_request.width = request->width;
            fs_request.height = request->height;
            fs_request.palette = request->palette_float;
            fs_request.ncolors = request->ncolors;
            fs_request.scan = request->method_for_scan;
            fs_request.options = request->fs_fp32_options;
            fs_request.lookup_program = lookup_program;
            fs = object;
            status = cell_feedback
                ? fs->vtbl->apply_cells(fs, &fs_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : fs->vtbl->apply(fs, &fs_request, request->dest);
            fs->vtbl->unref(fs);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON) {
            atkinson_request.pixels = (float const *)request->pixels;
            atkinson_request.width = request->width;
            atkinson_request.height = request->height;
            atkinson_request.palette = request->palette_float;
            atkinson_request.ncolors = request->ncolors;
            atkinson_request.scan = request->method_for_scan;
            atkinson_request.options = request->atkinson_fp32_options;
            atkinson_request.lookup_program = lookup_program;
            atkinson = object;
            status = cell_feedback
                ? atkinson->vtbl->apply_cells(atkinson, &atkinson_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : atkinson->vtbl->apply(atkinson, &atkinson_request,
                    request->dest);
            atkinson->vtbl->unref(atkinson);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI) {
            jajuni_request.pixels = (float const *)request->pixels;
            jajuni_request.width = request->width;
            jajuni_request.height = request->height;
            jajuni_request.palette = request->palette_float;
            jajuni_request.ncolors = request->ncolors;
            jajuni_request.scan = request->method_for_scan;
            jajuni_request.options = request->jajuni_fp32_options;
            jajuni_request.lookup_program = lookup_program;
            jajuni = object;
            status = cell_feedback
                ? jajuni->vtbl->apply_cells(jajuni, &jajuni_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : jajuni->vtbl->apply(jajuni, &jajuni_request, request->dest);
            jajuni->vtbl->unref(jajuni);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_STUCKI) {
            stucki_request.pixels = (float const *)request->pixels;
            stucki_request.width = request->width;
            stucki_request.height = request->height;
            stucki_request.palette = request->palette_float;
            stucki_request.ncolors = request->ncolors;
            stucki_request.scan = request->method_for_scan;
            stucki_request.options = request->stucki_fp32_options;
            stucki_request.lookup_program = lookup_program;
            stucki = object;
            status = cell_feedback
                ? stucki->vtbl->apply_cells(stucki, &stucki_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : stucki->vtbl->apply(stucki, &stucki_request, request->dest);
            stucki->vtbl->unref(stucki);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_BURKES) {
            burkes_request.pixels = (float const *)request->pixels;
            burkes_request.width = request->width;
            burkes_request.height = request->height;
            burkes_request.palette = request->palette_float;
            burkes_request.ncolors = request->ncolors;
            burkes_request.scan = request->method_for_scan;
            burkes_request.options = request->burkes_fp32_options;
            burkes_request.lookup_program = lookup_program;
            burkes = object;
            status = cell_feedback
                ? burkes->vtbl->apply_cells(burkes, &burkes_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : burkes->vtbl->apply(burkes, &burkes_request, request->dest);
            burkes->vtbl->unref(burkes);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1) {
            sierra1_request.pixels = (float const *)request->pixels;
            sierra1_request.width = request->width;
            sierra1_request.height = request->height;
            sierra1_request.palette = request->palette_float;
            sierra1_request.ncolors = request->ncolors;
            sierra1_request.scan = request->method_for_scan;
            sierra1_request.options = request->sierra1_fp32_options;
            sierra1_request.lookup_program = lookup_program;
            sierra1 = object;
            status = cell_feedback
                ? sierra1->vtbl->apply_cells(sierra1, &sierra1_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : sierra1->vtbl->apply(sierra1, &sierra1_request,
                    request->dest);
            sierra1->vtbl->unref(sierra1);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2) {
            sierra2_request.pixels = (float const *)request->pixels;
            sierra2_request.width = request->width;
            sierra2_request.height = request->height;
            sierra2_request.palette = request->palette_float;
            sierra2_request.ncolors = request->ncolors;
            sierra2_request.scan = request->method_for_scan;
            sierra2_request.options = request->sierra2_fp32_options;
            sierra2_request.lookup_program = lookup_program;
            sierra2 = object;
            status = cell_feedback
                ? sierra2->vtbl->apply_cells(sierra2, &sierra2_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : sierra2->vtbl->apply(sierra2, &sierra2_request,
                    request->dest);
            sierra2->vtbl->unref(sierra2);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3) {
            sierra3_request.pixels = (float const *)request->pixels;
            sierra3_request.width = request->width;
            sierra3_request.height = request->height;
            sierra3_request.palette = request->palette_float;
            sierra3_request.ncolors = request->ncolors;
            sierra3_request.scan = request->method_for_scan;
            sierra3_request.options = request->sierra3_fp32_options;
            sierra3_request.lookup_program = lookup_program;
            sierra3 = object;
            status = cell_feedback
                ? sierra3->vtbl->apply_cells(sierra3, &sierra3_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : sierra3->vtbl->apply(sierra3, &sierra3_request,
                    request->dest);
            sierra3->vtbl->unref(sierra3);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_LSO2) {
            lso2_request.pixels = (float const *)request->pixels;
            lso2_request.width = request->width;
            lso2_request.height = request->height;
            lso2_request.palette = request->palette_float;
            lso2_request.ncolors = request->ncolors;
            lso2_request.scan = request->method_for_scan;
            lso2_request.options = request->lso2_fp32_options;
            lso2_request.lookup_program = lookup_program;
            lso2 = object;
            status = cell_feedback
                ? lso2->vtbl->apply_cells(lso2, &lso2_request,
                    request->metal_input, request->dest_scratch,
                    request->dest)
                : lso2->vtbl->apply(lso2, &lso2_request, request->dest);
            lso2->vtbl->unref(lso2);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
            sixel_gpu_palette_blue_request(request, &blue_request);
            bluenoise = object;
            if (request->dest_scratch && request->metal_input != NULL) {
                status = bluenoise->vtbl->apply_in_native_scratch(bluenoise,
                    &blue_request, lookup_program, request->metal_input,
                    request->dest);
            } else {
                status = (request->dest_scratch
                    ? bluenoise->vtbl->apply_in_scratch
                    : bluenoise->vtbl->apply_with_lookup)(bluenoise,
                    &blue_request, lookup_program, request->dest);
            }
            bluenoise->vtbl->unref(bluenoise);
        } else if (status == SIXEL_OK &&
                request->method_for_diffuse != SIXEL_DIFFUSE_NONE) {
            positional = object;
            if (request->dest_scratch && request->metal_input != NULL) {
                status = positional->vtbl->apply_in_native_scratch(positional,
                    (float const *)request->pixels, request->width,
                    request->height, request->palette_float, request->ncolors,
                    request->positional_strength,
                    request->positional_strength_override, lookup_program,
                    request->metal_input, request->dest);
            } else {
                status = (request->dest_scratch
                    ? positional->vtbl->apply_in_scratch
                    : positional->vtbl->apply_with_lookup)(positional,
                    (float const *)request->pixels, request->width,
                    request->height, request->palette_float, request->ncolors,
                    request->positional_strength,
                    request->positional_strength_override, lookup_program,
                    request->dest);
            }
            positional->vtbl->unref(positional);
        } else if (status == SIXEL_OK) {
            component = object;
            status = component->vtbl->apply(component,
                (float const *)request->pixels, request->pixel_count,
                request->palette_float, request->ncolors, request->dest);
            component->vtbl->unref(component);
        }
        factory->vtbl->unref(factory);
    }
    if (request->allocator == NULL) sixel_allocator_unref(allocator);
    return status;
}
#elif defined(SIXEL_GPU_PALETTE_USE_VULKAN)
static SIXELSTATUS
sixel_gpu_palette_apply_rgbf32(sixel_gpu_palette_request_t const *request)
{
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_gpu_dither_rgbf32_interface_t *plain;
    sixel_gpu_bluenoise_dither_rgbf32_interface_t *bluenoise;
    sixel_gpu_bluenoise_rgbf32_request_t blue_request;
    sixel_gpu_positional_dither_rgbf32_interface_t *positional;
    char const *class_id;
    void *service, *object;
    SIXELSTATUS status;

    if (request->lut_policy != SIXEL_LUT_POLICY_NONE ||
            request->delta_queries || request->transparent_mask ||
            request->pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32) {
        if (request->method_for_diffuse == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
            sixel_gpu_palette_blue_request(request, &blue_request);
            return sixel_gpu_vulkan_map_rgbf32(request, &blue_request);
        }
        return sixel_gpu_vulkan_map_rgbf32(request, NULL);
    }
    switch (request->method_for_diffuse) {
    case SIXEL_DIFFUSE_NONE:
        class_id = "dither/none.vulkan.float32";
        break;
    case SIXEL_DIFFUSE_A_DITHER:
        class_id = "dither/a_dither.vulkan.float32";
        break;
    case SIXEL_DIFFUSE_X_DITHER:
        class_id = "dither/x_dither.vulkan.float32";
        break;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        class_id = "dither/bluenoise.vulkan.float32";
        break;
    default:
        return sixel_gpu_vulkan_map_rgbf32(request, NULL);
    }
    allocator = request->allocator;
    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (status != SIXEL_OK) return status;
    }
    status = sixel_factory_get_default(&service);
    if (status == SIXEL_OK) {
        factory = service;
        status = factory->vtbl->create(factory, class_id, allocator, &object);
        factory->vtbl->unref(factory);
    }
    if (request->allocator == NULL) sixel_allocator_unref(allocator);
    if (status != SIXEL_OK) return status;
    if (request->method_for_diffuse == SIXEL_DIFFUSE_NONE) {
        plain = object;
        status = plain->vtbl->apply(plain, (float const *)request->pixels,
            request->pixel_count, request->palette_float, request->ncolors,
            request->dest);
        plain->vtbl->unref(plain);
    } else if (request->method_for_diffuse == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
        sixel_gpu_palette_blue_request(request, &blue_request);
        bluenoise = object;
        status = bluenoise->vtbl->apply(bluenoise, &blue_request,
            request->dest);
        bluenoise->vtbl->unref(bluenoise);
    } else {
        positional = object;
        status = positional->vtbl->apply(positional,
            (float const *)request->pixels, request->width, request->height,
            request->palette_float, request->ncolors,
            request->positional_strength, request->positional_strength_override,
            request->dest);
        positional->vtbl->unref(positional);
    }
    return status;
}
#endif

SIXELSTATUS
sixel_gpu_palette_apply(sixel_gpu_palette_request_t const *request)
{
    SIXELSTATUS status;
    sixel_gpu_palette_request_t effective;
    sixel_gpu_dither_program_t const *dither_program;

    status = SIXEL_FALSE;
    memset(&effective, 0, sizeof(effective));
    if (request == NULL) {
        sixel_helper_set_additional_message(
            "gpu palette apply: request is null.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->policy == SIXEL_GPU_POLICY_OFF) {
        return SIXEL_FALSE;
    }
#if defined(HAVE_METAL) || defined(SIXEL_GPU_PALETTE_USE_VULKAN)
    /* Enable the FP32 path for explicit offload before calibrating AUTO.
     * It uses typed inputs and does not enter the byte program registry. */
#if defined(SIXEL_GPU_PALETTE_USE_VULKAN)
    if (SIXEL_WORKFORMAT_IS_FLOAT32(request->pixelformat) &&
#else
    if (request->pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
#endif
            (request->policy == SIXEL_GPU_POLICY_OFFLOAD ||
             sixel_gpu_palette_policy_is_force(request->policy)) &&
            request->dest != NULL && request->pixels != NULL &&
            request->palette_float != NULL &&
            request->width > 0 && request->height > 0 &&
            request->pixel_count <= UINT32_MAX &&
            (size_t)request->width <= SIZE_MAX / (3u * sizeof(float)) /
                (size_t)request->height &&
            request->pixel_count ==
                (size_t)request->width * (size_t)request->height &&
            request->ncolors > 0 && request->ncolors <= SIXEL_PALETTE_MAX &&
            request->palette_float_depth == 3 * (int)sizeof(float) &&
            request->palette_float_size >= (size_t)request->ncolors *
                (size_t)request->palette_float_depth &&
            sixel_gpu_palette_supports_rgbf32(request->lut_policy,
                request->method_for_diffuse) &&
#if defined(HAVE_METAL)
            request->transparent_mask == NULL &&
#else
            (request->transparent_mask == NULL ||
             (request->transparent_mask_size >= request->pixel_count &&
              request->transparent_keycolor >= 0 &&
              request->transparent_keycolor < SIXEL_PALETTE_MAX)) &&
#endif
            !request->sixdelta_enabled &&
            !request->has_6delta_accumulation && request->rows_ready == NULL &&
            request->cancel == NULL) {
        status = sixel_gpu_palette_apply_rgbf32(request);
        return status == SIXEL_OK ||
            sixel_gpu_palette_policy_is_force(request->policy)
            ? status : SIXEL_FALSE;
    }
#endif
    if (!sixel_gpu_palette_request_is_supported(request)) {
        if (sixel_gpu_palette_policy_is_force(request->policy)) {
            sixel_helper_set_additional_message(
                "gpu palette apply: request shape is not supported.");
            return SIXEL_BAD_ARGUMENT;
        }
        return SIXEL_FALSE;
    }
    if (request->policy == SIXEL_GPU_POLICY_AUTO &&
            request->pixel_count < request->auto_threshold) {
        return SIXEL_FALSE;
    }

    effective = *request;
    dither_program = sixel_gpu_dither_byte_program(request->method_for_diffuse);
    if (dither_program != NULL) {
        status = dither_program->resolve(&effective, request);
        if (status != SIXEL_OK) {
            return sixel_gpu_palette_policy_is_force(request->policy)
                ? status : SIXEL_FALSE;
        }
    }
    effective.dither_program = dither_program;
    if (dither_program == NULL || !sixel_gpu_palette_has_engine()) {
        if (sixel_gpu_palette_policy_is_force(request->policy)) {
            sixel_helper_set_additional_message(
                "gpu palette apply: no GPU engine is available.");
            return SIXEL_FEATURE_ERROR;
        }
        return SIXEL_FALSE;
    }

#if defined(HAVE_METAL) || defined(SIXEL_GPU_PALETTE_USE_VULKAN) || \
    defined(HAVE_WEBGPU)
    /* The compatibility root resolves the AUTO lookup before preparing
     * its backend program. */
    status = sixel_gpu_lookup_compat_apply(&effective);
    if (status == SIXEL_OK) {
        return SIXEL_OK;
    }
    if (sixel_gpu_palette_policy_is_force(request->policy)) {
        return status;
    }
#else
    status = SIXEL_FALSE;
#endif

    (void)status;
    return SIXEL_FALSE;
}



SIXEL_INTERNAL_API int
sixel_gpu_palette_plan_available(void)
{
    /* Both Metal and Vulkan now carry every registered lookup program.
     * Keep the device probe so unavailable hardware still skips GPU tests. */
    return sixel_gpu_palette_has_engine();
}

SIXEL_INTERNAL_API int
sixel_gpu_palette_lookup_available(int kind)
{
    sixel_gpu_device_interface_t *device;
    int served;

    device = NULL;
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK || device == NULL) {
        return 0;
    }
    served = sixel_gpu_lookup_has_program(kind,
        device->vtbl->program_format(device));
    device->vtbl->unref(device);
    return served;
}

SIXEL_INTERNAL_API int
sixel_gpu_palette_rows_per_chunk(int width, int height)
{
    int bands;

    if (width <= 0 || height < 12 ||
            (size_t)width < (SIXEL_GPU_PALETTE_AUTO_THRESHOLD_DEFAULT +
                (size_t)height - 1u) / (size_t)height) {
        return 0;
    }
    /* Aim for six groups, aligned to the consumer's six-row bands. Geometry
     * scales with the raster rather than fixing a video-specific row count. */
    bands = height / 6 + (height % 6 != 0);
    return ((bands + 5) / 6) * 6;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_palette_apply_prepared(sixel_gpu_palette_request_t const *request)
{
    if (!sixel_gpu_palette_request_is_supported(request)) {
        return SIXEL_BAD_ARGUMENT;
    }
#if defined(HAVE_METAL) || defined(SIXEL_GPU_PALETTE_USE_VULKAN) || \
    defined(HAVE_WEBGPU)
    return sixel_gpu_lookup_compat_apply(request);
#else
    return SIXEL_FEATURE_ERROR;
#endif
}

#if !defined(HAVE_METAL) && !defined(SIXEL_GPU_PALETTE_USE_VULKAN)
int
sixel_gpu_device_shares_frames(sixel_gpu_device_interface_t *device)
{
    (void)device;
    return 0;
}

SIXELSTATUS
sixel_gpu_device_create_frame_buffer(sixel_gpu_device_interface_t *device,
    size_t bytes, sixel_gpu_buffer_interface_t **result)
{
    (void)device;
    (void)bytes;
    *result = NULL;
    return SIXEL_FEATURE_ERROR;
}

#if !defined(HAVE_WEBGPU)
SIXELSTATUS
sixel_gpu_device_acquire(sixel_gpu_device_interface_t **device)
{
    if (device == NULL) return SIXEL_BAD_ARGUMENT;
    *device = NULL;
    return SIXEL_FEATURE_ERROR;
}

SIXELSTATUS
sixel_gpu_program_prepare(sixel_gpu_device_interface_t *device,
    sixel_gpu_lookup_plan_interface_t *plan,
    sixel_gpu_dither_program_t const *dither, sixel_gpu_program_t **program)
{
    (void)device;
    (void)plan;
    (void)dither;
    if (program == NULL) return SIXEL_BAD_ARGUMENT;
    *program = NULL;
    return SIXEL_FEATURE_ERROR;
}

void
sixel_gpu_program_destroy(sixel_gpu_program_t *program)
{
    (void)program;
}
#endif
#endif

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
