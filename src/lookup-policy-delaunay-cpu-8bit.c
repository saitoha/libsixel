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

#include "lookup-policy-delaunay-cpu-8bit.h"
#include "lookup-delaunay-8bit.h"
#include "lookup-delaunay-float32.h"
#include "pixelformat.h"
#include "sixel_atomic.h"

/*
 * IDL (internal contract)
 *
 * class LookupDelaunay : ILookupPolicy {
 *   ref();
 *   unref();
 *   prepare(request);
 *   map_pixel(pixel);
 * }
 */

enum { SIXEL_LOOKUP_POLICY_DELAUNAY_FLOAT_COMPONENTS = 3 };

typedef struct sixel_lookup_policy_delaunay_8bit {
    int policy;
    int depth;
    int ncolors;
    unsigned char const *palette;
    sixel_allocator_t *allocator;
    sixel_lookup_delaunay_8bit_t *graph;
    int graph_ready;
} sixel_lookup_policy_delaunay_8bit_t;

static void
sixel_lookup_policy_delaunay_8bit_init(sixel_lookup_policy_delaunay_8bit_t *lut,
                       sixel_allocator_t *allocator)
{
    if (lut == NULL) {
        return;
    }

    memset(lut, 0, sizeof(*lut));
    lut->allocator = allocator;
}

static void
sixel_lookup_policy_delaunay_8bit_clear(
    sixel_lookup_policy_delaunay_8bit_t *lut)
{
    if (lut == NULL) {
        return;
    }

    if (lut->graph != NULL) {
        sixel_lookup_delaunay_8bit_unref(lut->graph);
        lut->graph = NULL;
    }
    lut->graph_ready = 0;
    lut->palette = NULL;
    lut->depth = 0;
    lut->ncolors = 0;
}

static void
sixel_lookup_policy_delaunay_8bit_finalize(
    sixel_lookup_policy_delaunay_8bit_t *lut)
{
    if (lut == NULL) {
        return;
    }

    sixel_lookup_policy_delaunay_8bit_clear(lut);
    lut->allocator = NULL;
}

typedef struct sixel_lookup_policy_delaunay_object {
    sixel_lookup_policy_interface_t base;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    int backend_initialized;
    int prepared;
    sixel_lookup_policy_delaunay_8bit_t state_8bit;
} sixel_lookup_policy_delaunay_object_t;

static sixel_lookup_policy_delaunay_object_t *
sixel_lookup_policy_delaunay_from_base(sixel_lookup_policy_interface_t *policy)
{
    return (sixel_lookup_policy_delaunay_object_t *)(void *)policy;
}

static sixel_lookup_policy_delaunay_object_t const *
sixel_lookup_policy_delaunay_from_base_const(
    sixel_lookup_policy_interface_t const *policy)
{
    return (sixel_lookup_policy_delaunay_object_t const *)(void const *)policy;
}

static SIXELSTATUS
sixel_lookup_policy_delaunay_configure_8bit(
    sixel_lookup_policy_delaunay_8bit_t *lut,
    sixel_lookup_policy_prepare_request_t const *request)
{
    SIXELSTATUS status;

    status = SIXEL_FALSE;
    if (lut == NULL || request == NULL || request->palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_lookup_policy_delaunay_8bit_clear(lut);
    lut->policy = SIXEL_LUT_POLICY_DELAUNAY;
    lut->depth = request->depth;
    lut->ncolors = request->reqcolor;
    lut->palette = request->palette;

    if (lut->graph == NULL) {
        status = sixel_lookup_delaunay_8bit_create(lut->allocator, &lut->graph);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_lookup_policy_delaunay: Delaunay graph allocation "
            "failed.");
            return status;
        }
    }

    status = sixel_lookup_delaunay_8bit_configure(lut->graph,
                                                request->palette,
                                                request->reqcolor,
                                                request->depth);
    if (SIXEL_FAILED(status)) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_delaunay: Delaunay graph configure failed.");
        return status;
    }

    lut->graph_ready = 1;
    return SIXEL_OK;
}

static int
sixel_lookup_policy_delaunay_map_8bit(
    sixel_lookup_policy_delaunay_8bit_t const *lut,
                                    unsigned char const *pixel,
                                    int hint)
{
    if (lut == NULL || pixel == NULL || lut->graph_ready == 0
            || lut->graph == NULL) {
        return 0;
    }

    return sixel_lookup_delaunay_8bit_map(lut->graph, pixel, hint);
}

static void
sixel_lookup_policy_delaunay_reset_state(
    sixel_lookup_policy_delaunay_object_t *object)
{
    if (object == NULL) {
        return;
    }

    if (object->backend_initialized != 0) {
        sixel_lookup_policy_delaunay_8bit_finalize(&object->state_8bit);
    }

    memset(&object->state_8bit, 0, sizeof(object->state_8bit));
    object->backend_initialized = 0;
    object->prepared = 0;
}

