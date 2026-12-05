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
#include "simd-config.h"
#endif

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "loader-common.h"
#include "lookup-policy-ordered-cpu-8bit.h"
#include "sixel_atomic.h"

#if SIXEL_SIMD_NEON_A64
#include <arm_neon.h>
#endif

/*
 * IDL (internal contract)
 *
 * class LookupOrdered : ILookupPolicy {
 *   ref();
 *   unref();
 *   prepare(request);
 *   map_pixel(pixel);
 *   map_pixels(pixels);
 * }
 *
 * Byte queries start from an 8x8x8 seed grid and scan a palette row
 * sorted by distance from that seed. The triangle inequality excludes
 * colors farther than twice the query-to-seed distance. Both bounds and
 * final squared distances are exact integers; ties keep the first index.
 * Float queries own sorted rows in lookup-policy-ordered-float32.c.
 */

enum {
    SIXEL_LOOKUP_POLICY_ORDERED_COMPONENTS = 3
};

typedef struct sixel_lookup_policy_ordered_object {
    sixel_lookup_policy_interface_t base;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    int prepared;
    int ncolors;
    int trace_lookup;
#if SIXEL_SIMD_NEON_A64
    int neon;
#endif
#if SIXEL_SIMD_NEON_DOTPROD
    int dotprod;
#endif
    unsigned char palette[SIXEL_PALETTE_MAX * 3];
    /* Rows omit their center and repeat the last entry for SIMD tails.
     * Packed keys contain squared distance followed by original index;
     * packed colors contain RGB followed by original index. */
    uint32_t keys[SIXEL_PALETTE_MAX][SIXEL_PALETTE_MAX];
    uint32_t colors[SIXEL_PALETTE_MAX][SIXEL_PALETTE_MAX];
    unsigned char seeds[512];
} sixel_lookup_policy_ordered_object_t;

static sixel_lookup_policy_ordered_object_t *
sixel_lookup_policy_ordered_from_base(
    sixel_lookup_policy_interface_t *policy)
{
    return (sixel_lookup_policy_ordered_object_t *)(void *)policy;
}

static sixel_lookup_policy_ordered_object_t const *
sixel_lookup_policy_ordered_from_base_const(
    sixel_lookup_policy_interface_t const *policy)
{
    return (sixel_lookup_policy_ordered_object_t const *)(void const *)
        policy;
}

static void
sixel_lookup_policy_ordered_reset(
    sixel_lookup_policy_ordered_object_t *object)
{
    object->prepared = 0;
    object->ncolors = 0;
}

static void
sixel_lookup_policy_ordered_ref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_ordered_object_t *object;

    if (policy == NULL) {
        return;
    }
    object = sixel_lookup_policy_ordered_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_lookup_policy_ordered_unref(sixel_lookup_policy_interface_t *policy)
{
    sixel_lookup_policy_ordered_object_t *object;
    sixel_allocator_t *allocator;

