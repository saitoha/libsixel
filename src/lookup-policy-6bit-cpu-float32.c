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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if HAVE_FLOAT_H
# include <float.h>
#endif

#include "loader-common.h"
#include "lookup-policy-6bit-cpu-float32.h"
#include "options.h"
#include "pixelformat.h"
#include "sixel_atomic.h"

#define SIXEL_LUT_DENSE_EMPTY_float32 (-1)
#define SIXEL_LOOKUP_POLICY_BIT6_FILTER_MAX_float32 256

/*
 * IDL (internal contract)
 *
 * class Lookup6Bit : ILookupPolicy {
 *   ref();
 *   unref();
 *   prepare(request);
 *   map_pixel(pixel);
 * }
 */

typedef struct sixel_lookup_policy_bit6_object_float32 {
    sixel_lookup_policy_interface_t base;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    int prepared;
    struct {
        int depth;
        int ncolors;
        float weights[3];
        float *palette;
        /* Planar double copy of palette for the exhaustive scan, or NULL. */
        double *planar;
        /* Planar float copy for the filtered scan, or NULL. */
        float *planar32;
        sixel_allocator_t *allocator;
    } state_float;
    int parallel_dither_active;
    int shared_instance_enabled;
} sixel_lookup_policy_bit6_object_t_float32;

static sixel_lookup_policy_bit6_object_t_float32 *
sixel_lookup_policy_bit6_from_base_float32(sixel_lookup_policy_interface_t
    *policy)
{
    return (sixel_lookup_policy_bit6_object_t_float32 *)(void *)policy;
}

static sixel_lookup_policy_bit6_object_t_float32 const *
sixel_lookup_policy_bit6_from_base_const_float32(
    sixel_lookup_policy_interface_t const *policy)
{
    return (sixel_lookup_policy_bit6_object_t_float32 const *)(void const
        *)policy;
}

static float
sixel_lookup_policy_bit6_float_component(float const *palette,
                                         int depth,
                                         int index,
                                         int axis)
{
    enum { SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS = 3 };
    int clamped_axis;

    clamped_axis = axis;
    if (clamped_axis < 0) {
        clamped_axis = 0;
    } else if (clamped_axis >= SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS) {
        clamped_axis = SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS - 1;
    }

    return palette[index * depth + clamped_axis];
}

static double
sixel_lookup_policy_bit6_float_distance(
    sixel_lookup_policy_bit6_object_t_float32 const *object,
    float const *sample,
    int palette_index)
{
    enum { SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS = 3 };
    double diff;
    double distance;
    int component;

    /* Widen before subtraction: finite float coordinates can have squared
     * distances beyond FLT_MAX. Keep palette storage and metric unchanged. */
    diff = 0.0;
    distance = 0.0;
    component = 0;
    for (component = 0; component < SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS;
            ++component) {
        diff = (double)sample[component]
             - sixel_lookup_policy_bit6_float_component(
                   object->state_float.palette,
                   object->state_float.depth,
                   palette_index,
                   component);
        diff *= diff;
        diff *= object->state_float.weights[component];
        distance += diff;
    }

    return distance;
}

static int
sixel_lookup_policy_bit6_float_linear_search(
    sixel_lookup_policy_bit6_object_t_float32 const *object,
    float const *sample)
{
    int index;
    int best_index;
    double distance;
    double best_distance;

    index = 0;
    best_index = 0;
    distance = 0.0f;
    best_distance = DBL_MAX;
    if (object == NULL || sample == NULL || object->state_float.ncolors <= 0) {
        return 0;
    }

    for (index = 0; index < object->state_float.ncolors; ++index) {
        distance = sixel_lookup_policy_bit6_float_distance(
            object,
            sample,
            index);
        if (distance < best_distance) {
            best_distance = distance;
            best_index = index;
        }
    }

    return best_index;
}

static void
sixel_lookup_policy_bit6_free_planar(
    sixel_lookup_policy_bit6_object_t_float32 *object)
{
    if (object->state_float.planar != NULL
            && object->state_float.allocator != NULL) {
        sixel_allocator_free(object->state_float.allocator,
                             object->state_float.planar);
    }
    object->state_float.planar = NULL;
    if (object->state_float.planar32 != NULL
            && object->state_float.allocator != NULL) {
        sixel_allocator_free(object->state_float.allocator,
                             object->state_float.planar32);
    }
    object->state_float.planar32 = NULL;
}

