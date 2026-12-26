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

#include "dither-policy-lso2-cpu-8bit.h"
#include "dither.h"
#include "dither-policy-private.h"
#include "dither-common-pipeline.h"
#include "dither-cost.h"
#include "pixelformat.h"
#include "sixel_atomic.h"

/*
 * Private dither context for this policy implementation.
 * Keep only members used by this translation unit.
 */
typedef struct sixel_dither_policy_lso2_context {
    sixel_dither_clamp_t clamp;
    sixel_index_t *result;
    unsigned char *pixels;
    int width;
    int height;
    int band_origin;
    int output_start;
    int depth;
    unsigned char *palette;
    int method_for_scan;
    struct sixel_lookup_policy_interface *lookup_policy;
    int pixelformat;
    unsigned char const *transparent_mask;
    size_t transparent_mask_size;
    int transparent_keycolor;
} sixel_dither_policy_lso2_context_t;

static void
sixel_dither_scanline_params_varcoeff_8bit(int serpentine,
                             int index,
                             int limit,
                             int *start,
                             int *end,
                             int *step,
                             int *direction)
{
    if (serpentine && (index & 1)) {
        *start = limit - 1;
        *end = -1;
        *step = -1;
        *direction = -1;
    } else {
        *start = 0;
        *end = limit;
        *step = 1;
        *direction = 1;
    }
}

static const int (*
lso2_table_varcoeff_8bit(void))[7]
{
#include "lso2.h"
    return var_coefs;
}

#define VARERR_SCALE_SHIFT 12
#define VARERR_SCALE       (1 << VARERR_SCALE_SHIFT)
#define VARERR_ROUND       (1 << (VARERR_SCALE_SHIFT - 1))
#define VARERR_MAX_VALUE   (255 * VARERR_SCALE)

static int32_t
sixel_varcoeff_safe_denom_8bit(int value)
{
    if (value == 0) {
        /*
         * Current generated rows have nonzero denominators. Keep this guard
         * so an empty row in a replacement coefficient table stays harmless.
         */
        return 1;
    }
    return value;
}

static int32_t
diffuse_varerr_term(int32_t error, int weight, int denom)
{
    int64_t delta;

    delta = (int64_t)error * (int64_t)weight;
    if (delta >= 0) {
        delta = (delta + denom / 2) / denom;
    } else {
        delta = (delta - denom / 2) / denom;
    }

    return (int32_t)delta;
}

/*
 * Byte residuals are (sample - target) << VARERR_SCALE_SHIFT and select the
 * coefficient row by |sample - target|, so the six taps of a residual depend
 * only on that row index and the sign.  diffuse_varerr_term() rounds half
 * away from zero, symmetric in the sign, so a table of the taps for every
 * positive residual reproduces each per-pixel quotient exactly.
 * Readers use the same array type as the initializer: C99 cannot add const
 * through a pointer to an array. Only lso2_prepare_terms_8bit writes it.
 */
typedef int32_t sixel_lso2_terms_8bit_t[256][6];

static void
lso2_prepare_terms_8bit(sixel_lso2_terms_8bit_t terms)
{
    const int (*table)[7];
    const int *entry;
    int denom;
    int index;
    int tap;

    table = lso2_table_varcoeff_8bit();
    for (index = 0; index < 256; ++index) {
        entry = table[index];
        denom = sixel_varcoeff_safe_denom_8bit(entry[6]);
        for (tap = 0; tap < 6; ++tap) {
            terms[index][tap] = diffuse_varerr_term(
                index << VARERR_SCALE_SHIFT, entry[tap], denom);
        }
    }
}

/*
 * Add a 12-bit fixed-point delta to a byte sample, round to nearest and
 * saturate to 0..255.  Clamping the fixed-point sum to [0, 255 << 12] before
 * rounding, as this helper once did, gives the same byte: a sum below zero
 * rounds to zero or below and a sum above the range rounds to 255 or above.
 * Residuals stay within +-(255 << 12) and the generated weights within the
 * denominator, so the sum fits an int32_t.
 */
