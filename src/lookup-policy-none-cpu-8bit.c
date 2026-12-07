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

#include <limits.h>
#include <string.h>

#include "simd-config.h"

#include "cpu.h"
#include "loader-common.h"
#include "lookup-policy-none-cpu-8bit.h"
#include "lookup-rgb-cpu-8bit-simd.inc.h"
#include "sixel_atomic.h"

#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
enum {
    SIXEL_LOOKUP_NONE_SCALAR,
    SIXEL_LOOKUP_NONE_DOTPROD,
    SIXEL_LOOKUP_NONE_I8MM
};
#endif

typedef struct sixel_lookup_policy_none_8bit_object {
    sixel_lookup_policy_interface_t base;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    unsigned char const *palette;
    int depth;
    int reqcolor;
    int trace_lookup;
    int trace_point;
#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
    int kernel;
#endif
#if SIXEL_SIMD_NEON_DOTPROD
    int point_dotprod;
    uint32_t dotprod[SIXEL_PALETTE_MAX];
#endif
#if SIXEL_SIMD_NEON_I8MM
    struct {
        uint64_t colors[SIXEL_PALETTE_MAX];
        uint64_t bias[SIXEL_PALETTE_MAX / 2];
    } i8mm;
#endif
} sixel_lookup_policy_none_8bit_object_t;

static sixel_lookup_policy_none_8bit_object_t *
sixel_lookup_policy_none_8bit_from_base(sixel_lookup_policy_interface_t *policy)
{
    return (sixel_lookup_policy_none_8bit_object_t *)(void *)policy;
}

static sixel_lookup_policy_none_8bit_object_t const *
sixel_lookup_policy_none_8bit_from_base_const(
    sixel_lookup_policy_interface_t const *policy)
{
    return (sixel_lookup_policy_none_8bit_object_t const *)(void const *)policy;
}

static int
sixel_lookup_policy_none_map_core(unsigned char const *pixel,
                                  int depth,
                                  unsigned char const *palette,
                                  int reqcolor)
{
    int result;
    int diff;
    int r;
    int i;
    int n;
    int distant;

    result = -1;
    diff = INT_MAX;

    for (i = 0; i < reqcolor; ++i) {
        distant = 0;
        r = pixel[0] - palette[i * depth + 0];
        distant += r * r;
        for (n = 1; n < depth; ++n) {
            r = pixel[n] - palette[i * depth + n];
            distant += r * r;
        }
        if (distant < diff) {
            diff = distant;
            result = i;
        }
    }

    return result;
}

