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

#include <float.h>
#include <limits.h>
#if HAVE_MATH_H
# include <math.h>
#endif
#include <string.h>
#include "compat_stub.h"
#include "dither-cost.h"
#include "dither.h"
#include "dither-carry.h"
#include "dither-clamp.h"
#include "dither-common-pipeline.h"
#include "dither-policy-fs-cpu-float32.h"
#include "palette.h"
#include "pixelformat.h"

/* Estimated bytes per painted pixel, as in dither-cost.c. */
#define SIXEL_COST_CELL    0.3f
#define SIXEL_COST_SIDE    2.0f
#define SIXEL_COST_NEAR    3.0f
#define SIXEL_COST_NEW     5.0f
#define SIXEL_COST_REACH   6
/* Every kernel reaches at most two columns and two rows away. */
#define SIXEL_COST_PAD     2
#define SIXEL_COST_ROWS    3

typedef struct sixel_cost_float32 {
    sixel_dither_policy_effective_t const *request;
    sixel_dither_t *dither;
    sixel_lookup_policy_interface_t *lookup;
    unsigned char *storage;     /* owns every array below */
    float *source;              /* the current row in the working space */
    float *carry[SIXEL_COST_ROWS];
    float *scales;              /* texture scale per block of this band */
    float *moments;             /* sum and sum of squares per block */
    sixel_index_t *cells;       /* painted indices, SIXEL_COST_STRIDE apart */
    unsigned char *painted;     /* bit N of a column: row N is painted */
    size_t row_samples;
    size_t carry_samples;
    int width;
    int band;                   /* SIXEL band of the scales */
    int plain;                  /* the working space is the output space */
    int hint;
    float weight;
    float wire[SIXEL_PALETTE_MAX * 3];      /* emitted, 0 to 255 */
    float working[SIXEL_PALETTE_MAX * 3];   /* registers to diffuse from */
    uint32_t seen[SIXEL_PALETTE_MAX];
    uint32_t search;
    /* State of the current row. */
    sixel_dither_6delta_row_t delta;
    unsigned char *skip;
    int row;
    int step;
} sixel_cost_float32_t;

int
sixel_dither_cost_float32_active(
    sixel_dither_policy_effective_t const *request)
{
    /* Without an RGB101 palette float32 delta keeps no pixel at all. */
    return sixel_dither_cost_active(request) &&
        SIXEL_WORKFORMAT_IS_FLOAT32(request->pixelformat) &&
        request->dither->use_rgb101_palette;
}

static int
sixel_cost_float32_band(int absolute_y)
{
    /* Warm-up rows of the first parallel band can precede the image. */
    return absolute_y >= 0 ? absolute_y / 6 : -((5 - absolute_y) / 6);
}

/* Express a working sample in 8-bit gamma units, without rounding it. */
static int
sixel_cost_float32_output(sixel_cost_float32_t const *cost,
                          float const *sample, float *output)
{
    double value[3];
    int n;

    if (cost->plain) {
        for (n = 0; n < 3; ++n) {
            output[n] = sample[n] * 255.0f;
        }
        return 1;
    }
    for (n = 0; n < 3; ++n) {
        value[n] = sample[n];
    }
    if (!sixel_dither_6delta_to_output(cost->dither,
            cost->request->pixelformat, value, value)) {
        return 0;
    }
    for (n = 0; n < 3; ++n) {
        output[n] = (float)(value[n] * 255.0);
        if (!isfinite(output[n])) {
            return 0;
        }
    }
    return 1;
}

static int
sixel_cost_float32_working(sixel_cost_float32_t const *cost,
                           unsigned char const *pixel, float *working)
{
    double value[3];
    int n;

    for (n = 0; n < 3; ++n) {
        value[n] = pixel[n] / 255.0;
    }
    if (!cost->plain && !sixel_dither_6delta_from_output(cost->dither,
            cost->request->pixelformat, value, value)) {
        return 0;
    }
    for (n = 0; n < 3; ++n) {
        working[n] = (float)value[n];
    }
    return 1;
}