static void
diffuse_varerr_apply_direct(unsigned char *target,
                            int depth,
                            size_t offset,
                            int32_t delta)
{
    int32_t value;

    value = ((int32_t)target[offset * depth] << VARERR_SCALE_SHIFT) + delta;
    if (value < 0) {
        value = 0;
    }
    value = (value + VARERR_ROUND) >> VARERR_SCALE_SHIFT;
    if (value > 255) {
        value = 255;
    }
    target[offset * depth] = (unsigned char)value;
}

static void
diffuse_lso2(unsigned char *data,
             int width,
             int height,
             int x,
             int y,
             int depth,
             int32_t error,
             int index,
             int direction,
             sixel_lso2_terms_8bit_t terms)
{
    const int (*table)[7];
    const int *entry;
    int denom;
    int sign;
    int32_t term_r;
    int32_t term_r2;
    int32_t term_dl;
    int32_t term_d;
    int32_t term_dr;
    int32_t term_d2;
    size_t offset;

    if (error == 0) {
        return;
    }
    if (index < 0) {
        index = 0;
    }
    if (index > 255) {
        index = 255;
    }

    if (error == (index << VARERR_SCALE_SHIFT)
            || error == -(index << VARERR_SCALE_SHIFT)) {
        sign = error > 0 ? 1 : -1;
        term_r = sign * terms[index][0];
        term_r2 = sign * terms[index][1];
        term_dl = sign * terms[index][2];
        term_d = sign * terms[index][3];
        term_dr = sign * terms[index][4];
        term_d2 = sign * terms[index][5];
    } else {
        /* A residual off the byte grid takes the general quotient. */
        table = lso2_table_varcoeff_8bit();
        entry = table[index];
        denom = sixel_varcoeff_safe_denom_8bit(entry[6]);
        term_r = diffuse_varerr_term(error, entry[0], denom);
        term_r2 = diffuse_varerr_term(error, entry[1], denom);
        term_dl = diffuse_varerr_term(error, entry[2], denom);
        term_d = diffuse_varerr_term(error, entry[3], denom);
        term_dr = diffuse_varerr_term(error, entry[4], denom);
        term_d2 = diffuse_varerr_term(error, entry[5], denom);
    }

    if (direction >= 0) {
        if (x + 1 < width) {
            offset = (size_t)y * (size_t)width + (size_t)(x + 1);
            diffuse_varerr_apply_direct(data, depth, offset, term_r);
        }
        if (x + 2 < width) {
            offset = (size_t)y * (size_t)width + (size_t)(x + 2);
            diffuse_varerr_apply_direct(data, depth, offset, term_r2);
        }
        if (y + 1 < height && x - 1 >= 0) {
            offset = (size_t)(y + 1) * (size_t)width;
            offset += (size_t)(x - 1);
            diffuse_varerr_apply_direct(data, depth, offset, term_dl);
        }
        if (y + 1 < height) {
            offset = (size_t)(y + 1) * (size_t)width + (size_t)x;
            diffuse_varerr_apply_direct(data, depth, offset, term_d);
        }
        if (y + 1 < height && x + 1 < width) {
            offset = (size_t)(y + 1) * (size_t)width;
            offset += (size_t)(x + 1);
            diffuse_varerr_apply_direct(data, depth, offset, term_dr);
        }
        if (y + 2 < height) {
            offset = (size_t)(y + 2) * (size_t)width + (size_t)x;
            diffuse_varerr_apply_direct(data, depth, offset, term_d2);
        }
    } else {
        if (x - 1 >= 0) {
            offset = (size_t)y * (size_t)width + (size_t)(x - 1);
            diffuse_varerr_apply_direct(data, depth, offset, term_r);
        }
        if (x - 2 >= 0) {
            offset = (size_t)y * (size_t)width + (size_t)(x - 2);
            diffuse_varerr_apply_direct(data, depth, offset, term_r2);
        }
        if (y + 1 < height && x + 1 < width) {
            offset = (size_t)(y + 1) * (size_t)width;
            offset += (size_t)(x + 1);
            diffuse_varerr_apply_direct(data, depth, offset, term_dl);
        }
        if (y + 1 < height) {
            offset = (size_t)(y + 1) * (size_t)width + (size_t)x;
            diffuse_varerr_apply_direct(data, depth, offset, term_d);
        }
        if (y + 1 < height && x - 1 >= 0) {
            offset = (size_t)(y + 1) * (size_t)width;
            offset += (size_t)(x - 1);
            diffuse_varerr_apply_direct(data, depth, offset, term_dr);
        }
        if (y + 2 < height) {
            offset = (size_t)(y + 2) * (size_t)width + (size_t)x;
            diffuse_varerr_apply_direct(data, depth, offset, term_d2);
        }
    }
}

