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

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#if HAVE_FLOAT_H
# include <float.h>
#endif

#include "compat_stub.h"
#include "lookup-policy-certlut-cpu-float32.h"
#include "options.h"
#include "pixelformat.h"
#include "sixel_atomic.h"
#include "threading.h"

/*
 * IDL (internal contract)
 *
 * class LookupCertLut : ILookupPolicy {
 *   ref();
 *   unref();
 *   prepare(request{shared_instance_enabled,...});
 *   map_pixel(pixel);
 * }
 */

enum { SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS = 3 };

typedef struct sixel_lookup_policy_certlut_float32_node {
    int index;
    int left;
    int right;
    int axis;
} sixel_lookup_policy_certlut_float32_node_t;

typedef struct sixel_lookup_policy_certlut_float32 {
    int policy;
    int depth;
    int ncolors;
    float weights[SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS];
    float *palette;
    sixel_lookup_policy_certlut_float32_node_t *kdnodes;
    int kdtree_root;
    int kdnodes_count;
    sixel_allocator_t *allocator;
} sixel_lookup_policy_certlut_float32_t;

static void
sixel_lookup_policy_certlut_release_kdtree(
    sixel_lookup_policy_certlut_float32_t *lut);

static void
sixel_lookup_policy_certlut_float32_init(sixel_lookup_policy_certlut_float32_t
    *lut,
                          sixel_allocator_t *allocator)
{
    if (lut == NULL) {
        return;
    }

    memset(lut, 0, sizeof(*lut));
    lut->allocator = allocator;
    lut->kdtree_root = -1;
    lut->weights[0] = 1.0f;
    lut->weights[1] = 1.0f;
    lut->weights[2] = 1.0f;
}

static void
sixel_lookup_policy_certlut_float32_clear(
    sixel_lookup_policy_certlut_float32_t *lut)
{
    if (lut == NULL) {
        return;
    }

    if (lut->palette != NULL) {
        sixel_allocator_free(lut->allocator, lut->palette);
        lut->palette = NULL;
    }
    sixel_lookup_policy_certlut_release_kdtree(lut);
    lut->depth = 0;
    lut->ncolors = 0;
}

static void
sixel_lookup_policy_certlut_float32_finalize(
    sixel_lookup_policy_certlut_float32_t *lut)
{
    if (lut == NULL) {
        return;
    }

    sixel_lookup_policy_certlut_float32_clear(lut);
    lut->allocator = NULL;
}

typedef struct sixel_lookup_policy_certlut_object_float32 {
    sixel_lookup_policy_interface_t base;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    int backend_initialized;
    int prepared;
    sixel_lookup_policy_certlut_float32_t state_float;
    int shared_instance_enabled;
} sixel_lookup_policy_certlut_object_t_float32;

static sixel_lookup_policy_certlut_object_t_float32 *
sixel_lookup_policy_certlut_from_base_float32(sixel_lookup_policy_interface_t
    *policy)
{
    return (sixel_lookup_policy_certlut_object_t_float32 *)(void *)policy;
}

static sixel_lookup_policy_certlut_object_t_float32 const *
sixel_lookup_policy_certlut_from_base_const_float32(
    sixel_lookup_policy_interface_t const *policy)
{
    return (sixel_lookup_policy_certlut_object_t_float32 const *)(void const
        *)policy;
}

static void
sixel_lookup_policy_certlut_release_kdtree(
    sixel_lookup_policy_certlut_float32_t *lut)
{
    free(lut->kdnodes);
    lut->kdnodes = NULL;
    lut->kdnodes_count = 0;
    lut->kdtree_root = -1;
}

static float
sixel_lookup_policy_certlut_float_component(float const *palette,
                                            int depth,
                                            int index,
                                            int axis)
{
    int clamped_axis;

    clamped_axis = axis;
    if (clamped_axis < 0) {
        clamped_axis = 0;
    } else if (clamped_axis >= SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS) {
        clamped_axis = SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS - 1;
    }

    return palette[index * depth + clamped_axis];
}

static double
sixel_lookup_policy_certlut_float_distance(
    sixel_lookup_policy_certlut_float32_t const *lut,
    float const *sample,
    int palette_index)
{
    double diff;
    double distance;
    int component;

    /* Widen before subtraction: finite float coordinates can have squared
     * distances beyond FLT_MAX. Keep palette storage and metric unchanged. */
    diff = 0.0;
    distance = 0.0;
    component = 0;
    for (component =
        0; component < SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS;
            ++component) {
        diff = (double)sample[component]
            - sixel_lookup_policy_certlut_float_component(
                lut->palette,
                lut->depth,
                palette_index,
                component);
        diff *= diff;
        diff *= lut->weights[component];
        distance += diff;
    }

    return distance;
}

