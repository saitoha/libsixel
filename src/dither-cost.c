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
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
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
#include "dither-cost.h"
#include "dither.h"
#include "dither-carry.h"
#include "dither-common-pipeline.h"

/*
 * Costs are tenths of a byte. They describe a pixel whose color already
 * occurs in its own six-row cell column, in an adjacent column, in a column
 * up to SIXEL_COST_REACH away, or nowhere near.
 */
#define SIXEL_COST_CELL    3
#define SIXEL_COST_SIDE    20
#define SIXEL_COST_NEAR    30
#define SIXEL_COST_NEW     50
#define SIXEL_COST_REACH   6
/* Texture hides quantization error, so W grows with local variance. The
 * scale is 1 + variance / 25 in eighths, from 1 to 24. */
#define SIXEL_COST_ONE     8
#define SIXEL_COST_MAX     (24 * SIXEL_COST_ONE)

int
sixel_dither_cost_supported(int method)
{
    return method == SIXEL_DIFFUSE_LSO2 ||
        sixel_dither_carry_kernel(method) != NULL;
}

int
sixel_dither_cost_active(sixel_dither_policy_effective_t const *request)
{
    return request->dither != NULL &&
        request->dither->pipeline_6delta_enabled &&
        request->dither->pipeline_6delta_byte_weight != 0u &&
        request->depth == 3;
}

/* Retained RGB is what the terminal shows after wire rounding. Compare
 * palette entries in the same form, as the ordinary post-lookup test does. */
static void
sixel_cost_prepare_wire(sixel_dither_t const *dither,
                        unsigned char const *palette,
                        unsigned char *wire)
{
    int n;
    int count;

    count = (dither->ncolors < SIXEL_PALETTE_MAX
        ? dither->ncolors : SIXEL_PALETTE_MAX) * 3;
    for (n = 0; n < count; ++n) {
        wire[n] = palette[n];
        if (dither->pipeline_6delta_hls_bytes != NULL) {
            if ((unsigned int)(n / 3) < dither->pipeline_6delta_hls_count) {
                wire[n] = dither->pipeline_6delta_hls_bytes[n];
            }
        } else if (dither->pipeline_6delta_rgb101) {
            wire[n] = (unsigned char)(
                (((palette[n] * 100u + 127u) / 255u) * 255u + 50u) / 100u);
        }
    }
}

static int
sixel_cost_band(int absolute_y)
{
    /* Warm-up rows of the first parallel band can precede the image. */
    return absolute_y >= 0 ? absolute_y / 6 : -((5 - absolute_y) / 6);
}

/* Measure the undithered target. Blocks align with SIXEL bands, so parallel
 * bands agree on every complete block. */
static void
sixel_cost_prepare_scales(sixel_dither_cost_t *cost,
                          sixel_dither_policy_effective_t const *request)
{
    unsigned char const *pixel;
    uint32_t sum;
    uint32_t squares;
    uint32_t count;
    uint32_t variance;
    uint32_t scale;
    int y;
    int next;
    int row;
    int block;
    int x;
    int x_end;
    int value;

    block = 0;
    for (y = 0; y < request->height; y = next) {
        next = (sixel_cost_band(request->band_origin + y) + 1) * 6
            - request->band_origin;
        if (next > request->height) {
            next = request->height;
        }
        for (x = 0; x < request->width; x = x_end) {
            x_end = x + SIXEL_COST_BLOCK;
            if (x_end > request->width) {
                x_end = request->width;
            }
            sum = 0u;
            squares = 0u;
            for (row = y; row < next; ++row) {
                pixel = request->data
                    + ((size_t)row * (size_t)request->width + (size_t)x) * 3u;
                for (value = x; value < x_end; ++value, pixel += 3) {
                    sum += pixel[1];
                    squares += (uint32_t)pixel[1] * pixel[1];
                }
            }
            count = (uint32_t)(next - y) * (uint32_t)(x_end - x);
            /* At most 48 * 48 * 255^2, below 2^28. */
            variance = (count * squares - sum * sum) / (count * count);
            scale = SIXEL_COST_ONE + variance * SIXEL_COST_ONE / 25u;
            if (scale > SIXEL_COST_MAX) {
                scale = SIXEL_COST_MAX;
            }
            cost->scales[block++] = (unsigned char)scale;
        }
    }
}

