/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat_stub.h"
#include "filter-binning-heckbert-cpu-float32.h"
#include "pixelformat.h"
#include "status.h"

typedef struct sixel_heckbert_float32_bin {
    float rgb[3];
    unsigned int weight;
} sixel_heckbert_float32_bin_t;

static int
sixel_heckbert_float32_compare(float const *a, float const *b)
{
    unsigned int channel;

    for (channel = 0U; channel < 3U; ++channel) {
        if (a[channel] < b[channel]) {
            return -1;
        }
        if (a[channel] > b[channel]) {
            return 1;
        }
    }
    return 0;
}

static int
sixel_heckbert_float32_compare_bins(void const *left, void const *right)
{
    sixel_heckbert_float32_bin_t const *a;
    sixel_heckbert_float32_bin_t const *b;

    a = left;
    b = right;
    return sixel_heckbert_float32_compare(a->rgb, b->rgb);
}

/* Compact repeated triples before sorting. Stop when distinct colors exceed
 * one quarter of the input or the scratch limit. The fixed probe limit also
 * lets the reference sort handle inputs whose keys cluster in the table.
 * The bitwise keys require the range and precision of IEEE binary32. */
static sixel_heckbert_float32_bin_t *
sixel_heckbert_float32_hash(float const *pixels, unsigned int count,
    unsigned int *unique, sixel_allocator_t *allocator)
{
#if FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128
    sixel_heckbert_float32_bin_t *bins;
    unsigned int *slots;
    float one;
    uint32_t keys[3];
    uint32_t hash;
    unsigned int capacity;
    unsigned int limit;
    unsigned int index;
    unsigned int slot;
    unsigned int position;
    unsigned int distinct;
    unsigned int probes;

    if (count < 1024U || sizeof(float) != sizeof(uint32_t)) {
        return NULL;
    }
    one = 1.0f;
    memcpy(keys, &one, sizeof(*keys));
    if (keys[0] != UINT32_C(0x3f800000)) {
        return NULL;
    }

    limit = count / 4U;
    if (limit > 32768U) {
        limit = 32768U;
    }
    for (capacity = 1U; capacity < 2U * limit; capacity *= 2U) {
        /* Keep the slot array at most half full. */
    }
    bins = sixel_allocator_malloc(allocator, limit * sizeof(*bins));
    if (bins == NULL) {
        return NULL;
    }
    slots = sixel_allocator_calloc(allocator, capacity, sizeof(*slots));
    if (slots == NULL) {
        sixel_allocator_free(allocator, bins);
        return NULL;
    }

    distinct = 0U;
    for (index = 0U; index < count; ++index) {
        memcpy(keys, pixels + index * 3U, sizeof(keys));
        /* Preserve the sort's nonfinite rejection and its choice of
         * representative for equal triples containing signed zeros. */
        if ((keys[0] & 0x7f800000U) == 0x7f800000U ||
                (keys[1] & 0x7f800000U) == 0x7f800000U ||
                (keys[2] & 0x7f800000U) == 0x7f800000U ||
                keys[0] == 0x80000000U || keys[1] == 0x80000000U ||
                keys[2] == 0x80000000U) {
            goto fallback;
        }
        hash = (uint32_t)((uint64_t)keys[0] * 0x9e3779b1U) ^
               (uint32_t)((uint64_t)keys[1] * 0x85ebca77U) ^
               (uint32_t)((uint64_t)keys[2] * 0xc2b2ae3dU);
        hash ^= hash >> 16U;
        hash = (uint32_t)((uint64_t)hash * 0x7feb352dU);
        slot = (hash ^ (hash >> 15U)) & (capacity - 1U);
        for (probes = 0U; probes < 64U; ++probes) {
            position = slots[slot];
            if (position == 0U) {
                if (distinct == limit) {
                    goto fallback;
                }
                memcpy(bins[distinct].rgb, keys, sizeof(keys));
                bins[distinct].weight = 1U;
                slots[slot] = ++distinct;
                break;
            }
            if (memcmp(bins[position - 1U].rgb, keys, sizeof(keys)) == 0) {
                ++bins[position - 1U].weight;
                break;
            }
            slot = (slot + 1U) & (capacity - 1U);
        }
        if (probes == 64U) {
            goto fallback;
        }
    }
    *unique = distinct;
    sixel_allocator_free(allocator, slots);
    return bins;

fallback:
    sixel_allocator_free(allocator, slots);
    sixel_allocator_free(allocator, bins);
#else
    (void)pixels;
    (void)count;
    (void)unique;
    (void)allocator;
#endif
    return NULL;
}