/*
 * The filtered scan bounds float rounding relative to the true distance,
 * which needs finite coordinates and weights that keep products far from
 * the float overflow and underflow limits.  Other palettes keep the double
 * scan.
 */
static void
sixel_lookup_policy_bit6_build_planar32(
    sixel_lookup_policy_bit6_object_t_float32 *object)
{
    float *planar32;
    float value;
    size_t ncolors;
    size_t index;
    size_t component;

    ncolors = (size_t)object->state_float.ncolors;
    if (ncolors > SIXEL_LOOKUP_POLICY_BIT6_FILTER_MAX_float32) {
        return;
    }
    for (component = 0U; component < 3U; ++component) {
        value = object->state_float.weights[component];
        if (!(value >= 0x1p-20f && value <= 0x1p20f)) {
            return;
        }
    }
    for (index = 0U; index < ncolors * 3U; ++index) {
        value = object->state_float.palette[index];
        if (!(value >= -0x1p40f && value <= 0x1p40f)) {
            return;
        }
    }
    planar32 = (float *)sixel_allocator_malloc(
        object->state_float.allocator, ncolors * 3U * sizeof(float));
    if (planar32 == NULL) {
        return;
    }
    for (component = 0U; component < 3U; ++component) {
        for (index = 0U; index < ncolors; ++index) {
            planar32[component * ncolors + index] =
                object->state_float.palette[index * 3U + component];
        }
    }
    object->state_float.planar32 = planar32;
}

/* Allocation failure keeps the original scan; it changes only speed. */
static void
sixel_lookup_policy_bit6_build_planar(
    sixel_lookup_policy_bit6_object_t_float32 *object)
{
    double *planar;
    size_t ncolors;
    size_t index;
    size_t component;

    sixel_lookup_policy_bit6_free_planar(object);
    if (object->state_float.palette == NULL
            || object->state_float.depth != 3
            || object->state_float.ncolors <= 0) {
        return;
    }
    ncolors = (size_t)object->state_float.ncolors;
    planar = (double *)sixel_allocator_malloc(object->state_float.allocator,
                                              ncolors * 3U * sizeof(double));
    if (planar == NULL) {
        return;
    }
    for (component = 0U; component < 3U; ++component) {
        for (index = 0U; index < ncolors; ++index) {
            planar[component * ncolors + index] = (double)
                object->state_float.palette[index * 3U + component];
        }
    }
    object->state_float.planar = planar;
    sixel_lookup_policy_bit6_build_planar32(object);
}

/*
 * Same result as float_linear_search().  Each distance repeats its
 * operations in the same order.  Four lanes scan interleaved indexes; a
 * strict comparison keeps the lowest index of each lane's minimum, and the
 * merge breaks equal distances toward the lower index, which reproduces
 * the single ordered scan.  Selects instead of branches keep the loop free
 * of data-dependent jumps.
 */