    if (policy == NULL) {
        return;
    }
    object = sixel_lookup_policy_ordered_from_base(policy);
    if (sixel_atomic_fetch_sub_u32(&object->ref, 1U) == 1U) {
        sixel_lookup_policy_ordered_reset(object);
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

/* Preparation copies the palette, so reuse hints are not consumed. */
static SIXELSTATUS
sixel_lookup_policy_ordered_check_request(
    sixel_lookup_policy_prepare_request_t const *request)
{
    if (request == NULL || request->palette == NULL
            || request->depth <= 0 || request->reqcolor <= 0
            || request->allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->depth != SIXEL_LOOKUP_POLICY_ORDERED_COMPONENTS) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_prepare: fast lookup requires RGB pixels.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->reqcolor > SIXEL_PALETTE_MAX) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_ordered: palette exceeds 256 colors.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

/* Byte squared distances fit in 18 bits; packed keys fit in 26 bits. */
static uint32_t
sixel_lookup_policy_ordered_distance(
    unsigned char const *a, unsigned char const *b)
{
    int r, g, blue;

    r = (int)a[0] - (int)b[0];
    g = (int)a[1] - (int)b[1];
    blue = (int)a[2] - (int)b[2];
    return (uint32_t)(r * r + g * g + blue * blue);
}

/* Input indexes already ascend. Three stable radix passes on the distance
 * retain that tie order and avoid comparator calls for every palette row. */
static void
sixel_lookup_policy_ordered_sort(uint32_t *keys, int count)
{
    uint32_t scratch[SIXEL_PALETTE_MAX];
    unsigned int offsets[256];
    unsigned int shift, bins, bin, total, next;
    int i;

    for (shift = 8; shift <= 24; shift += 8) {
        bins = shift == 24 ? 4U : 256U;
        memset(offsets, 0, bins * sizeof(offsets[0]));
        for (i = 0; i < count; ++i) {
            ++offsets[(keys[i] >> shift) & 255U];
        }
        total = 0U;
        for (bin = 0; bin < bins; ++bin) {
            next = total + offsets[bin];
            offsets[bin] = total;
            total = next;
        }
        for (i = 0; i < count; ++i) {
            bin = (keys[i] >> shift) & 255U;
            scratch[offsets[bin]++] = keys[i];
        }
        memcpy(keys, scratch, (size_t)count * sizeof(keys[0]));
    }
}

void
sixel_lookup_ordered_pack_palette(unsigned char const *palette, int ncolors,
    uint32_t *packed)
{
    int i;

    for (i = 0; i < ncolors; ++i) {
        packed[i] = (uint32_t)palette[i * 3]
            | ((uint32_t)palette[i * 3 + 1] << 8)
            | ((uint32_t)palette[i * 3 + 2] << 16);
    }
}

#if SIXEL_SIMD_NEON_DOTPROD
/* Accel: LOOKUP-ORDERED neon */
/* Accel: LOOKUP-VPTREE neon */
SIXEL_TARGET_NEON_DOTPROD
static void
sixel_lookup_ordered_distance_dotprod(uint32_t const *packed, int count,
    uint32_t center, uint32_t *keys)
{
    static uint32_t const first[4] = {0, 1, 2, 3};
    uint8x16_t query, colors, delta;
    uint32x4_t indices, distance;
    int i;

    query = vreinterpretq_u8_u32(vdupq_n_u32(center));
    indices = vld1q_u32(first);
    /* Each fourth byte is zero. Store original indexes in ascending order
     * so the stable radix passes retain the lowest-index tie rule. */
    for (i = 0; i < count; i += 4) {
        colors = vreinterpretq_u8_u32(vld1q_u32(packed + i));
        delta = vabdq_u8(query, colors);
        distance = vdotq_u32(vdupq_n_u32(0), delta, delta);
        vst1q_u32(keys + i, vsliq_n_u32(indices, distance, 8));
        indices = vaddq_u32(indices, vdupq_n_u32(4));
    }
}
#endif

static void
sixel_lookup_ordered_fill_keys(unsigned char const *palette, int ncolors,
    int row, uint32_t *keys, uint32_t const *packed)
{
    int i;

    i = 0;
#if SIXEL_SIMD_NEON_DOTPROD
    if (packed != NULL && ncolors >= 4) {
        i = ncolors & ~3;
        sixel_lookup_ordered_distance_dotprod(packed, i, packed[row], keys);
    }
#else
    (void)packed;
#endif
    for (; i < ncolors; ++i) {
        keys[i] = (sixel_lookup_policy_ordered_distance(
            palette + row * 3, palette + i * 3) << 8) | (uint32_t)i;
    }
}

/* Construct a distance-sorted row for the CPU byte lookup. */
void
sixel_lookup_ordered_row(unsigned char const *palette, int ncolors,
    int row, uint32_t *keys, uint32_t const *packed)
{
    sixel_lookup_ordered_fill_keys(palette, ncolors, row, keys, packed);
    sixel_lookup_policy_ordered_sort(keys, ncolors);
    if (row == 0) {
#if SIXEL_SIMD_NEON_DOTPROD
        if (packed != NULL && ncolors >= 4) {
            sixel_trace_topic_message("lookup_prepare",
                "distance-row kernel=dotprod");
            return;
        }
#endif
        sixel_trace_topic_message("lookup_prepare",
            "distance-row kernel=scalar");
    }
}

void
sixel_lookup_ordered_seeds(unsigned char const *palette, int ncolors,
    unsigned char *seeds)
{
    int cell, q[3], index, i, r, g, b, distance, minimum;

    /* Rational cell centers scaled by sixteen avoid seed rounding bias.
     * Seeds are only starting colors; query coordinates remain unchanged. */
    for (cell = 0; cell < 512; ++cell) {
        q[0] = (2 * (cell >> 6) + 1) * 255;
        q[1] = (2 * ((cell >> 3) & 7) + 1) * 255;
        q[2] = (2 * (cell & 7) + 1) * 255;
        minimum = INT_MAX;
        index = 0;
        for (i = 0; i < ncolors; ++i) {
            r = q[0] - (int)palette[i * 3] * 16;
            g = q[1] - (int)palette[i * 3 + 1] * 16;
            b = q[2] - (int)palette[i * 3 + 2] * 16;
            distance = r * r + g * g + b * b;
            if (distance < minimum) {
                minimum = distance;
                index = i;
            }
        }
        seeds[cell] = (unsigned char)index;
    }
}

static SIXELSTATUS
sixel_lookup_policy_ordered_prepare_8bit(
    sixel_lookup_policy_interface_t *policy,
    sixel_lookup_policy_prepare_request_t const *request)
{
    sixel_lookup_policy_ordered_object_t *object;
    SIXELSTATUS status;
    uint32_t keys[SIXEL_PALETTE_MAX];
    uint32_t key, packed;
    uint32_t const *row_palette;
#if SIXEL_SIMD_NEON_DOTPROD
    uint32_t packed_palette[SIXEL_PALETTE_MAX];
#endif
    int row, i, index, count;

    if (policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    object = sixel_lookup_policy_ordered_from_base(policy);
    status = sixel_lookup_policy_ordered_check_request(request);
    if (SIXEL_FAILED(status)) {
        sixel_lookup_policy_ordered_reset(object);
        return status;
    }
    object->trace_lookup = sixel_trace_topic_is_enabled("lookup_cpu");
#if SIXEL_SIMD_NEON_A64
    object->neon = sixel_cpu_simd_level() == SIXEL_SIMD_LEVEL_NEON;
#endif
#if SIXEL_SIMD_NEON_DOTPROD
    object->dotprod = sixel_cpu_neon_dotprod_available();
#endif
    /* Keep an owned, immutable table; hints never substitute for identity. */
    if (object->prepared && object->ncolors == request->reqcolor
            && memcmp(object->palette, request->palette,
                      (size_t)request->reqcolor * 3U) == 0) {
        return SIXEL_OK;
    }
    sixel_lookup_policy_ordered_reset(object);
    memcpy(object->palette, request->palette,
           (size_t)request->reqcolor * 3U);
    object->ncolors = request->reqcolor;
    row_palette = NULL;
#if SIXEL_SIMD_NEON_DOTPROD
    if (object->dotprod && object->ncolors >= 4) {
        sixel_lookup_ordered_pack_palette(object->palette, object->ncolors,
                                          packed_palette);
        row_palette = packed_palette;
    }
#endif
    for (row = 0; row < object->ncolors; ++row) {
        sixel_lookup_ordered_row(object->palette, object->ncolors, row, keys,
                                 row_palette);
        count = 0;
        for (i = 0; i < object->ncolors; ++i) {
            key = keys[i];
            index = (int)(key & 255U);
            if (index == row) {
                continue;
            }
            packed = (uint32_t)object->palette[index * 3]
                | ((uint32_t)object->palette[index * 3 + 1] << 8)
                | ((uint32_t)object->palette[index * 3 + 2] << 16)
                | ((uint32_t)index << 24);
            object->keys[row][count] = key;
            object->colors[row][count++] = packed;
        }
        while ((count & 3) != 0) {
            object->keys[row][count] = object->keys[row][count - 1];
            object->colors[row][count] = object->colors[row][count - 1];
            ++count;
        }
    }
    sixel_lookup_ordered_seeds(object->palette, object->ncolors,
        object->seeds);
    object->prepared = 1;
    return SIXEL_OK;
}

#if SIXEL_SIMD_NEON_DOTPROD
/* Accel: LOOKUP-ORDERED neon */
SIXEL_TARGET_NEON_DOTPROD
static uint32_t
sixel_lookup_policy_ordered_scan_dotprod(
    uint32_t const *keys, uint32_t const *colors, int count,
    unsigned char const *pixel, uint32_t limit, uint32_t best)
{
    uint32_t rgb;
    uint32x4_t packed, distance, scores, minimum;
    uint8x16_t query, delta;
    int at;

    rgb = (uint32_t)pixel[0] | ((uint32_t)pixel[1] << 8)
        | ((uint32_t)pixel[2] << 16);
    query = vreinterpretq_u8_u32(vdupq_n_u32(rgb));
    minimum = vdupq_n_u32(best);
    for (at = 0; at < count; at += 4) {
        if ((keys[at] >> 8) > limit) {
            break;
        }
        packed = vld1q_u32(colors + at);
        /* Absolute RGB differences fit in bytes. Clear the fourth byte
         * before squaring so the palette index contributes only at ties. */
        delta = vabdq_u8(vreinterpretq_u8_u32(packed), query);
        delta = vreinterpretq_u8_u32(vandq_u32(
            vreinterpretq_u32_u8(delta), vdupq_n_u32(0xffffffU)));
        distance = vdotq_u32(vdupq_n_u32(0), delta, delta);
        scores = vorrq_u32(vshlq_n_u32(distance, 8), vshrq_n_u32(packed, 24));
        minimum = vminq_u32(minimum, scores);
    }
    return vminvq_u32(minimum);
}
#endif

/* Accel: LOOKUP-ORDERED neon */
static int
sixel_lookup_policy_ordered_map_pixel_hint_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel, int hint)
{
    sixel_lookup_policy_ordered_object_t const *object;
    uint32_t best, key, limit;
    int cell, center, at;
#if SIXEL_SIMD_NEON_A64
    uint32x4_t packed, scores, mask;
    int32x4_t dr, dg, db, distance;
#endif
    uint32_t color;
    int lane, r, g, b;

    if (policy == NULL || pixel == NULL) {
        return 0;
    }
    object = sixel_lookup_policy_ordered_from_base_const(policy);
    if (object->prepared == 0) {
        return 0;
    }
    cell = ((int)(pixel[0] >> 5) << 6)
        | ((int)(pixel[1] >> 5) << 3) | (pixel[2] >> 5);
    center = object->seeds[cell];
    best = (sixel_lookup_policy_ordered_distance(
        pixel, object->palette + center * 3) << 8) | (uint32_t)center;
    if (hint >= 0 && hint < object->ncolors) {
        key = (sixel_lookup_policy_ordered_distance(
            pixel, object->palette + hint * 3) << 8) | (uint32_t)hint;
        if (key < best) {
            best = key;
            center = hint;
        }
    }
    /* If c is our seed and p can win or tie, |p-c| <= 2|q-c|.
     * Strict exclusion keeps boundary ties; the packed key resolves them
     * by original index even though the row is not in palette order. */
    limit = 4U * (best >> 8);
    /* Skip the scan when pruning excludes the entire row. */
    if (object->ncolors <= 1 || (object->keys[center][0] >> 8) > limit) {
        return (int)(best & 255U);
    }
#if SIXEL_SIMD_NEON_DOTPROD
    if (object->dotprod) {
        if (object->trace_lookup) {
            sixel_trace_topic_message("lookup_cpu",
                "policy=ordered kernel=dotprod");
        }
        best = sixel_lookup_policy_ordered_scan_dotprod(
            object->keys[center], object->colors[center],
            object->ncolors - 1, pixel, limit, best);
        return (int)(best & 255U);
    }
#endif
#if SIXEL_SIMD_NEON_A64
    if (object->neon) {
        if (object->trace_lookup) {
            sixel_trace_topic_message("lookup_cpu",
                "policy=ordered kernel=neon");
        }
        for (at = 0; at < object->ncolors - 1; at += 4) {
            if ((object->keys[center][at] >> 8) > limit) {
                break;
            }
            packed = vld1q_u32(object->colors[center] + at);
            mask = vdupq_n_u32(255U);
            dr = vsubq_s32(vreinterpretq_s32_u32(vandq_u32(packed, mask)),
                          vdupq_n_s32(pixel[0]));
            dg = vsubq_s32(vreinterpretq_s32_u32(
                vandq_u32(vshrq_n_u32(packed, 8), mask)),
                vdupq_n_s32(pixel[1]));
            db = vsubq_s32(vreinterpretq_s32_u32(
                vandq_u32(vshrq_n_u32(packed, 16), mask)),
                vdupq_n_s32(pixel[2]));
            distance = vmlaq_s32(vmulq_s32(dr, dr), dg, dg);
            distance = vmlaq_s32(distance, db, db);
            scores = vorrq_u32(vshlq_n_u32(
                vreinterpretq_u32_s32(distance), 8),
                vshrq_n_u32(packed, 24));
            key = vminvq_u32(scores);
            if (key < best) {
                best = key;
            }
        }
        return (int)(best & 255U);
    }
#endif
    if (object->trace_lookup) {
        sixel_trace_topic_message("lookup_cpu",
            "policy=ordered kernel=scalar");
    }
    for (at = 0; at < object->ncolors - 1; at += 4) {
        if ((object->keys[center][at] >> 8) > limit) {
            break;
        }
        for (lane = 0; lane < 4; ++lane) {
            color = object->colors[center][at + lane];
            r = (int)(color & 255U) - (int)pixel[0];
            g = (int)((color >> 8) & 255U) - (int)pixel[1];
            b = (int)((color >> 16) & 255U) - (int)pixel[2];
            key = ((uint32_t)(r * r + g * g + b * b) << 8)
                | (color >> 24);
            if (key < best) {
                best = key;
            }
        }
    }
    return (int)(best & 255U);
}

static int
sixel_lookup_policy_ordered_map_pixel_8bit(
    sixel_lookup_policy_interface_t const *policy,
    unsigned char const *pixel)
{
    return sixel_lookup_policy_ordered_map_pixel_hint_8bit(policy, pixel, -1);
}

static int
sixel_lookup_policy_ordered_get_kind(
    sixel_lookup_policy_interface_t const *policy)
{
    (void)policy;
    return SIXEL_LUT_POLICY_ORDERED;
}

static sixel_lookup_policy_vtbl_t
    g_sixel_lookup_policy_ordered_8bit_vtbl = {
    sixel_lookup_policy_ordered_ref,
    sixel_lookup_policy_ordered_unref,
    sixel_lookup_policy_ordered_prepare_8bit,
    sixel_lookup_policy_ordered_map_pixel_8bit,
    sixel_lookup_policy_ordered_map_pixel_hint_8bit,
    sixel_lookup_policy_map_pixels_default,
    NULL,
    sixel_lookup_policy_ordered_get_kind,
    NULL,
};

static SIXELSTATUS
sixel_lookup_policy_ordered_new(
    sixel_allocator_t *allocator,
    sixel_lookup_policy_vtbl_t *vtbl,
    void **policy)
{
    sixel_lookup_policy_ordered_object_t *object;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;
    object = (sixel_lookup_policy_ordered_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        sixel_helper_set_additional_message(
            "sixel_lookup_policy_ordered_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    memset(object, 0, sizeof(*object));
    object->base.vtbl = vtbl;
    object->ref = 1U;
    object->allocator = allocator;
    sixel_allocator_ref(allocator);
    *policy = &object->base;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_lookup_policy_ordered_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    return sixel_lookup_policy_ordered_new(
        allocator, &g_sixel_lookup_policy_ordered_8bit_vtbl, policy);
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