/* Typed float histogram entries retain sub-byte differences and out-of-gamut
 * coordinates. Occurrence weights describe identical triples, not cells on
 * a bounded lookup grid. Lookup selection is independent of this histogram.
 * Scale the nominal span to 255 for existing split/merge metrics, but do not
 * translate signed axes: subtracting an offset would erase tiny values.
 * Snap converts this zero-origin scale back to typed coordinates explicitly. */
static int
sixel_heckbert_float32_compare_refs(void const *left, void const *right)
{
    return sixel_heckbert_float32_compare(*(float const *const *)left,
                                          *(float const *const *)right);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_heckbert_cpu_float32_histogram(unsigned char const *data,
    unsigned int length, int pixelformat,
    sixel_heckbert_histogram_t *histogram, sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    float const *pixels;
    float const **sorted;
    sixel_heckbert_float32_bin_t *bins;
    double range[3];
    unsigned int count;
    unsigned int index;
    unsigned int channel;
    unsigned int unique;
    sixel_heckbert_tuple_t *entry;

    histogram->preserve_extended = 1;
    if (data == NULL || !SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat) ||
            sixel_helper_compute_depth(pixelformat) != 3 * sizeof(float) ||
            length == 0U || length % (3U * sizeof(float)) != 0U) {
        return SIXEL_BAD_ARGUMENT;
    }
    count = length / (3U * sizeof(float));
    pixels = (float const *)(void const *)data;
    for (channel = 0U; channel < 3U; ++channel) {
        range[channel] = sixel_pixelformat_float_channel_range(
            pixelformat, (int)channel);
    }
    bins = sixel_heckbert_float32_hash(pixels, count, &unique, allocator);
    if (bins != NULL) {
        /* The solver observes lexicographic order when split keys tie. */
        qsort(bins, unique, sizeof(*bins), sixel_heckbert_float32_compare_bins);
        status = sixel_heckbert_alloc_table(&histogram->table, 3U, unique,
                                           allocator);
        if (SIXEL_SUCCEEDED(status)) {
            for (index = 0U; index < unique; ++index) {
                entry = histogram->table[index];
                entry->value = bins[index].weight;
                for (channel = 0U; channel < 3U; ++channel) {
                    entry->components[channel] =
                        (double)bins[index].rgb[channel] * 255.0 /
                        range[channel];
                }
            }
            histogram->size = unique;
        }
        sixel_allocator_free(allocator, bins);
        return status;
    }
    /* Sort borrowed input references first. Allocating double tuples for
     * every pixel before deduplication exceeds the allocation limit even
     * for a repeated-color 4K image. Only distinct triples need tuples.
     * Positive per-axis scaling preserves order and equality, including
     * signed zero, so sorting finite source values gives the same bins. */
    /* count is nonzero here. Divide by it so this guard also compiles
     * when size_t can represent every unsigned int allocation count. */
    if (sizeof(*sorted) > (size_t)-1 / count) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    sorted = sixel_allocator_malloc(allocator, count * sizeof(*sorted));
    if (sorted == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    for (index = 0U; index < count; ++index) {
        sorted[index] = pixels + index * 3U;
        for (channel = 0U; channel < 3U; ++channel) {
            if (!isfinite(sorted[index][channel])) {
                status = SIXEL_BAD_ARGUMENT;
                goto end;
            }
        }
    }
    qsort(sorted, count, sizeof(*sorted), sixel_heckbert_float32_compare_refs);
    unique = 1U;
    for (index = 1U; index < count; ++index) {
        if (sixel_heckbert_float32_compare_refs(sorted + index - 1U,
                                               sorted + index) != 0) {
            unique++;
        }
    }
    status = sixel_heckbert_alloc_table(&histogram->table, 3U, unique,
                                      allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    unique = 0U;
    entry = NULL;
    for (index = 0U; index < count; ++index) {
        if (index != 0U &&
                sixel_heckbert_float32_compare_refs(sorted + index - 1U,
                                                   sorted + index) == 0) {
            entry->value++;
            continue;
        }
        entry = histogram->table[unique++];
        entry->value = 1U;
        for (channel = 0U; channel < 3U; ++channel) {
            entry->components[channel] =
                (double)sorted[index][channel] * 255.0 / range[channel];
        }
    }
    histogram->size = unique;
    status = SIXEL_OK;
end:
    sixel_allocator_free(allocator, sorted);
    return status;
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