static int
sixel_lookup_policy_bit6_float_planar_search(
    sixel_lookup_policy_bit6_object_t_float32 const *object,
    float const *sample)
{
    enum { SIXEL_LOOKUP_POLICY_BIT6_LANES = 4 };
    double const *p0;
    double const *p1;
    double const *p2;
    double s0;
    double s1;
    double s2;
    double w0;
    double w1;
    double w2;
    double diff;
    double distance;
    double best_distance[SIXEL_LOOKUP_POLICY_BIT6_LANES];
    int best_index[SIXEL_LOOKUP_POLICY_BIT6_LANES];
    int ncolors;
    int index;
    int lane;
    int better;
    int result;
    double result_distance;

    ncolors = object->state_float.ncolors;
    p0 = object->state_float.planar;
    p1 = p0 + ncolors;
    p2 = p1 + ncolors;
    s0 = (double)sample[0];
    s1 = (double)sample[1];
    s2 = (double)sample[2];
    w0 = (double)object->state_float.weights[0];
    w1 = (double)object->state_float.weights[1];
    w2 = (double)object->state_float.weights[2];
    for (lane = 0; lane < SIXEL_LOOKUP_POLICY_BIT6_LANES; ++lane) {
        best_distance[lane] = DBL_MAX;
        best_index[lane] = -1;
    }

    for (index = 0; index + SIXEL_LOOKUP_POLICY_BIT6_LANES <= ncolors;
            index += SIXEL_LOOKUP_POLICY_BIT6_LANES) {
        for (lane = 0; lane < SIXEL_LOOKUP_POLICY_BIT6_LANES; ++lane) {
            diff = s0 - p0[index + lane];
            diff *= diff;
            diff *= w0;
            distance = 0.0 + diff;
            diff = s1 - p1[index + lane];
            diff *= diff;
            diff *= w1;
            distance += diff;
            diff = s2 - p2[index + lane];
            diff *= diff;
            diff *= w2;
            distance += diff;
            better = distance < best_distance[lane];
            best_distance[lane] = better ? distance : best_distance[lane];
            best_index[lane] = better ? index + lane : best_index[lane];
        }
    }
    for (lane = 0; index < ncolors; ++index, ++lane) {
        diff = s0 - p0[index];
        diff *= diff;
        diff *= w0;
        distance = 0.0 + diff;
        diff = s1 - p1[index];
        diff *= diff;
        diff *= w1;
        distance += diff;
        diff = s2 - p2[index];
        diff *= diff;
        diff *= w2;
        distance += diff;
        if (distance < best_distance[lane]) {
            best_distance[lane] = distance;
            best_index[lane] = index;
        }
    }

    /* A lane that never beats DBL_MAX keeps -1; the plain scan returns 0. */
    result = 0;
    result_distance = DBL_MAX;
    for (lane = 0; lane < SIXEL_LOOKUP_POLICY_BIT6_LANES; ++lane) {
        if (best_index[lane] < 0) {
            continue;
        }
        if (best_distance[lane] < result_distance
                || (best_distance[lane] == result_distance
                    && best_index[lane] < result)) {
            result_distance = best_distance[lane];
            result = best_index[lane];
        }
    }

    return result;
}

/*
 * Same result as float_linear_search(), with most candidates rejected by a
 * float pass.
 *
 * Each float distance takes at most six roundings of relative size 2^-24
 * from the true distance D, plus an absolute error far below 2^-100 for the
 * weight and coordinate ranges accepted by build_planar32().  The double
 * distances that decide the answer are within 6 * 2^-53 of D.  Let m be the
 * smallest float distance.  The answer of the double scan, and any equal
 * double distance at a lower index, has a float distance below
 * m * (1 + 2^-18) + 2^-98, so it survives the filter.  Survivors are then
 * compared by the original double distance, ties going to the lower index.
 *
 * The float pass keeps one running minimum per lane so the minimum does not
 * form one long dependency chain, and a lane whose minimum misses the
 * threshold holds no survivor.
 */