/*
 * Diffuse the error from a pixel that 6delta leaves unchanged.  The retained
 * RGB value is what the terminal will display, so it replaces the palette
 * entry as the LSO2 error target.  SAMPLE_SCALED preserves the sample before
 * any channel updates mutate the working buffer.
 */
static void
diffuse_lso2_6delta_error(unsigned char *data,
                          int width,
                          int height,
                          int x,
                          int y,
                          int depth,
                          int32_t const *sample_scaled,
                          unsigned char const *source_pixel,
                          unsigned char const *retained_pixel,
                          int direction,
                          sixel_lso2_terms_8bit_t terms)
{
    int32_t target_scaled;
    int32_t error_scaled;
    int diff;
    int n;

    if (data == NULL || sample_scaled == NULL || source_pixel == NULL ||
        retained_pixel == NULL) {
        return;
    }
    for (n = 0; n < depth; ++n) {
        diff = (int)source_pixel[n] - (int)retained_pixel[n];
        if (diff < 0) {
            diff = -diff;
        }
        if (diff > 255) {
            diff = 255;
        }
        target_scaled = (int32_t)retained_pixel[n] << VARERR_SCALE_SHIFT;
        error_scaled = sample_scaled[n] - target_scaled;
        diffuse_lso2(data + n,
                     width,
                     height,
                     x,
                     y,
                     depth,
                     error_scaled,
                     diff,
                     direction,
                     terms);
    }
}

/* Taps of every signed byte residual, offset by 255. */
typedef int32_t sixel_lso2_signed_terms_t[511][6];

static void
lso2_cost_prepare_terms(sixel_lso2_signed_terms_t signed_terms)
{
    sixel_lso2_terms_8bit_t terms;
    int index;
    int tap;

    /* PCC needs an explicit row pointer for this array typedef. */
    lso2_prepare_terms_8bit((int32_t (*)[6])terms);
    for (index = 0; index < 256; ++index) {
        for (tap = 0; tap < 6; ++tap) {
            signed_terms[255 + index][tap] = terms[index][tap];
            signed_terms[255 - index][tap] = -terms[index][tap];
        }
    }
}

/* The byte-weighted selection of dither-cost.h with this kernel's
 * coefficients, which depend on the size of each residual. */
