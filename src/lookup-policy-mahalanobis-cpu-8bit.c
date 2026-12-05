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
#include <stdlib.h>
#include <string.h>
#if HAVE_FLOAT_H
# include <float.h>
#endif

#include "lookup-policy-mahalanobis-cpu-8bit.h"
#include "pixelformat.h"
#include "sixel_atomic.h"

/*
 * IDL (internal contract)
 *
 * class LookupMahalanobis : ILookupPolicy {
 *   ref();
 *   unref();
 *   prepare(request);
 *   map_pixel(pixel);
 * }
 */

enum { SIXEL_LOOKUP_POLICY_MAHALANOBIS_FLOAT_COMPONENTS = 3 };

typedef struct sixel_lookup_policy_mahalanobis_8bit {
    int policy;
    int depth;
    int ncolors;
    unsigned char const *palette;
    sixel_allocator_t *allocator;
} sixel_lookup_policy_mahalanobis_8bit_t;

typedef struct sixel_lookup_policy_mahalanobis_float32 {
    int policy;
    int depth;
    int ncolors;
    double weights[SIXEL_LOOKUP_POLICY_MAHALANOBIS_FLOAT_COMPONENTS];
    double *palette;
    sixel_allocator_t *allocator;
    struct {
        int pivot_count;
        int *pivots;
        int *member_offset;
        int *member_index;
        int ready;
    } rbc;
} sixel_lookup_policy_mahalanobis_float32_t;

static void
sixel_lookup_policy_mahalanobis_8bit_init(
    sixel_lookup_policy_mahalanobis_8bit_t *lut,
                       sixel_allocator_t *allocator)
{
    if (lut == NULL) {
        return;
    }

    memset(lut, 0, sizeof(*lut));
    lut->allocator = allocator;
}

static void
sixel_lookup_policy_mahalanobis_8bit_clear(
    sixel_lookup_policy_mahalanobis_8bit_t *lut)
{
    if (lut == NULL) {
        return;
    }

    lut->palette = NULL;
    lut->depth = 0;
    lut->ncolors = 0;
}

static void
sixel_lookup_policy_mahalanobis_8bit_finalize(
    sixel_lookup_policy_mahalanobis_8bit_t *lut)
{
    if (lut == NULL) {
        return;
    }

    sixel_lookup_policy_mahalanobis_8bit_clear(lut);
    lut->allocator = NULL;
}

typedef struct sixel_lookup_policy_mahalanobis_object {
    sixel_lookup_policy_interface_t base;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    int backend_initialized;
    int prepared;
    sixel_lookup_policy_mahalanobis_8bit_t state_8bit;
} sixel_lookup_policy_mahalanobis_object_t;

static sixel_lookup_policy_mahalanobis_object_t *
sixel_lookup_policy_mahalanobis_from_base(
    sixel_lookup_policy_interface_t *policy)
{
    return (sixel_lookup_policy_mahalanobis_object_t *)(void *)policy;
}

static sixel_lookup_policy_mahalanobis_object_t const *
sixel_lookup_policy_mahalanobis_from_base_const(
    sixel_lookup_policy_interface_t const *policy)
{
    return (sixel_lookup_policy_mahalanobis_object_t const *)(void const *)
        policy;
}