static int
sixel_lookup_policy_bit6_float_filter_search(
    sixel_lookup_policy_bit6_object_t_float32 const *object,
    float const *sample)
{
    enum { SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES = 16 };
    float distances[SIXEL_LOOKUP_POLICY_BIT6_FILTER_MAX_float32];
    float minimums[SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES];
    float const *q0;
    float const *q1;
    float const *q2;
    float s0;
    float s1;
    float s2;
    float w0;
    float w1;
    float w2;
    float d0;
    float d1;
    float d2;
    float value;
    float minimum;
    float cutoff;
    double threshold;
    double distance;
    double best_distance;
    int best_index;
    int ncolors;
    int blocks;
    int index;
    int lane;

    ncolors = object->state_float.ncolors;
    q0 = object->state_float.planar32;
    q1 = q0 + ncolors;
    q2 = q1 + ncolors;
    s0 = sample[0];
    s1 = sample[1];
    s2 = sample[2];
    if (!(s0 >= -0x1p40f && s0 <= 0x1p40f && s1 >= -0x1p40f
            && s1 <= 0x1p40f && s2 >= -0x1p40f && s2 <= 0x1p40f)) {
        return sixel_lookup_policy_bit6_float_planar_search(object, sample);
    }
    w0 = object->state_float.weights[0];
    w1 = object->state_float.weights[1];
    w2 = object->state_float.weights[2];
    for (lane = 0; lane < SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES; ++lane) {
        minimums[lane] = FLT_MAX;
    }
    blocks = ncolors - ncolors % SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES;
    for (index = 0; index < blocks;
            index += SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES) {
        for (lane = 0; lane < SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES;
                ++lane) {
            d0 = s0 - q0[index + lane];
            d1 = s1 - q1[index + lane];
            d2 = s2 - q2[index + lane];
            value = d0 * d0 * w0 + d1 * d1 * w1 + d2 * d2 * w2;
            distances[index + lane] = value;
            minimums[lane] = value < minimums[lane] ? value : minimums[lane];
        }
    }
    for (lane = 0; index < ncolors; ++index, ++lane) {
        d0 = s0 - q0[index];
        d1 = s1 - q1[index];
        d2 = s2 - q2[index];
        value = d0 * d0 * w0 + d1 * d1 * w1 + d2 * d2 * w2;
        distances[index] = value;
        minimums[lane] = value < minimums[lane] ? value : minimums[lane];
    }
    minimum = minimums[0];
    for (lane = 1; lane < SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES; ++lane) {
        minimum = minimums[lane] < minimum ? minimums[lane] : minimum;
    }
    if (!(minimum <= FLT_MAX)) {
        return sixel_lookup_policy_bit6_float_planar_search(object, sample);
    }

    /* Rounding the cutoff up only admits extra survivors. */
    threshold = (double)minimum * (1.0 + 0x1p-18) + 0x1p-98;
    cutoff = (float)(threshold * (1.0 + 0x1p-20));
    best_distance = DBL_MAX;
    best_index = -1;
    for (lane = 0; lane < SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES; ++lane) {
        if (minimums[lane] > cutoff) {
            continue;
        }
        for (index = lane; index < ncolors;
                index += SIXEL_LOOKUP_POLICY_BIT6_FILTER_LANES) {
            if (distances[index] > cutoff) {
                continue;
            }
            distance = sixel_lookup_policy_bit6_float_distance(
                object, sample, index);
            if (distance < best_distance
                    || (distance == best_distance && index < best_index)) {
                best_distance = distance;
                best_index = index;
            }
        }
    }
    if (best_index < 0) {
        return sixel_lookup_policy_bit6_float_planar_search(object, sample);
    }

    return best_index;
}