static SIXELSTATUS
sixel_dither_apply_lso2_cost_8bit(
    sixel_dither_policy_effective_t const *request,
    sixel_dither_policy_lso2_context_t *context)
{
    sixel_lso2_signed_terms_t terms;
    sixel_dither_cost_t cost;
    sixel_dither_t *dither;
    int32_t const *term;
    int32_t *carry[3];          /* residuals for this and two later rows */
    int32_t *storage;
    int32_t *current;
    int32_t *below;
    int32_t *second;
    int32_t ahead[3];           /* carry for the next pixel */
    int32_t ahead2[3];          /* and for the one after it */
    int32_t under[3];           /* row below: this column so far */
    int32_t under2[3];          /* and the next column */
    int32_t value;
    unsigned char const *source;
    unsigned char const *target;
    unsigned char sample[3];
    sixel_index_t *result;
    size_t width;
    size_t stride;
    int y;
    int absolute_y;
    int x;
    int start;
    int end;
    int step;
    int direction;
    int choice;
    int record;
    int diffuse;
    int n;
    SIXELSTATUS status;

    status = sixel_dither_cost_init(&cost, request);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    dither = request->dither;
    width = (size_t)context->width;
    /* Each residual row has one spare pixel on both sides. */
    stride = (width + 2u) * 3u;
    storage = (int32_t *)sixel_allocator_calloc(dither->allocator,
        stride * 3u, sizeof(int32_t));
    if (storage == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    for (n = 0; n < 3; ++n) {
        carry[n] = storage + stride * (size_t)n + 3u;
    }
    lso2_cost_prepare_terms((int32_t (*)[6])terms);
    diffuse = sixel_dither_pipeline_6delta_error_mode(dither)
        == SIXEL_6DELTA_ERROR_DIFFUSE;
    for (y = 0; y < context->height; ++y) {
        absolute_y = context->band_origin + y;
        record = absolute_y >= context->output_start;
        result = context->result + (size_t)y * width;
        sixel_dither_scanline_params_varcoeff_8bit(
            context->method_for_scan == SIXEL_SCAN_SERPENTINE, absolute_y,
            context->width, &start, &end, &step, &direction);
        sixel_dither_cost_begin_row(&cost, absolute_y, step, record);
        current = carry[y % 3];
        below = carry[(y + 1) % 3];
        second = carry[(y + 2) % 3];
        memset(ahead, 0, sizeof(ahead));
        memset(ahead2, 0, sizeof(ahead2));
        memset(under, 0, sizeof(under));
        memset(under2, 0, sizeof(under2));
        for (x = start; x != end; x += step) {
            source = context->pixels + ((size_t)y * width + (size_t)x) * 3u;
            for (n = 0; n < 3; ++n) {
                /* Residual taps sum to at most 255 << 12 per source pixel
                 * and six pixels reach each target, so int32_t suffices. */
                value = source[n] + ((current[x * 3 + n] + ahead[n]
                    + VARERR_ROUND) >> VARERR_SCALE_SHIFT);
                sample[n] = (unsigned char)(value < 0 ? 0
                    : value > 255 ? 255 : value);
            }
            target = sample;
            if (absolute_y >= 0 && context->transparent_mask != NULL &&
                    cost.absolute_index + (size_t)x <
                        context->transparent_mask_size &&
                    context->transparent_mask[cost.absolute_index
                        + (size_t)x] != 0u) {
                if (record) {
                    result[x] = (sixel_index_t)context->transparent_keycolor;
                }
            } else {
                choice = sixel_dither_cost_select(&cost, sample, x, &target);
                if (choice < -1) {
                    status = SIXEL_BAD_INPUT;
                    goto end;
                }
                if (choice >= 0) {
                    target = context->palette + (size_t)choice * 3u;
                } else if (!diffuse) {
                    target = sample;
                }
                if (record) {
                    result[x] = (sixel_index_t)(choice >= 0
                        ? choice : dither->pipeline_accumulation_keycolor);
                }
            }
            /* Slide the residual window instead of updating six pixels in
             * memory. SECOND receives only this row's tap, so assign it. */
            for (n = 0; n < 3; ++n) {
                term = terms[255 + (int)sample[n] - (int)target[n]];
                ahead[n] = ahead2[n] + term[0];
                ahead2[n] = term[1];
                below[(x - step) * 3 + n] += under[n] + term[2];
                under[n] = under2[n] + term[3];
                under2[n] = term[4];
                second[x * 3 + n] = term[5];
            }
        }
        for (n = 0; n < 3; ++n) {
            below[(end - step) * 3 + n] += under[n];
        }
        /* The spare pixels collected taps outside the image. */
        memset(below - 3, 0, 3u * sizeof(*below));
        memset(below + width * 3u, 0, 3u * sizeof(*below));
        if (record) {
            sixel_dither_pipeline_row_notify(dither, absolute_y);
        }
    }
    status = SIXEL_OK;

end:
    if (storage != NULL) {
        sixel_allocator_free(dither->allocator, storage);
    }
    sixel_dither_cost_free(&cost);
    return status;
}

static SIXELSTATUS
sixel_dither_apply_lso2_8bit(sixel_dither_t *dither,
                             sixel_dither_policy_lso2_context_t *context
                             )
{
    sixel_lso2_terms_8bit_t terms;
    int lookup_hint;
    SIXELSTATUS status;
    unsigned char *data;
    unsigned char *palette;
    unsigned char *source_pixel;
    unsigned char palette_value;
    /* Initialize once so both diffusion paths start with defined storage.
     * Each pixel then overwrites its active channels before lookup. */
    int32_t sample_scaled[SIXEL_MAX_CHANNELS] = { 0 };
    int32_t target_scaled;
    int32_t error_scaled;
    int serpentine;
    int method_for_scan;
    int y;
    int absolute_y;
    int start;
    int end;
    int step;
    int direction;
    int x;
    int pos;
    size_t base;
    int depth;
    int n;
    int color_index;
    int output_index;
    int diff;
    int table_index;
    unsigned char const *transparent_mask;
    size_t transparent_mask_size;
    int transparent_keycolor;
    int use_transparent_fence;
    int is_transparent;
    size_t absolute_index;
    unsigned char const *accumulation_pixel;
    int accumulation_keycolor;
    int is_6delta_keep;
    int record_result;
    int diffuse_6delta_error;

    if (dither == NULL || context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = SIXEL_BAD_ARGUMENT;
    data = context->pixels;
    palette = context->palette;
    depth = context->depth;
    method_for_scan = context->method_for_scan;
    if (data == NULL || palette == NULL || context->result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (context->lookup_policy == NULL || context->lookup_policy->vtbl == NULL
            || context->lookup_policy->vtbl->map_pixel == NULL
            || context->lookup_policy->vtbl->map_pixel_hint == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (depth <= 0 || depth > SIXEL_MAX_CHANNELS) {
        return SIXEL_BAD_ARGUMENT;
    }

    transparent_mask = NULL;
    transparent_mask_size = 0u;
    transparent_keycolor = (-1);
    use_transparent_fence = 0;
    accumulation_pixel = NULL;
    accumulation_keycolor = (-1);
    is_6delta_keep = 0;
    record_result = 0;
    diffuse_6delta_error =
        sixel_dither_pipeline_6delta_error_mode(dither)
        == SIXEL_6DELTA_ERROR_DIFFUSE ? 1 : 0;
    if (dither != NULL
            && dither->pipeline_transparent_mask != NULL
            && dither->pipeline_transparent_keycolor >= 0
            && dither->pipeline_transparent_keycolor < SIXEL_PALETTE_MAX) {
        transparent_mask = dither->pipeline_transparent_mask;
        transparent_mask_size = dither->pipeline_transparent_mask_size;
        transparent_keycolor = dither->pipeline_transparent_keycolor;
        use_transparent_fence = 1;
    }

    serpentine = (method_for_scan == SIXEL_SCAN_SERPENTINE);

    /* PCC needs an explicit row pointer for this array typedef. */
    lso2_prepare_terms_8bit((int32_t (*)[6])terms);
    lookup_hint = -1;
    for (y = 0; y < context->height; ++y) {
        absolute_y = context->band_origin + y;
        sixel_dither_scanline_params_varcoeff_8bit(serpentine,
                                     absolute_y,
                                     context->width,
                                     &start,
                                     &end,
                                     &step,
                                     &direction);
        for (x = start; x != end; x += step) {
            pos = y * context->width + x;
            base = (size_t)pos * (size_t)depth;
            is_transparent = 0;
            absolute_index = 0u;
            if (absolute_y >= 0) {
                absolute_index = (size_t)absolute_y
                    * (size_t)context->width + (size_t)x;
            }
            if (use_transparent_fence && absolute_y >= 0) {
                if (absolute_index < transparent_mask_size
                        && transparent_mask[absolute_index] != 0u) {
                    is_transparent = 1;
                }
            }
            if (is_transparent) {
                if (absolute_y >= context->output_start) {
                    context->result[pos] = (sixel_index_t)transparent_keycolor;
                }
                continue;
            }
            for (n = 0; n < depth && n < SIXEL_MAX_CHANNELS; ++n) {
                sample_scaled[n]
                    = (int32_t)data[base + (size_t)n]
                    << VARERR_SCALE_SHIFT;
            }
            source_pixel = data + base;

            record_result = absolute_y >= context->output_start ? 1 : 0;
            is_6delta_keep = 0;
            if (absolute_y >= 0) {
                is_6delta_keep =
                    sixel_dither_pipeline_6delta_try_keep_rgb888(
                        dither,
                        absolute_index,
                        x,
                        absolute_y,
                        source_pixel,
                        record_result,
                        &accumulation_pixel,
                        &accumulation_keycolor);
            }
            if (is_6delta_keep != 0) {
                if (record_result != 0) {
                    context->result[pos] =
                        (sixel_index_t)accumulation_keycolor;
                }
                if (diffuse_6delta_error != 0) {
                    diffuse_lso2_6delta_error(data,
                                             context->width,
                                             context->height,
                                             x,
                                             y,
                                             depth,
                                             sample_scaled,
                                             source_pixel,
                                             accumulation_pixel,
                                             direction,
                                             terms);
                }
                continue;
            }

            color_index = context->lookup_policy->vtbl->map_pixel_hint(
                context->lookup_policy,
                source_pixel,
                lookup_hint);
            lookup_hint = color_index;

            /*
             * Let the displayed color compete with LSO2's palette choice.
             * Keeping wins ties in the local RGB metric and avoids painting.
             * Later diffusion and perceptual quality are separate concerns.
             */
            if (absolute_y >= 0 && depth >= 3) {
                is_6delta_keep =
                    sixel_dither_pipeline_6delta_try_keep_after_lookup(
                        dither,
                        absolute_index,
                        x,
                        absolute_y,
                        source_pixel,
                        palette + (size_t)color_index * (size_t)depth,
                        color_index,
                        record_result,
                        &accumulation_pixel,
                        &accumulation_keycolor);
                if (is_6delta_keep != 0) {
                    if (record_result != 0) {
                        context->result[pos] =
                            (sixel_index_t)accumulation_keycolor;
                    }
                    if (diffuse_6delta_error != 0) {
                        diffuse_lso2_6delta_error(data,
                                                 context->width,
                                                 context->height,
                                                 x,
                                                 y,
                                                 depth,
                                                 sample_scaled,
                                                 source_pixel,
                                                 accumulation_pixel,
                                                 direction,
                                                 terms);
                    }
                    continue;
                }
            }

            output_index = color_index;
            if (absolute_y >= context->output_start) {
                context->result[pos] = (sixel_index_t)output_index;
            }

            for (n = 0; n < depth; ++n) {
                palette_value = palette[color_index * depth + n];
                diff = (int)source_pixel[n] - (int)palette_value;
                if (diff < 0) {
                    diff = -diff;
                }
                if (diff > 255) {
                    diff = 255;
                }
                table_index = diff;
                target_scaled = (int32_t)palette_value
                              << VARERR_SCALE_SHIFT;
                error_scaled = sample_scaled[n] - target_scaled;
                diffuse_lso2(data + n,
                             context->width,
                             context->height,
                             x,
                             y,
                             depth,
                             error_scaled,
                             table_index,
                             direction,
                             terms);
            }
        }

        if (absolute_y >= context->output_start) {
            sixel_dither_pipeline_row_notify(dither, absolute_y);
        }
    }

    status = SIXEL_OK;
    return status;
}

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdlib.h>
#include <string.h>

#if HAVE_MATH_H
# include <math.h>
#endif  /* HAVE_MATH_H */

#include "dither-common-pipeline.h"
#include "pixelformat.h"

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */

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

typedef sixel_dither_policy_object_t sixel_dither_policy_lso2_object_t;

static sixel_dither_policy_lso2_object_t *
sixel_dither_policy_lso2_from_base(sixel_dither_policy_interface_t *policy)
{
    return (sixel_dither_policy_lso2_object_t *)(void *)policy;
}

static sixel_dither_policy_lso2_object_t const *
sixel_dither_policy_lso2_from_base_const(
    sixel_dither_policy_interface_t const *policy)
{
    return (sixel_dither_policy_lso2_object_t const *)(void const *)policy;
}

static void
sixel_dither_policy_lso2_ref(sixel_dither_policy_interface_t *policy)
{
    sixel_dither_policy_lso2_object_t *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_dither_policy_lso2_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1u);
}

static void
sixel_dither_policy_lso2_unref(sixel_dither_policy_interface_t *policy)
{
    sixel_dither_policy_lso2_object_t *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0u;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_dither_policy_lso2_from_base(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1u);
    if (previous == 1u) {
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_dither_policy_lso2_prepare(
    sixel_dither_policy_interface_t *policy,
    sixel_dither_policy_prepare_request_t const *request)
{
    sixel_dither_policy_lso2_object_t *object;

    object = NULL;
    if (policy == NULL || request == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_dither_policy_lso2_from_base(policy);
    object->method_for_scan = request->method_for_scan;
    object->pixelformat = request->pixelformat;
    object->options = request->options;
    object->options.method_for_diffuse = SIXEL_DIFFUSE_LSO2;
    object->prepared = 1;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_dither_policy_lso2_make_effective_request(
    sixel_dither_policy_interface_t const *policy,
    sixel_dither_policy_apply_request_t const *request,
    sixel_dither_policy_effective_t *effective)
{
    sixel_dither_policy_lso2_object_t const *object;

    object = NULL;
    if (policy == NULL || request == NULL || effective == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_dither_policy_lso2_from_base_const(policy);
    return sixel_dither_policy_bind(object, request, effective);
}

static SIXELSTATUS
sixel_dither_policy_lso2_build_context(
    sixel_dither_policy_effective_t const *request,
    sixel_dither_policy_lso2_context_t *context)
{
    sixel_dither_t *dither;

    dither = NULL;

    if (request == NULL || context == NULL || request->lookup_policy == NULL
            || request->lookup_policy->vtbl == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    memset(context, 0, sizeof(*context));
    context->result = request->result;
    context->width = request->width;
    context->height = request->height;
    context->band_origin = request->band_origin;
    context->output_start = request->output_start;
    context->depth = request->depth;
    context->palette = request->palette;
    context->lookup_policy = request->lookup_policy;
    context->pixels = request->data;
    context->pixelformat = request->pixelformat;
    context->method_for_scan = request->method_for_scan;

    if (request->lookup_policy->vtbl->map_pixel == NULL
            || request->lookup_policy->vtbl->map_pixel_hint == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_map_pixels: lookup policy is not prepared.");
        return SIXEL_BAD_ARGUMENT;
    }

    dither = request->dither;

    if (dither != NULL
            && dither->pipeline_transparent_mask != NULL
            && dither->pipeline_transparent_keycolor >= 0
            && dither->pipeline_transparent_keycolor < SIXEL_PALETTE_MAX) {
        context->transparent_mask = dither->pipeline_transparent_mask;
        context->transparent_mask_size = dither->pipeline_transparent_mask_size;
        context->transparent_keycolor = dither->pipeline_transparent_keycolor;
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_dither_policy_lso2_apply_8bit(
    sixel_dither_policy_interface_t *policy,
    sixel_dither_policy_apply_request_t const *request)
{
    SIXELSTATUS status;
    sixel_dither_policy_effective_t effective;
    sixel_dither_policy_lso2_context_t context;

    status = SIXEL_FALSE;
    memset(&effective, 0, sizeof(effective));

    status = sixel_dither_policy_lso2_make_effective_request(policy,
                                                             request,
                                                             &effective);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    status = sixel_dither_policy_lso2_build_context(&effective,
                                                    &context);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (sixel_dither_cost_active(&effective)) {
        return sixel_dither_apply_lso2_cost_8bit(&effective, &context);
    }

    return sixel_dither_apply_lso2_8bit(
        effective.dither,
        &context);
}

static sixel_dither_policy_supports_parallel_result_t
sixel_dither_policy_lso2_supports_parallel_bands(
    sixel_dither_policy_interface_t const *policy)
{
    (void)policy;
    return 1;
}

static sixel_dither_policy_vtbl_t const
    g_sixel_dither_policy_lso2_8bit_vtbl = {
    sixel_dither_policy_lso2_ref,
    sixel_dither_policy_lso2_unref,
    sixel_dither_policy_lso2_prepare,
    sixel_dither_policy_get_configuration,
    sixel_dither_policy_lso2_apply_8bit,
    sixel_dither_policy_lso2_supports_parallel_bands
};

#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_dither_policy_lso2_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_dither_policy_lso2_object_t *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_dither_policy_lso2_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }

    object->base.vtbl = &g_sixel_dither_policy_lso2_8bit_vtbl;
    object->ref = 1u;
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
