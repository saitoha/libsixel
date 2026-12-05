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
#include <limits.h>
#if HAVE_MATH_H
# include <math.h>
#endif  /* HAVE_MATH_H */

#include "compat_stub.h"
#include "dither-policy-fs-cpu-8bit.h"
#include "dither.h"
#include "dither-policy-private.h"
#include "dither-carry.h"
#include "dither-common-pipeline.h"
#include "pixelformat.h"
#include "palette.h"
#include "sixel_atomic.h"

/*
 * lowbias32 by Chris Wellons (hash-prospector, public domain).
 * Low bias on sequential integer inputs avoids coordinate-aligned patterns.
 */
static uint32_t
sixel_dither_perturb_mix32(uint32_t v)
{
    v ^= v >> 16;
    v = (uint32_t)((uint64_t)v * 0x7feb352du);
    v ^= v >> 15;
    v = (uint32_t)((uint64_t)v * 0x846ca68bu);
    v ^= v >> 16;
    return v;
}

uint32_t
sixel_dither_perturb_hash(int x, int absolute_y, uint32_t seed, int pair)
{
    uint32_t h;

    h = sixel_dither_perturb_mix32((uint32_t)((uint64_t)(uint32_t)x +
        (uint64_t)seed * 0x9e3779b9u));
    h = sixel_dither_perturb_mix32((uint32_t)((uint64_t)h +
        (uint32_t)absolute_y));
    h = sixel_dither_perturb_mix32((uint32_t)((uint64_t)h +
        (uint64_t)((uint32_t)pair + 1U) * 0x9e3779b9u));
    return h;
}

void
sixel_dither_perturb_init(sixel_dither_perturb_t *context,
                          float amount, int seed)
{
    context->enabled = amount > 0.0f;
    context->seed = (uint32_t)seed;
    context->float_amp[0] = amount * 5.0f;
    context->float_amp[1] = amount;
    /* Round positive amplitudes once, then truncate signed deltas toward 0. */
    context->amp[0] = (int)(amount * 1280.0f + 0.5f);
    context->amp[1] = (int)(amount * 256.0f + 0.5f);
}

void
sixel_dither_perturb_weights(sixel_dither_perturb_t const *context,
                             int x, int absolute_y, int num[4])
{
    int pair;
    int u16;
    int delta;
    uint32_t h;

    num[0] = 7 << 8;
    num[1] = 3 << 8;
    num[2] = 5 << 8;
    num[3] = 1 << 8;
    for (pair = 0; pair < 2; ++pair) {
        h = sixel_dither_perturb_hash(x, absolute_y, context->seed, pair);
        u16 = (int)(h >> 16) - 32768;
        delta = (int)(((int64_t)u16 * context->amp[pair]) / 32768);
        num[pair] += delta;
        num[pair + 2] -= delta;
    }
}

/*
 * IDL (internal contract)
 *
 * class DitherPolicy : IDitherPolicy {
 *   ref();
 *   unref();
 *   prepare(request);
 *   apply(request);
 *   supports_parallel_bands();
 * }
 */

typedef sixel_dither_policy_object_t sixel_dither_policy_fs_object_t;

static sixel_dither_policy_fs_object_t *
sixel_dither_policy_fs_from_base(sixel_dither_policy_interface_t *policy)
{
    return (sixel_dither_policy_fs_object_t *)(void *)policy;
}

static sixel_dither_policy_fs_object_t const *
sixel_dither_policy_fs_from_base_const(
    sixel_dither_policy_interface_t const *policy)
{
    return (sixel_dither_policy_fs_object_t const *)(void const *)policy;
}

static void
sixel_dither_policy_fs_ref(sixel_dither_policy_interface_t *policy)
{
    sixel_dither_policy_fs_object_t *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_dither_policy_fs_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_dither_policy_fs_unref(sixel_dither_policy_interface_t *policy)
{
    sixel_dither_policy_fs_object_t *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_dither_policy_fs_from_base(policy);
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
sixel_dither_policy_fs_prepare(
    sixel_dither_policy_interface_t *policy,
    sixel_dither_policy_prepare_request_t const *request)
{
    sixel_dither_policy_fs_object_t *object;

    object = NULL;
    if (policy == NULL || request == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_dither_policy_fs_from_base(policy);
    object->method_for_scan = request->method_for_scan;
    object->pixelformat = request->pixelformat;
    object->options = request->options;
    object->options.method_for_diffuse = SIXEL_DIFFUSE_FS;
    object->prepared = 1;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_dither_policy_fs_make_effective_request(
    sixel_dither_policy_interface_t const *policy,
    sixel_dither_policy_apply_request_t const *request,
    sixel_dither_policy_effective_t *effective)
{
    sixel_dither_policy_fs_object_t const *object;

    object = NULL;
    if (policy == NULL || request == NULL || effective == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_dither_policy_fs_from_base_const(policy);
    return sixel_dither_policy_bind(object, request, effective);
}

static SIXELSTATUS
sixel_dither_policy_fs_apply_8bit(
    sixel_dither_policy_interface_t *policy,
    sixel_dither_policy_apply_request_t const *request)
{
    SIXELSTATUS status;
    sixel_dither_policy_effective_t effective;

    status = SIXEL_FALSE;
    memset(&effective, 0, sizeof(effective));

    status = sixel_dither_policy_fs_make_effective_request(policy,
                                                             request,
                                                             &effective);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    return sixel_dither_carry_apply(&effective,
                                    SIXEL_DIFFUSE_FS);
}

static sixel_dither_policy_supports_parallel_result_t
sixel_dither_policy_fs_supports_parallel_bands(
    sixel_dither_policy_interface_t const *policy)
{
    (void)policy;
    return 1;
}

static sixel_dither_policy_vtbl_t const
    g_sixel_dither_policy_fs_8bit_vtbl = {
    sixel_dither_policy_fs_ref,
    sixel_dither_policy_fs_unref,
    sixel_dither_policy_fs_prepare,
    sixel_dither_policy_get_configuration,
    sixel_dither_policy_fs_apply_8bit,
    sixel_dither_policy_fs_supports_parallel_bands
};

#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_dither_policy_fs_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_dither_policy_fs_object_t *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_dither_policy_fs_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }

    object->base.vtbl = &g_sixel_dither_policy_fs_8bit_vtbl;
    object->ref = 1U;
    object->allocator = allocator;
    object->prepared = 0;
    sixel_allocator_ref(allocator);
    object->method_for_scan = SIXEL_SCAN_AUTO;
    object->pixelformat = SIXEL_PIXELFORMAT_RGB888;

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