static SIXELSTATUS
sixel_lookup_policy_bit6_prepare_float_palette(
    sixel_lookup_policy_bit6_object_t_float32 *object,
    unsigned char const *palette,
    float const *palette_float,
    int float_depth,
    int pixelformat)
{
    size_t total;
    size_t float_payload;
    int index;
    int component;
    float *cursor;
    float const *float_cursor;
    int expected_float_depth;

    total = 0U;
    float_payload = 0U;
    index = 0;
    component = 0;
    cursor = NULL;
    float_cursor = NULL;
    expected_float_depth = 0;

    if (object == NULL || palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (object->state_float.palette != NULL
            && object->state_float.allocator != NULL) {
        sixel_allocator_free(object->state_float.allocator,
                             object->state_float.palette);
        object->state_float.palette = NULL;
    }

    total = (size_t)object->state_float.ncolors
        * (size_t)object->state_float.depth;
    object->state_float.palette = (float *)sixel_allocator_malloc(
        object->state_float.allocator,
        total * sizeof(float));
    if (object->state_float.palette == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_6bit: float palette allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    cursor = object->state_float.palette;
    float_cursor = palette_float;
    expected_float_depth = object->state_float.depth * (int)sizeof(float);
    if (float_cursor != NULL && float_depth > 0) {
        if (float_depth < expected_float_depth) {
            sixel_helper_set_additional_message(
                "sixel_lookup_policy_6bit: float palette depth mismatch.");
            sixel_allocator_free(object->state_float.allocator,
                                 object->state_float.palette);
            object->state_float.palette = NULL;
            return SIXEL_BAD_ARGUMENT;
        }
        float_payload = (size_t)object->state_float.ncolors
            * (size_t)expected_float_depth;
        if (float_payload > 0U) {
            memcpy(cursor, float_cursor, float_payload);
            return SIXEL_OK;
        }
    }

    for (index = 0; index < object->state_float.ncolors; ++index) {
        for (component = 0; component < object->state_float.depth;
                ++component) {
            *cursor = sixel_pixelformat_byte_to_float(
                pixelformat,
                component,
                palette[index * object->state_float.depth + component]);
            ++cursor;
        }
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_lookup_policy_bit6_configure_float32(
    sixel_lookup_policy_bit6_object_t_float32 *object,
    sixel_lookup_policy_prepare_request_t const *request)
{
    enum { SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS = 3 };
    SIXELSTATUS status;
    float base_weights[SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS];
    float range;
    float scale;
    int component;

    status = SIXEL_FALSE;
    base_weights[0] = 0.0f;
    base_weights[1] = 0.0f;
    base_weights[2] = 0.0f;
    range = 1.0f;
    scale = 1.0f;
    component = 0;

    if (object == NULL || request == NULL || request->palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_lookup_policy_bit6_free_planar(object);
    if (object->state_float.palette != NULL
            && object->state_float.allocator != NULL) {
        sixel_allocator_free(object->state_float.allocator,
                             object->state_float.palette);
    }
    object->state_float.depth = request->depth;
    object->state_float.ncolors = request->reqcolor;
    object->state_float.allocator = request->allocator;
    object->state_float.palette = NULL;

    base_weights[0] = 1.0f;
    base_weights[1] = 1.0f;
    base_weights[2] = 1.0f;
    for (component = 0;
            component < SIXEL_LOOKUP_POLICY_BIT6_FLOAT_COMPONENTS;
            ++component) {
        range = sixel_pixelformat_float_channel_range(request->pixelformat,
                                                      component);
        if (range <= 0.0f) {
            range = 1.0f;
        }
        scale = 1.0f / range;
        object->state_float.weights[component] =
            base_weights[component] * scale * scale;
    }

    status = sixel_lookup_policy_bit6_prepare_float_palette(
        object,
        request->palette,
        request->palette_float,
        request->float_depth,
        request->pixelformat);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    sixel_lookup_policy_bit6_build_planar(object);

    return SIXEL_OK;
}

static int
sixel_lookup_policy_bit6_map_float32(
                                     sixel_lookup_policy_bit6_object_t_float32 const
                                     *object,
                                     unsigned char const *pixel)
{
    float const *sample;

    sample = NULL;
    if (object == NULL || pixel == NULL || object->state_float.palette == NULL
            || object->state_float.ncolors <= 0) {
        return 0;
    }

    sample = (float const *)(void const *)pixel;
    if (object->state_float.planar32 != NULL) {
        return sixel_lookup_policy_bit6_float_filter_search(object, sample);
    }
    if (object->state_float.planar != NULL) {
        return sixel_lookup_policy_bit6_float_planar_search(object, sample);
    }
    return sixel_lookup_policy_bit6_float_linear_search(object, sample);
}

static void
sixel_lookup_policy_bit6_reset_state_float32(
    sixel_lookup_policy_bit6_object_t_float32 *object)
{
    if (object == NULL) {
        return;
    }

    sixel_lookup_policy_bit6_free_planar(object);
    if (object->state_float.palette != NULL
            && object->state_float.allocator != NULL) {
        sixel_allocator_free(object->state_float.allocator,
                             object->state_float.palette);
    }
    object->state_float.depth = 0;
    object->state_float.ncolors = 0;
    object->state_float.weights[0] = 0.0f;
    object->state_float.weights[1] = 0.0f;
    object->state_float.weights[2] = 0.0f;
    object->state_float.palette = NULL;
    object->state_float.allocator = NULL;

    object->prepared = 0;
    object->parallel_dither_active = 0;
    object->shared_instance_enabled = 0;
}

static void
sixel_lookup_policy_bit6_ref_float32(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_bit6_object_t_float32 *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_bit6_from_base_float32(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_lookup_policy_bit6_unref_float32(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_bit6_object_t_float32 *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_bit6_from_base_float32(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1U);
    if (previous == 1U) {
        sixel_lookup_policy_bit6_reset_state_float32(object);
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_lookup_policy_bit6_prepare_float32(
    sixel_lookup_policy_interface_t *policy,
    sixel_lookup_policy_prepare_request_t const *request)
{
    SIXELSTATUS status;
    sixel_lookup_policy_bit6_object_t_float32 *object;
    sixel_lookup_policy_interface_t *reuse_policy;
    sixel_lookup_policy_bit6_object_t_float32 *reuse_object;

    status = SIXEL_FALSE;
    object = NULL;
    reuse_policy = NULL;
    reuse_object = NULL;

    if (policy == NULL || request == NULL || request->palette == NULL
            || request->depth <= 0 || request->reqcolor <= 0
            || request->allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_lookup_policy_bit6_from_base_float32(policy);
    sixel_lookup_policy_bit6_reset_state_float32(object);
    object->parallel_dither_active = (request->parallel_dither_active != 0);
    object->shared_instance_enabled =
        (request->shared_instance_enabled != 0);

    if (request->depth != 3) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_prepare: fast lookup requires RGB pixels.");
        return SIXEL_BAD_ARGUMENT;
    }

    reuse_policy = request->reuse_policy;
    if (request->parallel_dither_active != 0
            /* Reuse slot NULL means ownership migration is unsafe. */
            && request->reuse_policy_slot == NULL) {
        reuse_policy = NULL;
    }

    if (reuse_policy != NULL
            && reuse_policy->vtbl == policy->vtbl) {
        reuse_object = sixel_lookup_policy_bit6_from_base_float32(reuse_policy);
        if (reuse_object->prepared != 0) {
            object->state_float = reuse_object->state_float;
            object->prepared = reuse_object->prepared;
            object->parallel_dither_active =
                (request->parallel_dither_active != 0);
            object->shared_instance_enabled =
                (request->shared_instance_enabled != 0);
            reuse_object->state_float.palette = NULL;
            reuse_object->state_float.planar = NULL;
            reuse_object->state_float.planar32 = NULL;
            reuse_object->state_float.allocator = NULL;
            reuse_object->prepared = 0;
            if (request->reuse_policy_slot != NULL
                    && *request->reuse_policy_slot == NULL) {
                *request->reuse_policy_slot = policy;
                policy->vtbl->ref(policy);
            }
            return SIXEL_OK;
        }
    }

    status = sixel_lookup_policy_bit6_configure_float32(
        object,
        request);
    if (SIXEL_FAILED(status)) {
        sixel_lookup_policy_bit6_reset_state_float32(object);
        return status;
    }
    object->prepared = 1;

    if (request->reuse_policy_slot != NULL
            && *request->reuse_policy_slot == NULL) {
        *request->reuse_policy_slot = policy;
        policy->vtbl->ref(policy);
    }

    return SIXEL_OK;
}

static int
sixel_lookup_policy_bit6_map_pixel_float32(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel)
{
    sixel_lookup_policy_bit6_object_t_float32 const *object;

    object = NULL;
    if (policy == NULL || pixel == NULL) {
        return 0;
    }

    object = sixel_lookup_policy_bit6_from_base_const_float32(policy);
    if (object->prepared == 0) {
        return 0;
    }

    return sixel_lookup_policy_bit6_map_float32(
        object,
        pixel);
}

/* This policy has no use for a scan hint; the result is map_pixel()'s. */
static int
sixel_lookup_policy_bit6_map_pixel_hint_float32(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel,
    int hint)
{
    (void)hint;
    return sixel_lookup_policy_bit6_map_pixel_float32(policy, pixel);
}

static int
sixel_lookup_policy_6bit_get_kind_float32(
    sixel_lookup_policy_interface_t const *policy)
{
    (void)policy;
    return SIXEL_LUT_POLICY_6BIT;
}

static sixel_lookup_policy_vtbl_t
    g_sixel_lookup_policy_6bit_float32_vtbl = {
    sixel_lookup_policy_bit6_ref_float32,
    sixel_lookup_policy_bit6_unref_float32,
    sixel_lookup_policy_bit6_prepare_float32,
    sixel_lookup_policy_bit6_map_pixel_float32,
    sixel_lookup_policy_bit6_map_pixel_hint_float32,
    sixel_lookup_policy_map_pixels_default,
    NULL,
    sixel_lookup_policy_6bit_get_kind_float32,
    NULL,
};

SIXELSTATUS
sixel_lookup_policy_6bit_float32_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_lookup_policy_bit6_object_t_float32 *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_lookup_policy_bit6_object_t_float32 *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_6bit_float32_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    memset(object, 0, sizeof(*object));
    object->base.vtbl = &g_sixel_lookup_policy_6bit_float32_vtbl;
    object->ref = 1U;
    object->allocator = allocator;
    sixel_allocator_ref(allocator);
    *policy = &object->base;
    return SIXEL_OK;
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