static SIXELSTATUS
sixel_cost_float32_palette(sixel_cost_float32_t *cost)
{
    sixel_palette_float32_entries_view_t view;
    sixel_palette_t *palette;
    unsigned char const *wire;
    unsigned int count;
    int colors;
    int stride;
    int n;

    wire = sixel_dither_6delta_wire(cost->dither, &count);
    if (wire == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    colors = cost->dither->ncolors < SIXEL_PALETTE_MAX
        ? cost->dither->ncolors : SIXEL_PALETTE_MAX;
    memset(&view, 0, sizeof(view));
    palette = cost->dither->palette;
    stride = 0;
    if (palette != NULL && palette->vtbl != NULL &&
            palette->vtbl->get_entries_float32 != NULL &&
            SIXEL_SUCCEEDED(palette->vtbl->get_entries_float32(palette,
                &view)) && view.entries != NULL) {
        stride = view.depth / (int)sizeof(float);
        if (stride < 3) {
            stride = 0;
        }
    }
    for (n = 0; n < colors * 3; ++n) {
        /* The byte projection that updates the retained plane. */
        cost->wire[n] = (unsigned int)(n / 3) < count
            ? (float)((wire[n] * 255u + 50u) / 100u)
            : (float)cost->request->palette[n];
        cost->working[n] = stride != 0 &&
                (unsigned int)(n / 3) < view.entry_count
            ? view.entries[n / 3 * stride + n % 3]
            : sixel_pixelformat_byte_to_float(cost->request->pixelformat,
                n % 3, cost->request->palette[n]);
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_cost_float32_init(sixel_cost_float32_t *cost,
                        sixel_dither_policy_effective_t const *request)
{
    size_t width;
    size_t blocks;
    size_t floats;
    size_t n;

    memset(cost, 0, sizeof(*cost));
    if (request->data == NULL || request->palette == NULL ||
            request->result == NULL || request->width <= 0 ||
            request->height <= 0 || request->lookup_policy == NULL ||
            request->lookup_policy->vtbl == NULL ||
            request->lookup_policy->vtbl->map_pixel_hint == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    cost->request = request;
    cost->dither = request->dither;
    cost->lookup = request->lookup_policy;
    cost->weight = (float)request->dither->pipeline_6delta_byte_weight;
    cost->width = request->width;
    cost->band = INT_MIN;
    cost->hint = -1;
    cost->plain = request->dither->icc_workspace == NULL &&
        sixel_pixelformat_get_colorspace(request->pixelformat) ==
            SIXEL_COLORSPACE_SRGB &&
        sixel_palette_output_is_gamma(request->dither->palette);
    width = (size_t)request->width;
    if (width > SIZE_MAX / 256u - SIXEL_COST_PAD * 2u) {
        return SIXEL_BAD_ALLOCATION;
    }
    blocks = (width + SIXEL_COST_BLOCK - 1u) / SIXEL_COST_BLOCK;
    cost->row_samples = width * 3u;
    cost->carry_samples = (width + SIXEL_COST_PAD * 2u) * 3u;
    floats = cost->row_samples + cost->carry_samples * SIXEL_COST_ROWS +
        blocks * 3u;
    cost->storage = (unsigned char *)sixel_allocator_calloc(
        request->dither->allocator, floats * sizeof(float) +
        width * (SIXEL_COST_STRIDE * sizeof(sixel_index_t) + 1u), 1u);
    if (cost->storage == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    cost->source = (float *)(void *)cost->storage;
    for (n = 0; n < SIXEL_COST_ROWS; ++n) {
        cost->carry[n] = cost->source + cost->row_samples +
            cost->carry_samples * n + SIXEL_COST_PAD * 3u;
    }
    cost->scales = cost->source + cost->row_samples +
        cost->carry_samples * SIXEL_COST_ROWS;
    cost->moments = cost->scales + blocks;
    cost->cells = (sixel_index_t *)(void *)(cost->source + floats);
    cost->painted = (unsigned char *)(cost->cells +
        width * SIXEL_COST_STRIDE);
    return sixel_cost_float32_palette(cost);
}

static SIXELSTATUS
sixel_cost_float32_load(sixel_cost_float32_t *cost, int y)
{
    return sixel_dither_readonly_load(cost->source,
        (float const *)(void const *)cost->request->data +
            (size_t)y * cost->row_samples,
        (size_t)cost->width, cost->dither->icc_workspace);
}

/* Texture hides quantization error, so W grows with local variance:
 * 1 + variance / 25, up to 24. Measure the undithered target from row Y to
 * the end of its SIXEL band, in blocks that align with the bands. */
static SIXELSTATUS
sixel_cost_float32_scales(sixel_cost_float32_t *cost, int y)
{
    float output[3];
    float *moment;
    float count;
    float mean;
    float scale;
    SIXELSTATUS status;
    int blocks;
    int next;
    int row;
    int x;

    blocks = (cost->width + SIXEL_COST_BLOCK - 1) / SIXEL_COST_BLOCK;
    next = (cost->band + 1) * 6 - cost->request->band_origin;
    if (next > cost->request->height) {
        next = cost->request->height;
    }
    memset(cost->moments, 0, (size_t)blocks * 2u * sizeof(float));
    for (row = y; row < next; ++row) {
        status = sixel_cost_float32_load(cost, row);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        for (x = 0; x < cost->width; ++x) {
            /* A color without an output only loses its texture bonus. */
            if (!sixel_cost_float32_output(cost, cost->source + x * 3,
                                           output)) {
                output[1] = 0.0f;
            }
            moment = cost->moments + x / SIXEL_COST_BLOCK * 2;
            moment[0] += output[1];
            moment[1] += output[1] * output[1];
        }
    }
    for (x = 0; x < blocks; ++x) {
        count = (float)((next - y) * (x + 1 < blocks ? SIXEL_COST_BLOCK
            : cost->width - x * SIXEL_COST_BLOCK));
        mean = cost->moments[x * 2] / count;
        scale = 1.0f + (cost->moments[x * 2 + 1] / count - mean * mean)
            / 25.0f;
        /* A nonfinite source fails both tests and is reported later. */
        cost->scales[x] = scale > 24.0f ? 24.0f : scale > 1.0f ? scale : 1.0f;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_cost_float32_begin_row(sixel_cost_float32_t *cost, int y, int step,
                             int record)
{
    sixel_dither_t *dither;
    SIXELSTATUS status;
    size_t index;
    int absolute_y;
    int band;

    dither = cost->dither;
    absolute_y = cost->request->band_origin + y;
    band = sixel_cost_float32_band(absolute_y);
    if (band != cost->band) {
        cost->band = band;
        memset(cost->painted, 0, (size_t)cost->width);
        status = sixel_cost_float32_scales(cost, y);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }
    cost->row = absolute_y - band * 6;
    cost->step = step;
    cost->skip = NULL;
    index = absolute_y < 0 ? 0u : (size_t)absolute_y * (size_t)cost->width;
    if (record && dither->pipeline_accumulation_result_mask != NULL &&
            dither->pipeline_accumulation_result_mask_size >=
                index + (size_t)cost->width) {
        cost->skip = dither->pipeline_accumulation_result_mask + index;
    }
    sixel_dither_6delta_row_prepare(dither, absolute_y, &cost->delta);
    return sixel_cost_float32_load(cost, y);
}

static float
sixel_cost_float32_distance(float const *a, float const *b)
{
    float dr;
    float dg;
    float db;

    dr = a[0] - b[0];
    dg = a[1] - b[1];
    db = a[2] - b[2];
    return dr * dr + dg * dg + db * db;
}

/* Try the colors painted so far in column X of this SIXEL band. */
static void
sixel_cost_float32_try_column(sixel_cost_float32_t *cost,
                              float const *query, int x, float charge,
                              float *best, int *choice)
{
    sixel_index_t const *cell;
    unsigned int rows;
    float total;
    int index;

    cell = cost->cells + (size_t)x * SIXEL_COST_STRIDE;
    for (rows = cost->painted[x]; rows != 0u; rows >>= 1, ++cell) {
        if ((rows & 1u) == 0u) {
            continue;
        }
        index = *cell;
        /* Charges only rise during a search, so one comparison is enough. */
        if (cost->seen[index] == cost->search) {
            continue;
        }
        cost->seen[index] = cost->search;
        total = sixel_cost_float32_distance(query,
            cost->wire + (size_t)index * 3u) + charge;
        if (total < *best) {
            *best = total;
            *choice = index;
        }
    }
}

/* Choose the cheapest color for SAMPLE, which is QUERY in output units.
 * BEST enters as the distance to the retained color, which needs no bytes.
 * The result is -1 to keep it and -2 when the lookup fails. */
static int
sixel_cost_float32_choose(sixel_cost_float32_t *cost, float const *sample,
                          float const *query, int x, float unit, float best)
{
    float charge;
    int choice;
    int index;
    int reach;
    int near_x;

    choice = -1;
    ++cost->search;
    sixel_cost_float32_try_column(cost, query, x, unit * SIXEL_COST_CELL,
        &best, &choice);
    charge = unit * SIXEL_COST_SIDE;
    for (near_x = x - 1; near_x <= x + 1; near_x += 2) {
        if (best <= charge) {
            return choice;
        }
        if (near_x >= 0 && near_x < cost->width) {
            sixel_cost_float32_try_column(cost, query, near_x, charge, &best,
                &choice);
        }
    }
    charge = unit * SIXEL_COST_NEAR;
    near_x = x - cost->step;
    for (reach = 2; reach <= SIXEL_COST_REACH; ++reach) {
        near_x -= cost->step;
        if (best <= charge) {
            return choice;
        }
        if (near_x >= 0 && near_x < cost->width) {
            sixel_cost_float32_try_column(cost, query, near_x, charge, &best,
                &choice);
        }
    }
    charge = unit * SIXEL_COST_NEW;
    if (best <= charge) {
        return choice;
    }
    index = cost->lookup->vtbl->map_pixel_hint(cost->lookup,
        (unsigned char const *)(void const *)sample, cost->hint);
    if (index < 0 || index >= SIXEL_PALETTE_MAX) {
        return -2;
    }
    cost->hint = index;
    return sixel_cost_float32_distance(query,
        cost->wire + (size_t)index * 3u) + charge < best ? index : choice;
}

/* Choose the color of SAMPLE at column X and store its working value in
 * SHOWN. The result is a palette index, -1 to keep the retained color, or
 * -2 when the lookup fails. */
static int
sixel_cost_float32_select(sixel_cost_float32_t *cost, float const *sample,
                          int x, float *shown)
{
    unsigned char const *retained;
    double normalized[3];
    float query[3];
    float kept[3];
    float best;
    float gap;
    float widest;
    float unit;
    float threshold;
    int choice;
    int n;

    retained = NULL;
    best = FLT_MAX;
    threshold = 0.0f;
    widest = 0.0f;
    unit = cost->weight * cost->scales[x / SIXEL_COST_BLOCK];
    if (!sixel_cost_float32_output(cost, sample, query)) {
        /* No distance is known, so paint what the lookup finds. */
        choice = cost->lookup->vtbl->map_pixel_hint(cost->lookup,
            (unsigned char const *)(void const *)sample, cost->hint);
        if (choice < 0 || choice >= SIXEL_PALETTE_MAX) {
            return -2;
        }
    } else {
        if (cost->delta.pixels != NULL && x < cost->delta.x_limit &&
                (cost->delta.valid == NULL || cost->delta.valid[x] != 0u)) {
            retained = cost->delta.pixels + (size_t)x * 3u;
            if (!sixel_cost_float32_working(cost, retained, shown)) {
                retained = NULL;
            }
        }
        if (retained != NULL) {
            for (n = 0; n < 3; ++n) {
                kept[n] = retained[n];
                gap = fabsf(query[n] - kept[n]);
                if (gap > widest) {
                    widest = gap;
                }
                normalized[n] = query[n] / 255.0;
            }
            best = sixel_cost_float32_distance(query, kept);
            if (cost->dither->pipeline_6delta_threshold != 0u) {
                threshold = (float)sixel_delta_mask_threshold_float32(
                    &cost->dither->pipeline_residual_mask, x, cost->delta.y,
                    cost->dither->pipeline_6delta_threshold, normalized,
                    retained);
            }
        }
        choice = -1;
        /* The threshold comes first, as in dither-cost.c. */
        if (retained == NULL || (!(threshold > 0.0f && widest <= threshold) &&
                best > unit * SIXEL_COST_CELL)) {
            choice = sixel_cost_float32_choose(cost, sample, query, x, unit,
                                               best);
        }
        /* Only an overflow can leave a pixel with nothing to keep. */
        if (choice == -1 && retained == NULL) {
            return -2;
        }
    }
    if (choice >= 0) {
        cost->cells[(size_t)x * SIXEL_COST_STRIDE + (size_t)cost->row] =
            (sixel_index_t)choice;
        cost->painted[x] = (unsigned char)(cost->painted[x]
            | (1u << cost->row));
        memcpy(shown, cost->working + (size_t)choice * 3u,
               3u * sizeof(float));
    } else if (choice == -1 && cost->skip != NULL) {
        /* Bit 1 asks for refinement of a visible difference. */
        cost->skip[x] = (unsigned char)(widest >= 0.5f ? 3u : 1u);
    }
    return choice;
}

/* The taps of every residual size for LSO2, or the fixed ones of METHOD. */
typedef struct sixel_cost_float32_taps {
    sixel_dither_carry_tap_t const *taps;
    int count;
    int lso2;
    float fixed[12];
} sixel_cost_float32_taps_t;

static sixel_dither_carry_tap_t const sixel_cost_float32_lso2[] = {
    {1, 0, 0}, {2, 0, 0}, {-1, 1, 0}, {0, 1, 0}, {1, 1, 0}, {0, 2, 0}
};

static int const (*
sixel_cost_float32_lso2_rows(void))[7]
{
#include "lso2.h"
    return var_coefs;
}

static SIXELSTATUS
sixel_cost_float32_prepare_taps(sixel_cost_float32_taps_t *taps, int method)
{
    sixel_dither_carry_kernel_t const *kernel;
    int n;

    memset(taps, 0, sizeof(*taps));
    if (method == SIXEL_DIFFUSE_LSO2) {
        taps->lso2 = 1;
        taps->taps = sixel_cost_float32_lso2;
        taps->count = (int)(sizeof(sixel_cost_float32_lso2) /
            sizeof(sixel_cost_float32_lso2[0]));
        return SIXEL_OK;
    }
    kernel = sixel_dither_carry_kernel(method);
    if (kernel == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    taps->taps = kernel->taps;
    taps->count = kernel->count;
    for (n = 0; n < kernel->count; ++n) {
        taps->fixed[n] = (float)kernel->taps[n].weight /
            (float)kernel->denominator;
    }
    return SIXEL_OK;
}

/* Spread ERROR from column X. ROWS are this row of residuals and the two
 * below it. Their padding absorbs what leaves the image sideways. */
static void
sixel_cost_float32_diffuse(sixel_cost_float32_taps_t const *taps,
                           float const *weights, float *const rows[3], int x,
                           int direction, float const *error)
{
    int const (*table)[7];
    int const *entry;
    float *target;
    float factor[3];
    float magnitude;
    int level[3];
    int n;
    int tap;

    table = NULL;
    if (taps->lso2) {
        table = sixel_cost_float32_lso2_rows();
        for (n = 0; n < 3; ++n) {
            magnitude = fabsf(error[n]);
            level[n] = magnitude >= 1.0f ? 255
                : (int)(magnitude * 255.0f + 0.5f);
            entry = table[level[n]];
            factor[n] = error[n] / (float)(entry[6] != 0 ? entry[6] : 1);
        }
    }
    for (tap = 0; tap < taps->count; ++tap) {
        target = rows[taps->taps[tap].dy]
            + (x + direction * taps->taps[tap].dx) * 3;
        for (n = 0; n < 3; ++n) {
            target[n] += table != NULL
                ? factor[n] * (float)table[level[n]][tap]
                : error[n] * weights[tap];
        }
    }
}

SIXELSTATUS
sixel_dither_cost_float32_apply(
    sixel_dither_policy_effective_t const *request, int method)
{
    sixel_cost_float32_t cost;
    sixel_cost_float32_taps_t taps;
    sixel_dither_perturb_t perturb;
    sixel_dither_clamp_t clamp;
    sixel_dither_t *dither;
    sixel_index_t *result;
    float *rows[SIXEL_COST_ROWS];
    float const *offset;
    float const *weights;
    float perturbed[4];
    float sample[3];
    float shown[3];
    float error[3];
    SIXELSTATUS status;
    size_t index;
    int absolute_y;
    int choice;
    int diffuse;
    int direction;
    int end;
    int masked;
    int n;
    int record;
    int x;
    int y;

    dither = request->dither;
    memset(&clamp, 0, sizeof(clamp));
    status = sixel_cost_float32_init(&cost, request);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_cost_float32_prepare_taps(&taps, method);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_dither_clamp_init_borrowed(&clamp,
        (float const *)(void const *)request->data, request->width,
        request->height, 3, request->pixelformat, dither->clamp_policy,
        dither->clamp_threshold, dither->icc_workspace);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    memset(&perturb, 0, sizeof(perturb));
    if (method == SIXEL_DIFFUSE_FS) {
        sixel_dither_perturb_float_init(&perturb, dither->diffusion_perturb,
                                        dither->diffusion_perturb_seed);
    }
    weights = taps.fixed;
    diffuse = sixel_dither_pipeline_6delta_error_mode(dither)
        == SIXEL_6DELTA_ERROR_DIFFUSE;
    masked = dither->pipeline_transparent_mask != NULL &&
        dither->pipeline_transparent_keycolor >= 0 &&
        dither->pipeline_transparent_keycolor < SIXEL_PALETTE_MAX;
    for (y = 0; y < request->height; ++y) {
        absolute_y = request->band_origin + y;
        record = absolute_y >= request->output_start;
        result = request->result + (size_t)y * (size_t)request->width;
        direction = request->method_for_scan == SIXEL_SCAN_SERPENTINE &&
            (absolute_y & 1) != 0 ? -1 : 1;
        status = sixel_cost_float32_begin_row(&cost, y, direction, record);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        for (n = 0; n < SIXEL_COST_ROWS; ++n) {
            rows[n] = cost.carry[(y + n) % SIXEL_COST_ROWS];
        }
        x = direction > 0 ? 0 : request->width - 1;
        end = direction > 0 ? request->width : -1;
        for (; x != end; x += direction) {
            if (masked && absolute_y >= 0) {
                index = (size_t)absolute_y * (size_t)request->width
                    + (size_t)x;
                if (index < dither->pipeline_transparent_mask_size &&
                        dither->pipeline_transparent_mask[index] != 0u) {
                    if (record) {
                        result[x] = (sixel_index_t)
                            dither->pipeline_transparent_keycolor;
                    }
                    continue;
                }
            }
            for (n = 0; n < 3; ++n) {
                sample[n] = cost.source[x * 3 + n] + rows[0][x * 3 + n];
                if (!isfinite(sample[n])) {
                    sixel_helper_set_additional_message(
                        "Diffusion: nonfinite working sample.");
                    status = SIXEL_BAD_INPUT;
                    goto end;
                }
            }
            status = sixel_dither_clamp_pixel(&clamp,
                (size_t)y * (size_t)request->width + (size_t)x, sample);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            choice = sixel_cost_float32_select(&cost, sample, x, shown);
            if (choice < -1) {
                status = SIXEL_BAD_INPUT;
                goto end;
            }
            if (record) {
                result[x] = (sixel_index_t)(choice >= 0
                    ? choice : dither->pipeline_accumulation_keycolor);
            }
            if (choice < 0 && !diffuse) {
                continue;
            }
            offset = sixel_dither_target_offset_at(dither, x, absolute_y,
                                                   request->width);
            for (n = 0; n < 3; ++n) {
                error[n] = sample[n] - shown[n];
                if (offset != NULL) {
                    /* Lookup kept the source; feedback follows the target. */
                    error[n] += offset[n];
                }
            }
            if (perturb.enabled) {
                sixel_dither_perturb_float(&perturb, x, absolute_y,
                                           perturbed);
                weights = perturbed;
            }
            sixel_cost_float32_diffuse(&taps, weights, rows, x, direction,
                                       error);
        }
        memset(rows[0] - SIXEL_COST_PAD * 3, 0,
               cost.carry_samples * sizeof(float));
        if (record) {
            sixel_dither_pipeline_row_notify(dither, absolute_y);
        }
    }
    status = SIXEL_OK;

end:
    sixel_dither_clamp_finish(&clamp);
    if (cost.storage != NULL) {
        sixel_allocator_free(dither->allocator, cost.storage);
    }
    return status;
}

/* Keep these byte estimates local when the integer unit follows us. */
#undef SIXEL_COST_CELL
#undef SIXEL_COST_SIDE
#undef SIXEL_COST_NEAR
#undef SIXEL_COST_NEW
#undef SIXEL_COST_REACH
#undef SIXEL_COST_PAD
#undef SIXEL_COST_ROWS

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