static void
sixel_lookup_policy_delaunay_detach_state(
    sixel_lookup_policy_delaunay_object_t *object)
{
    if (object == NULL) {
        return;
    }

    memset(&object->state_8bit, 0, sizeof(object->state_8bit));
    object->backend_initialized = 0;
    object->prepared = 0;
}

static void
sixel_lookup_policy_delaunay_ref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_delaunay_object_t *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_delaunay_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_lookup_policy_delaunay_unref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_delaunay_object_t *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_delaunay_from_base(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1U);
    if (previous == 1U) {
        sixel_lookup_policy_delaunay_reset_state(object);
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_lookup_policy_delaunay_prepare_8bit(
    sixel_lookup_policy_interface_t *policy,
    sixel_lookup_policy_prepare_request_t const *request)
{
    SIXELSTATUS status;
    sixel_lookup_policy_delaunay_object_t *object;
    sixel_lookup_policy_interface_t *reuse_policy;
    sixel_lookup_policy_delaunay_object_t *reuse_object;

    status = SIXEL_FALSE;
    object = NULL;
    reuse_policy = NULL;
    reuse_object = NULL;

    if (policy == NULL || request == NULL || request->palette == NULL
            || request->depth <= 0 || request->reqcolor <= 0
            || request->allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_lookup_policy_delaunay_from_base(policy);
    sixel_lookup_policy_delaunay_reset_state(object);
    object->backend_initialized = 1;
    sixel_lookup_policy_delaunay_8bit_init(
    &object->state_8bit, request->allocator);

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
        reuse_object = sixel_lookup_policy_delaunay_from_base(reuse_policy);
        if (reuse_object->prepared != 0) {
            sixel_lookup_policy_delaunay_reset_state(object);
            object->state_8bit = reuse_object->state_8bit;
            object->backend_initialized = reuse_object->backend_initialized;
            object->prepared = reuse_object->prepared;
            sixel_lookup_policy_delaunay_detach_state(reuse_object);
            if (request->reuse_policy_slot != NULL
                    && *request->reuse_policy_slot == NULL) {
                *request->reuse_policy_slot = policy;
                policy->vtbl->ref(policy);
            }
            return SIXEL_OK;
        }
    }

    status = sixel_lookup_policy_delaunay_configure_8bit(
        &object->state_8bit,
        request);
    if (SIXEL_FAILED(status)) {
        sixel_lookup_policy_delaunay_reset_state(object);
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
sixel_lookup_policy_delaunay_map_pixel_hint_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel,
    int hint)
{
    sixel_lookup_policy_delaunay_object_t const *object;

    object = NULL;
    if (policy == NULL || pixel == NULL) {
        return 0;
    }

    object = sixel_lookup_policy_delaunay_from_base_const(policy);
    if (object->prepared == 0) {
        return 0;
    }

    return sixel_lookup_policy_delaunay_map_8bit(
        &object->state_8bit,
        pixel,
        hint);
}

static int
sixel_lookup_policy_delaunay_map_pixel_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel)
{
    return sixel_lookup_policy_delaunay_map_pixel_hint_8bit(policy, pixel, -1);
}

static void
sixel_lookup_policy_delaunay_map_pixels_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixels, size_t count, int pixel_stride,
    sixel_index_t *result, int result_stride, void *workspace)
{
    sixel_lookup_policy_delaunay_object_t const *object;

    object = sixel_lookup_policy_delaunay_from_base_const(policy);
    if (!object->prepared || (pixel_stride != 3 && pixel_stride != -3)) {
        sixel_lookup_policy_map_pixels_default(policy, pixels, count,
            pixel_stride, result, result_stride, workspace);
        return;
    }
    sixel_lookup_delaunay_8bit_map_pixels(object->state_8bit.graph,
        pixels, count, pixel_stride, result, result_stride);
}

static int
sixel_lookup_policy_delaunay_get_kind(
    sixel_lookup_policy_interface_t const *policy)
{
    (void)policy;
    return SIXEL_LUT_POLICY_DELAUNAY;
}

static sixel_lookup_policy_vtbl_t
    g_sixel_lookup_policy_delaunay_8bit_vtbl = {
    sixel_lookup_policy_delaunay_ref,
    sixel_lookup_policy_delaunay_unref,
    sixel_lookup_policy_delaunay_prepare_8bit,
    sixel_lookup_policy_delaunay_map_pixel_8bit,
    sixel_lookup_policy_delaunay_map_pixel_hint_8bit,
    sixel_lookup_policy_delaunay_map_pixels_8bit,
    NULL,
    sixel_lookup_policy_delaunay_get_kind,
    NULL,
};

SIXELSTATUS
sixel_lookup_policy_delaunay_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_lookup_policy_delaunay_object_t *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_lookup_policy_delaunay_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_delaunay_8bit_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    memset(object, 0, sizeof(*object));
    object->base.vtbl = &g_sixel_lookup_policy_delaunay_8bit_vtbl;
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