static SIXELSTATUS
sixel_lookup_policy_mahalanobis_configure_8bit(
    sixel_lookup_policy_mahalanobis_8bit_t *lut,
    sixel_lookup_policy_prepare_request_t const *request)
{
    if (lut == NULL || request == NULL || request->palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_lookup_policy_mahalanobis_8bit_clear(lut);
    lut->policy = SIXEL_LUT_POLICY_MAHALANOBIS;
    lut->depth = request->depth;
    lut->ncolors = request->reqcolor;
    lut->palette = request->palette;

    return SIXEL_OK;
}

static int
sixel_lookup_policy_mahalanobis_map_8bit(
    sixel_lookup_policy_mahalanobis_8bit_t const *lut,
                                         unsigned char const *pixel)
{
    int result;
    int diff;
    int i;
    int distant;
    int pixel0;
    int pixel1;
    int pixel2;
    int delta;
    unsigned char const *entry;
    unsigned char const *end;

    result = 0;
    diff = INT_MAX;
    i = 0;
    distant = 0;
    pixel0 = 0;
    pixel1 = 0;
    pixel2 = 0;
    delta = 0;
    entry = NULL;
    end = NULL;
    if (lut == NULL || pixel == NULL || lut->palette == NULL
            || lut->ncolors <= 0 || lut->depth <= 0) {
        return 0;
    }

    entry = lut->palette;
    end = lut->palette + (size_t)lut->ncolors * (size_t)lut->depth;
    pixel0 = (int)pixel[0];
    pixel1 = (int)pixel[1];
    pixel2 = (int)pixel[2];
    for (i = 0; entry < end; ++i, entry += lut->depth) {
        delta = pixel0 - (int)entry[0];
        distant = delta * delta;
        delta = pixel1 - (int)entry[1];
        distant += delta * delta;
        delta = pixel2 - (int)entry[2];
        distant += delta * delta;
        if (distant < diff) {
            diff = distant;
            result = i;
        }
    }

    return result;
}

static void
sixel_lookup_policy_mahalanobis_reset_state(
    sixel_lookup_policy_mahalanobis_object_t *object)
{
    if (object == NULL) {
        return;
    }

    if (object->backend_initialized != 0) {
        sixel_lookup_policy_mahalanobis_8bit_finalize(&object->state_8bit);
    }

    memset(&object->state_8bit, 0, sizeof(object->state_8bit));
    object->backend_initialized = 0;
    object->prepared = 0;
}

static void
sixel_lookup_policy_mahalanobis_detach_state(
    sixel_lookup_policy_mahalanobis_object_t *object)
{
    if (object == NULL) {
        return;
    }

    memset(&object->state_8bit, 0, sizeof(object->state_8bit));
    object->backend_initialized = 0;
    object->prepared = 0;
}

static void
sixel_lookup_policy_mahalanobis_ref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_mahalanobis_object_t *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_mahalanobis_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_lookup_policy_mahalanobis_unref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_mahalanobis_object_t *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_lookup_policy_mahalanobis_from_base(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1U);
    if (previous == 1U) {
        sixel_lookup_policy_mahalanobis_reset_state(object);
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_lookup_policy_mahalanobis_prepare_8bit(
    sixel_lookup_policy_interface_t *policy,
    sixel_lookup_policy_prepare_request_t const *request)
{
    SIXELSTATUS status;
    sixel_lookup_policy_mahalanobis_object_t *object;
    sixel_lookup_policy_interface_t *reuse_policy;
    sixel_lookup_policy_mahalanobis_object_t *reuse_object;

    status = SIXEL_FALSE;
    object = NULL;
    reuse_policy = NULL;
    reuse_object = NULL;

    if (policy == NULL || request == NULL || request->palette == NULL
            || request->depth <= 0 || request->reqcolor <= 0
            || request->allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_lookup_policy_mahalanobis_from_base(policy);
    sixel_lookup_policy_mahalanobis_reset_state(object);
    object->backend_initialized = 1;
    sixel_lookup_policy_mahalanobis_8bit_init(&object->state_8bit,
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

    if (reuse_policy != NULL
            && reuse_policy->vtbl == policy->vtbl) {
        reuse_object = sixel_lookup_policy_mahalanobis_from_base(reuse_policy);
        if (reuse_object->prepared != 0) {
            sixel_lookup_policy_mahalanobis_reset_state(object);
            object->state_8bit = reuse_object->state_8bit;
            object->backend_initialized =
                reuse_object->backend_initialized;
            object->prepared = reuse_object->prepared;
            sixel_lookup_policy_mahalanobis_detach_state(reuse_object);
            if (request->reuse_policy_slot != NULL
                    && *request->reuse_policy_slot == NULL) {
                *request->reuse_policy_slot = policy;
                policy->vtbl->ref(policy);
            }
            return SIXEL_OK;
        }
    }

    status = sixel_lookup_policy_mahalanobis_configure_8bit(
        &object->state_8bit,
        request);
    if (SIXEL_FAILED(status)) {
        sixel_lookup_policy_mahalanobis_reset_state(object);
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
sixel_lookup_policy_mahalanobis_map_pixel_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel)
{
    sixel_lookup_policy_mahalanobis_object_t const *object;

    object = NULL;
    if (policy == NULL || pixel == NULL) {
        return 0;
    }

    object = sixel_lookup_policy_mahalanobis_from_base_const(policy);
    if (object->prepared == 0) {
        return 0;
    }

    return sixel_lookup_policy_mahalanobis_map_8bit(
        &object->state_8bit,
        pixel);
}

/* This policy has no use for a scan hint; the result is map_pixel()'s. */
static int
sixel_lookup_policy_mahalanobis_map_pixel_hint_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel,
    int hint)
{
    (void)hint;
    return sixel_lookup_policy_mahalanobis_map_pixel_8bit(policy, pixel);
}

static int
sixel_lookup_policy_mahalanobis_get_kind(
    sixel_lookup_policy_interface_t const *policy)
{
    (void)policy;
    return SIXEL_LUT_POLICY_MAHALANOBIS;
}

static sixel_lookup_policy_vtbl_t
    g_sixel_lookup_policy_mahalanobis_8bit_vtbl = {
    sixel_lookup_policy_mahalanobis_ref,
    sixel_lookup_policy_mahalanobis_unref,
    sixel_lookup_policy_mahalanobis_prepare_8bit,
    sixel_lookup_policy_mahalanobis_map_pixel_8bit,
    sixel_lookup_policy_mahalanobis_map_pixel_hint_8bit,
    sixel_lookup_policy_map_pixels_default,
    NULL,
    sixel_lookup_policy_mahalanobis_get_kind,
    NULL,
};

SIXELSTATUS
sixel_lookup_policy_mahalanobis_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_lookup_policy_mahalanobis_object_t *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_lookup_policy_mahalanobis_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_mahalanobis_8bit_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    memset(object, 0, sizeof(*object));
    object->base.vtbl = &g_sixel_lookup_policy_mahalanobis_8bit_vtbl;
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