static void
sixel_lookup_policy_none_8bit_ref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_none_8bit_object_t *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_none_8bit_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_lookup_policy_none_8bit_unref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_none_8bit_object_t *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_none_8bit_from_base(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1U);
    if (previous == 1U) {
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_lookup_policy_none_8bit_prepare(
    sixel_lookup_policy_interface_t *policy,
    sixel_lookup_policy_prepare_request_t const *request)
{
    sixel_lookup_policy_none_8bit_object_t *object;
#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
    unsigned char const *left;
    int i;
#endif
#if SIXEL_SIMD_NEON_I8MM
    unsigned char const *right;
    int partner;
#endif

    if (policy == NULL || request == NULL || request->palette == NULL
            || request->depth <= 0 || request->reqcolor <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_lookup_policy_none_8bit_from_base(policy);
    object->palette = request->palette;
    object->depth = request->depth;
    object->reqcolor = request->reqcolor;
    object->trace_lookup = sixel_trace_topic_is_enabled("lookup_cpu");
    object->trace_point = sixel_trace_topic_is_enabled("lookup_cpu_point");
#if SIXEL_SIMD_NEON_DOTPROD
    object->point_dotprod = 0;
#endif

#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
    object->kernel = SIXEL_LOOKUP_NONE_SCALAR;
    if (request->pixelformat != SIXEL_PIXELFORMAT_RGB888 || object->depth != 3
            || object->reqcolor < 4 || object->reqcolor > SIXEL_PALETTE_MAX) {
        return SIXEL_OK;
    }
#endif
#if SIXEL_SIMD_NEON_DOTPROD
    if (sixel_cpu_neon_dotprod_available()) {
        object->kernel = SIXEL_LOOKUP_NONE_DOTPROD;
        object->point_dotprod = 1;
        for (i = 0; i < object->reqcolor; ++i) {
            left = object->palette + 3 * i;
            object->dotprod[i] =
                sixel_lookup_rgb8_pack(left) | ((uint32_t)i << 24);
        }
        /* Pad the last point-search group with the final valid candidate.
         * Its original index remains intact, including palette index 255. */
        for (; (i & 3) != 0; ++i) {
            object->dotprod[i] = object->dotprod[object->reqcolor - 1];
        }
    }
#endif
#if SIXEL_SIMD_NEON_I8MM
    if (sixel_cpu_neon_i8mm_available()) {
        object->kernel = SIXEL_LOOKUP_NONE_I8MM;
        /* Prepack the full palette once. An odd final color pairs with
         * itself and keeps its original index in both score lanes. */
        for (i = 0; i < object->reqcolor; i += 2) {
            partner = i + 1 < object->reqcolor ? i + 1 : i;
            left = object->palette + 3 * i;
            right = object->palette + 3 * partner;
            object->i8mm.colors[i] = sixel_lookup_rgb8_pack(left);
            object->i8mm.colors[i + 1] = sixel_lookup_rgb8_pack(right);
            object->i8mm.bias[i / 2] = sixel_lookup_rgb8_pair(
                sixel_lookup_rgb8_bias(left) | (uint32_t)i,
                sixel_lookup_rgb8_bias(right) | (uint32_t)partner);
        }
    }
#endif

    return SIXEL_OK;
}

#if SIXEL_SIMD_NEON_DOTPROD
/* Accel: LOOKUP-NONE neon */
SIXEL_TARGET_NEON_DOTPROD
static int
sixel_lookup_policy_none_point_dotprod(unsigned char const *pixel,
    uint32_t const *palette, int ncolors)
{
    uint8x16_t query, delta;
    uint32x4_t colors, distance, keys, minimum;
    int i;

    query = vreinterpretq_u8_u32(vdupq_n_u32(sixel_lookup_rgb8_pack(pixel)));
    minimum = vdupq_n_u32(UINT32_MAX);
    for (i = 0; i < ncolors; i += 4) {
        colors = vld1q_u32(palette + i);
        delta = vabdq_u8(query, vreinterpretq_u8_u32(colors));
        /* Clear the index byte before squaring. Put it in the final key
         * so the vector reduction preserves the first palette index at ties. */
        delta = vreinterpretq_u8_u32(vandq_u32(
            vreinterpretq_u32_u8(delta), vdupq_n_u32(0xffffffU)));
        distance = vdotq_u32(vdupq_n_u32(0), delta, delta);
        keys = vsliq_n_u32(vshrq_n_u32(colors, 24), distance, 8);
        minimum = vminq_u32(minimum, keys);
    }
    return (int)(vminvq_u32(minimum) & 255U);
}
#endif

static int
sixel_lookup_policy_none_map_pixel_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel)
{
    sixel_lookup_policy_none_8bit_object_t const *object;

    object = NULL;
    if (policy == NULL || pixel == NULL) {
        return 0;
    }

    object = sixel_lookup_policy_none_8bit_from_base_const(policy);
    if (object->palette == NULL || object->depth <= 0
            || object->reqcolor <= 0) {
        return 0;
    }

#if SIXEL_SIMD_NEON_DOTPROD
    if (object->point_dotprod) {
        if (object->trace_point) {
            sixel_trace_topic_message("lookup_cpu_point",
                "policy=none point=dotprod");
        }
        return sixel_lookup_policy_none_point_dotprod(
            pixel, object->dotprod, object->reqcolor);
    }
#endif
    if (object->trace_point) {
        sixel_trace_topic_message("lookup_cpu_point",
            "policy=none point=scalar");
    }
    return sixel_lookup_policy_none_map_core(pixel,
                                             object->depth,
                                             object->palette,
                                             object->reqcolor);
}

/* This policy has no use for a scan hint; the result is map_pixel()'s. */
static int
sixel_lookup_policy_none_map_pixel_hint_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel,
    int hint)
{
    (void)hint;
    return sixel_lookup_policy_none_map_pixel_8bit(policy, pixel);
}