SIXELSTATUS
sixel_dither_cost_init(sixel_dither_cost_t *cost,
                       sixel_dither_policy_effective_t const *request)
{
    size_t width;
    size_t blocks;

    memset(cost, 0, sizeof(*cost));
    if (request->data == NULL || request->palette == NULL ||
            request->result == NULL || request->width <= 0 ||
            request->height <= 0 || request->lookup_policy == NULL ||
            request->lookup_policy->vtbl == NULL ||
            request->lookup_policy->vtbl->map_pixel_hint == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    width = (size_t)request->width;
    cost->dither = request->dither;
    cost->lookup = request->lookup_policy;
    cost->weight = request->dither->pipeline_6delta_byte_weight;
    cost->width = request->width;
    cost->hint = -1;
    cost->columns = (request->width + SIXEL_COST_BLOCK - 1)
        / SIXEL_COST_BLOCK;
    cost->first_band = sixel_cost_band(request->band_origin);
    blocks = (size_t)(sixel_cost_band(request->band_origin
        + request->height - 1) - cost->first_band + 1)
        * (size_t)cost->columns;
    if (width > SIZE_MAX / 128u || blocks > SIZE_MAX / 4u) {
        return SIXEL_BAD_ALLOCATION;
    }
    cost->storage = (unsigned char *)sixel_allocator_calloc(
        request->dither->allocator,
        width * SIXEL_COST_STRIDE * sizeof(sixel_index_t) + width + blocks,
        1u);
    if (cost->storage == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    cost->cells = (sixel_index_t *)(void *)cost->storage;
    cost->painted = (unsigned char *)(cost->cells
        + width * SIXEL_COST_STRIDE);
    cost->scales = cost->painted + width;
    sixel_cost_prepare_wire(request->dither, request->palette, cost->wire);
    sixel_cost_prepare_scales(cost, request);
    return SIXEL_OK;
}

void
sixel_dither_cost_free(sixel_dither_cost_t *cost)
{
    if (cost->storage != NULL) {
        sixel_allocator_free(cost->dither->allocator, cost->storage);
        cost->storage = NULL;
    }
}

void
sixel_dither_cost_begin_row(sixel_dither_cost_t *cost,
                            int absolute_y, int step, int record)
{
    sixel_dither_t *dither;
    int band;

    dither = cost->dither;
    band = sixel_cost_band(absolute_y);
    cost->row = absolute_y - band * 6;
    if (cost->row == 0) {
        memset(cost->painted, 0, (size_t)cost->width);
    }
    cost->row_scales = cost->scales
        + (size_t)(band - cost->first_band) * (size_t)cost->columns;
    cost->absolute_index = absolute_y < 0 ? 0u
        : (size_t)absolute_y * (size_t)cost->width;
    cost->step = step;
    cost->record = record;
    cost->skip = NULL;
    if (record && dither->pipeline_accumulation_result_mask != NULL &&
            dither->pipeline_accumulation_result_mask_size >=
                cost->absolute_index + (size_t)cost->width) {
        cost->skip = dither->pipeline_accumulation_result_mask
            + cost->absolute_index;
    }
    sixel_dither_6delta_row_prepare(dither, absolute_y, &cost->delta);
}

static unsigned int
sixel_cost_distance(unsigned char const *a, unsigned char const *b)
{
    int dr;
    int dg;
    int db;

    dr = (int)a[0] - (int)b[0];
    dg = (int)a[1] - (int)b[1];
    db = (int)a[2] - (int)b[2];
    return (unsigned int)(dr * dr + dg * dg + db * db);
}

/* Try the colors painted so far in column X of this SIXEL band. */
static void
sixel_cost_try_column(sixel_dither_cost_t *cost,
                      unsigned char const *sample,
                      int x,
                      unsigned int charge,
                      unsigned int *best,
                      int *choice)
{
    sixel_index_t const *cell;
    unsigned int rows;
    unsigned int total;
    int index;

    cell = cost->cells + (size_t)x * SIXEL_COST_STRIDE;
    for (rows = cost->painted[x]; rows != 0u; rows >>= 1, ++cell) {
        if ((rows & 1u) == 0u) {
            continue;
        }
        index = *cell;
        if (cost->seen[index] == cost->search) {
            continue;
        }
        cost->seen[index] = cost->search;
        total = sixel_cost_distance(sample, cost->wire + (size_t)index * 3u)
            + charge;
        if (total < *best) {
            *best = total;
            *choice = index;
        }
    }
}

/* Choose the cheapest color for SAMPLE. BEST enters as the distance to the
 * retained color, which needs no bytes, and the result is -1 to keep it. */
static int
sixel_cost_choose(sixel_dither_cost_t *cost,
                  unsigned char const *sample,
                  int x,
                  unsigned int unit,
                  unsigned int best)
{
    unsigned int charge;
    unsigned int distance;
    int choice;
    int index;
    int reach;
    int near_x;

    choice = -1;
    ++cost->search;
    charge = unit * SIXEL_COST_CELL / 10u;
    if (cost->painted[x] != 0u) {
        sixel_cost_try_column(cost, sample, x, charge, &best, &choice);
    }
    charge = unit * SIXEL_COST_SIDE / 10u;
    for (near_x = x - 1; near_x <= x + 1; near_x += 2) {
        if (best <= charge) {
            return choice;
        }
        if (near_x >= 0 && near_x < cost->width &&
                cost->painted[near_x] != 0u) {
            sixel_cost_try_column(cost, sample, near_x, charge, &best,
                &choice);
        }
    }
    charge = unit * SIXEL_COST_NEAR / 10u;
    near_x = x - cost->step;
    for (reach = 2; reach <= SIXEL_COST_REACH; ++reach) {
        near_x -= cost->step;
        if (best <= charge) {
            return choice;
        }
        if (near_x >= 0 && near_x < cost->width &&
                cost->painted[near_x] != 0u) {
            sixel_cost_try_column(cost, sample, near_x, charge, &best,
                &choice);
        }
    }
    charge = unit * SIXEL_COST_NEW / 10u;
    if (best <= charge) {
        return choice;
    }
    index = cost->lookup->vtbl->map_pixel_hint(cost->lookup, sample,
        cost->hint);
    if (index < 0 || index >= SIXEL_PALETTE_MAX) {
        return -2;
    }
    cost->hint = index;
    distance = sixel_cost_distance(sample, cost->wire + (size_t)index * 3u);
    return distance + charge < best ? index : choice;
}

int
sixel_dither_cost_select(sixel_dither_cost_t *cost,
                         unsigned char const *sample, int x,
                         unsigned char const **retained)
{
    unsigned char const *shown;
    unsigned int unit;
    unsigned int distance;
    int keycolor;
    int choice;

    shown = NULL;
    distance = UINT_MAX;
    if (cost->delta.pixels != NULL && x < cost->delta.x_limit &&
            (cost->delta.valid == NULL || cost->delta.valid[x] != 0u)) {
        if ((!cost->delta.threshold_uniform ||
                cost->delta.threshold != 0u) &&
                sixel_dither_6delta_row_try_keep_rgb888(cost->dither,
                    &cost->delta, cost->absolute_index + (size_t)x, x,
                    sample, cost->record, retained, &keycolor)) {
            return -1;
        }
        shown = cost->delta.pixels + (size_t)x * 3u;
        distance = sixel_cost_distance(sample, shown);
    }
    /* W <= 10000 and scale <= 24 keep W * scale * 5 bytes plus the largest
     * squared distance below 2^21. */
    unit = cost->weight * cost->row_scales[x / SIXEL_COST_BLOCK]
        / SIXEL_COST_ONE;
    choice = -1;
    if (distance > unit * SIXEL_COST_CELL / 10u) {
        choice = sixel_cost_choose(cost, sample, x, unit, distance);
    }
    if (choice >= 0) {
        cost->cells[(size_t)x * SIXEL_COST_STRIDE + (size_t)cost->row] =
            (sixel_index_t)choice;
        cost->painted[x] = (unsigned char)(cost->painted[x]
            | (1u << cost->row));
    } else if (choice == -1) {
        *retained = shown;
        if (cost->skip != NULL) {
            /* Bit 1 asks for refinement of a nonexact keep. */
            cost->skip[x] = (unsigned char)(distance != 0u ? 3u : 1u);
        }
    }
    return choice;
}

/* The float32 unit uses bytes instead of tenths of a byte. Either unit
 * can come first in a unity or amalgamated build. */
#undef SIXEL_COST_CELL
#undef SIXEL_COST_SIDE
#undef SIXEL_COST_NEAR
#undef SIXEL_COST_NEW
#undef SIXEL_COST_REACH
#undef SIXEL_COST_ONE
#undef SIXEL_COST_MAX

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