static SIXELSTATUS
sixel_lookup_policy_certlut_prepare_float_palette(
    sixel_lookup_policy_certlut_float32_t *lut,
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

    if (lut == NULL || palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (lut->palette != NULL) {
        sixel_allocator_free(lut->allocator, lut->palette);
        lut->palette = NULL;
    }

    total = (size_t)lut->ncolors * (size_t)lut->depth;
    lut->palette = (float *)sixel_allocator_malloc(lut->allocator,
                                                   total * sizeof(float));
    if (lut->palette == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_certlut: "
            "float palette allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    cursor = lut->palette;
    float_cursor = palette_float;
    expected_float_depth = lut->depth * (int)sizeof(float);
    if (float_cursor != NULL && float_depth > 0) {
        if (float_depth < expected_float_depth) {
            sixel_helper_set_additional_message(
                "sixel_lookup_policy_certlut: "
                "float palette depth mismatch.");
            sixel_allocator_free(lut->allocator, lut->palette);
            lut->palette = NULL;
            return SIXEL_BAD_ARGUMENT;
        }
        float_payload = (size_t)lut->ncolors * (size_t)expected_float_depth;
        if (float_payload > 0U) {
            memcpy(cursor, float_cursor, float_payload);
            return SIXEL_OK;
        }
    }

    for (index = 0; index < lut->ncolors; ++index) {
        for (component = 0; component < lut->depth; ++component) {
            *cursor = sixel_pixelformat_byte_to_float(
                pixelformat,
                component,
                palette[index * lut->depth + component]);
            ++cursor;
        }
    }

    return SIXEL_OK;
}

static void
sixel_lookup_policy_certlut_sort_indices(float const *palette,
                                         int depth,
                                         int *indices,
                                         int count,
                                         int axis)
{
    int i;
    int j;
    int key;
    float key_value;
    float current;

    i = 0;
    j = 0;
    key = 0;
    key_value = 0.0f;
    current = 0.0f;
    for (i = 1; i < count; ++i) {
        key = indices[i];
        key_value = sixel_lookup_policy_certlut_float_component(
            palette,
            depth,
            key,
            axis);
        j = i - 1;
        while (j >= 0) {
            current = sixel_lookup_policy_certlut_float_component(
                palette,
                depth,
                indices[j],
                axis);
            if (current <= key_value) {
                break;
            }
            indices[j + 1] = indices[j];
            --j;
        }
        indices[j + 1] = key;
    }
}

static int
sixel_lookup_policy_certlut_build_kdtree(sixel_lookup_policy_certlut_float32_t
    *lut,
                                         int *indices,
                                         int count,
                                         int depth)
{
    int axis;
    int median;
    int node_index;

    axis = 0;
    median = 0;
    node_index = 0;
    if (count <= 0) {
        return -1;
    }

    axis = depth % SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS;
    sixel_lookup_policy_certlut_sort_indices(lut->palette,
                                             lut->depth,
                                             indices,
                                             count,
                                             axis);
    median = count / 2;
    node_index = lut->kdnodes_count;
    if (node_index >= lut->ncolors) {
        return -1;
    }

    lut->kdnodes_count++;
    lut->kdnodes[node_index].index = indices[median];
    lut->kdnodes[node_index].axis = axis;
    lut->kdnodes[node_index].left =
        sixel_lookup_policy_certlut_build_kdtree(lut,
                                                 indices,
                                                 median,
                                                 depth + 1);
    lut->kdnodes[node_index].right =
        sixel_lookup_policy_certlut_build_kdtree(lut,
                                                 indices + median + 1,
                                                 count - median - 1,
                                                 depth + 1);

    return node_index;
}

static SIXELSTATUS
sixel_lookup_policy_certlut_prepare_kdtree(
    sixel_lookup_policy_certlut_float32_t *lut)
{
    sixel_lookup_policy_certlut_float32_node_t *nodes;
    int *indices;
    SIXELSTATUS status;
    int i;

    nodes = NULL;
    indices = NULL;
    status = SIXEL_FALSE;
    i = 0;
    if (lut == NULL || lut->ncolors <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    nodes = (sixel_lookup_policy_certlut_float32_node_t *)calloc(
        (size_t)lut->ncolors,
        sizeof(sixel_lookup_policy_certlut_float32_node_t));
    if (nodes == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    lut->kdnodes = nodes;

    indices = (int *)malloc((size_t)lut->ncolors * sizeof(int));
    if (indices == NULL) {
        sixel_lookup_policy_certlut_release_kdtree(lut);
        return SIXEL_BAD_ALLOCATION;
    }

    for (i = 0; i < lut->ncolors; ++i) {
        indices[i] = i;
    }
    lut->kdnodes_count = 0;
    lut->kdtree_root = sixel_lookup_policy_certlut_build_kdtree(lut,
                                                                indices,
                                                                lut->ncolors,
                                                                0);
    status = SIXEL_OK;
    if (lut->kdtree_root < 0) {
        status = SIXEL_BAD_ALLOCATION;
    }

    free(indices);
    if (SIXEL_FAILED(status)) {
        sixel_lookup_policy_certlut_release_kdtree(lut);
    }

    return status;
}

static void
sixel_lookup_policy_certlut_search_kdtree(
    sixel_lookup_policy_certlut_float32_t const *lut,
    int node_index,
    float const *sample,
    int *best_index,
    double *best_distance)
{
    sixel_lookup_policy_certlut_float32_node_t const *node;
    float pivot;
    double diff;
    double distance;
    double plane_distance;
    int next;
    int other;

    node = NULL;
    pivot = 0.0f;
    diff = 0.0f;
    distance = 0.0f;
    plane_distance = 0.0f;
    next = -1;
    other = -1;
    if (node_index < 0) {
        return;
    }

    node = &lut->kdnodes[node_index];
    pivot = sixel_lookup_policy_certlut_float_component(lut->palette,
                                                        lut->depth,
                                                        node->index,
                                                        node->axis);
    diff = (double)sample[node->axis] - pivot;
    next = node->left;
    other = node->right;
    if (diff > 0.0f) {
        next = node->right;
        other = node->left;
    }

    sixel_lookup_policy_certlut_search_kdtree(lut,
                                              next,
                                              sample,
                                              best_index,
                                              best_distance);

    distance = sixel_lookup_policy_certlut_float_distance(lut,
                                                          sample,
                                                          node->index);
    if (distance < *best_distance) {
        *best_distance = distance;
        *best_index = node->index;
    }

    plane_distance = diff * diff * lut->weights[node->axis];
    if (plane_distance < *best_distance) {
        sixel_lookup_policy_certlut_search_kdtree(lut,
                                                  other,
                                                  sample,
                                                  best_index,
                                                  best_distance);
    }
}

static SIXELSTATUS
sixel_lookup_policy_certlut_configure_float32(
    sixel_lookup_policy_certlut_float32_t *lut,
    sixel_lookup_policy_prepare_request_t const *request)
{
    SIXELSTATUS status;
    float base_weights[SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS];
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

    if (lut == NULL || request == NULL || request->palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_lookup_policy_certlut_float32_clear(lut);
    lut->policy = SIXEL_LUT_POLICY_CERTLUT;
    lut->depth = request->depth;
    lut->ncolors = request->reqcolor;

    base_weights[0] = 1.0f;
    base_weights[1] = 1.0f;
    base_weights[2] = 1.0f;
    for (component =
        0; component < SIXEL_LOOKUP_POLICY_CERTLUT_FLOAT_COMPONENTS;
            ++component) {
        range = sixel_pixelformat_float_channel_range(request->pixelformat,
                                                      component);
        if (range <= 0.0f) {
            range = 1.0f;
        }
        scale = 1.0f / range;
        lut->weights[component] = base_weights[component] * scale * scale;
    }

    status = sixel_lookup_policy_certlut_prepare_float_palette(
        lut,
        request->palette,
        request->palette_float,
        request->float_depth,
        request->pixelformat);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    return sixel_lookup_policy_certlut_prepare_kdtree(lut);
}

static int
sixel_lookup_policy_certlut_map_float32(
    sixel_lookup_policy_certlut_float32_t const *lut,
    unsigned char const *pixel)
{
    float const *sample;
    int best_index;
    double best_distance;

    sample = NULL;
    best_index = 0;
    best_distance = DBL_MAX;
    if (lut == NULL || pixel == NULL || lut->kdnodes == NULL) {
        return 0;
    }

    sample = (float const *)(void const *)pixel;
    sixel_lookup_policy_certlut_search_kdtree(lut,
                                              lut->kdtree_root,
                                              sample,
                                              &best_index,
                                              &best_distance);
    return best_index;
}

static void
sixel_lookup_policy_certlut_reset_state_float32(
    sixel_lookup_policy_certlut_object_t_float32 *object)
{
    if (object == NULL) {
        return;
    }

    if (object->backend_initialized != 0) {
        sixel_lookup_policy_certlut_float32_finalize(&object->state_float);
    }

    memset(&object->state_float, 0, sizeof(object->state_float));
    object->backend_initialized = 0;
    object->prepared = 0;
    object->shared_instance_enabled = 0;
}

static void
sixel_lookup_policy_certlut_detach_state_float32(
    sixel_lookup_policy_certlut_object_t_float32 *object)
{
    if (object == NULL) {
        return;
    }

    memset(&object->state_float, 0, sizeof(object->state_float));
    object->backend_initialized = 0;
    object->prepared = 0;
}

static void
sixel_lookup_policy_certlut_ref_float32(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_certlut_object_t_float32 *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_certlut_from_base_float32(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_lookup_policy_certlut_unref_float32(sixel_lookup_policy_interface_t
    *policy)
{
    sixel_lookup_policy_certlut_object_t_float32 *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_certlut_from_base_float32(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1U);
    if (previous == 1U) {
        sixel_lookup_policy_certlut_reset_state_float32(object);
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_lookup_policy_certlut_prepare_float32(
    sixel_lookup_policy_interface_t *policy,
    sixel_lookup_policy_prepare_request_t const *request)
{
    SIXELSTATUS status;
    sixel_lookup_policy_certlut_object_t_float32 *object;
    sixel_lookup_policy_interface_t *reuse_policy;
    sixel_lookup_policy_certlut_object_t_float32 *reuse_object;

    status = SIXEL_FALSE;
    object = NULL;
    reuse_policy = NULL;
    reuse_object = NULL;

    if (policy == NULL || request == NULL || request->palette == NULL
            || request->depth <= 0 || request->reqcolor <= 0
            || request->allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_lookup_policy_certlut_from_base_float32(policy);
    sixel_lookup_policy_certlut_reset_state_float32(object);
    object->backend_initialized = 1;
    sixel_lookup_policy_certlut_float32_init(&object->state_float,
                                             request->allocator);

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

    object->shared_instance_enabled =
        (request->shared_instance_enabled != 0) ? 1 : 0;

    if (reuse_policy != NULL
            && reuse_policy->vtbl == policy->vtbl) {
        reuse_object =
            sixel_lookup_policy_certlut_from_base_float32(reuse_policy);
        if (reuse_object->prepared != 0
                && reuse_object->shared_instance_enabled
                == object->shared_instance_enabled) {
            sixel_lookup_policy_certlut_reset_state_float32(object);
            object->state_float = reuse_object->state_float;
            object->backend_initialized = reuse_object->backend_initialized;
            object->prepared = reuse_object->prepared;
            object->shared_instance_enabled =
                reuse_object->shared_instance_enabled;
            sixel_lookup_policy_certlut_detach_state_float32(reuse_object);
            if (request->reuse_policy_slot != NULL
                    && *request->reuse_policy_slot == NULL) {
                *request->reuse_policy_slot = policy;
                policy->vtbl->ref(policy);
            }
            return SIXEL_OK;
        }
    }

    status = sixel_lookup_policy_certlut_configure_float32(
        &object->state_float,
        request);
    if (SIXEL_FAILED(status)) {
        sixel_lookup_policy_certlut_reset_state_float32(object);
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
sixel_lookup_policy_certlut_map_pixel_float32(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel)
{
    sixel_lookup_policy_certlut_object_t_float32 const *object;

    object = NULL;
    if (policy == NULL || pixel == NULL) {
        return 0;
    }

    object = sixel_lookup_policy_certlut_from_base_const_float32(policy);
    if (object->prepared == 0) {
        return 0;
    }

    return sixel_lookup_policy_certlut_map_float32(
        &object->state_float,
        pixel);
}

/* This policy has no use for a scan hint; the result is map_pixel()'s. */
static int
sixel_lookup_policy_certlut_map_pixel_hint_float32(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel,
    int hint)
{
    (void)hint;
    return sixel_lookup_policy_certlut_map_pixel_float32(policy, pixel);
}

static int
sixel_lookup_policy_certlut_get_kind_float32(
    sixel_lookup_policy_interface_t const *policy)
{
    (void)policy;
    return SIXEL_LUT_POLICY_CERTLUT;
}

static sixel_lookup_policy_vtbl_t
    g_sixel_lookup_policy_certlut_float32_vtbl = {
    sixel_lookup_policy_certlut_ref_float32,
    sixel_lookup_policy_certlut_unref_float32,
    sixel_lookup_policy_certlut_prepare_float32,
    sixel_lookup_policy_certlut_map_pixel_float32,
    sixel_lookup_policy_certlut_map_pixel_hint_float32,
    sixel_lookup_policy_map_pixels_default,
    NULL,
    sixel_lookup_policy_certlut_get_kind_float32,
    NULL,
};

SIXELSTATUS
sixel_lookup_policy_certlut_float32_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_lookup_policy_certlut_object_t_float32 *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_lookup_policy_certlut_object_t_float32 *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_certlut_float32_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    memset(object, 0, sizeof(*object));
    object->base.vtbl = &g_sixel_lookup_policy_certlut_float32_vtbl;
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