/* The bulk interface evaluates several independent queries per group. */
static void
sixel_lookup_policy_none_map_pixels_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixels, size_t count, int pixel_stride,
    sixel_index_t *result, int result_stride, void *workspace)
{
    sixel_lookup_policy_none_8bit_object_t const *object;
#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
    size_t n;
#endif

    if (policy == NULL || count == 0) {
        return;
    }
    object = sixel_lookup_policy_none_8bit_from_base_const(policy);
#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
    if (pixels != NULL && count >= 4
            && object->kernel != SIXEL_LOOKUP_NONE_SCALAR) {
        for (;;) {
            n = count < SIXEL_LOOKUP_RGB8_RUN ? count : SIXEL_LOOKUP_RGB8_RUN;
#if SIXEL_SIMD_NEON_I8MM
            if (object->kernel == SIXEL_LOOKUP_NONE_I8MM) {
                if (object->trace_lookup) {
                    sixel_trace_topic_message("lookup_cpu",
                        "policy=none kernel=i8mm pixels=%d colors=%d",
                        (int)n, object->reqcolor);
                }
                sixel_lookup_rgb8_i8mm(pixels, n, pixel_stride,
                    object->i8mm.colors, object->i8mm.bias,
                    (object->reqcolor + 1) / 2, result, result_stride);
            } else
#endif
            {
#if SIXEL_SIMD_NEON_DOTPROD
                if (object->trace_lookup) {
                    sixel_trace_topic_message("lookup_cpu",
                        "policy=none kernel=dotprod pixels=%d colors=%d",
                        (int)n, object->reqcolor);
                }
                sixel_lookup_rgb8_dotprod(pixels, n, pixel_stride,
                    object->dotprod, object->reqcolor, result,
                    result_stride);
#endif
            }
            count -= n;
            if (count == 0) {
                return;
            }
            pixels += (ptrdiff_t)n * pixel_stride;
            result += (ptrdiff_t)n * result_stride;
        }
    }
#endif
    if (object->trace_lookup) {
        sixel_trace_topic_message("lookup_cpu", "policy=none kernel=scalar");
    }
    sixel_lookup_policy_map_pixels_default(policy, pixels, count,
                                            pixel_stride, result,
                                            result_stride, workspace);
}

static int
sixel_lookup_policy_none_8bit_get_kind(
    sixel_lookup_policy_interface_t const *policy)
{
    (void)policy;
    return SIXEL_LUT_POLICY_NONE;
}

static sixel_lookup_policy_vtbl_t
    g_sixel_lookup_policy_none_8bit_vtbl = {
    sixel_lookup_policy_none_8bit_ref,
    sixel_lookup_policy_none_8bit_unref,
    sixel_lookup_policy_none_8bit_prepare,
    sixel_lookup_policy_none_map_pixel_8bit,
    sixel_lookup_policy_none_map_pixel_hint_8bit,
    sixel_lookup_policy_none_map_pixels_8bit,
    NULL,
    sixel_lookup_policy_none_8bit_get_kind,
    NULL,
};

#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_lookup_policy_none_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_lookup_policy_none_8bit_object_t *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_lookup_policy_none_8bit_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_none_8bit_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    memset(object, 0, sizeof(*object));
    object->base.vtbl = &g_sixel_lookup_policy_none_8bit_vtbl;
    object->ref = 1U;
    object->allocator = allocator;
    sixel_allocator_ref(allocator);
    *policy = &object->base;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
