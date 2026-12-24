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

#ifndef LIBSIXEL_FILTER_BINNING_H
#define LIBSIXEL_FILTER_BINNING_H

#include <sixel.h>

#include "filter.h"
#include "palette-plan.h"

typedef enum sixel_filter_binning_output_order {
    SIXEL_FILTER_BINNING_OUTPUT_NATIVE = 0,
    SIXEL_FILTER_BINNING_OUTPUT_BIN_KEY_ASCENDING
} sixel_filter_binning_output_order_t;

/* Binning publishes byte buckets in first-seen order and preserves native
 * float values. The solver may reorder the table while splitting boxes.
 * The caller owns the table and releases it with its allocator. */
enum { SIXEL_HECKBERT_MAX_CHANNELS = 4 };

typedef struct sixel_heckbert_tuple {
    unsigned int value;
    double components[1];
} sixel_heckbert_tuple_t;

typedef struct sixel_heckbert_histogram {
    unsigned int size;
    sixel_heckbert_tuple_t **table;
    int preserve_extended;
} sixel_heckbert_histogram_t;

typedef struct sixel_heckbert_binning_request {
    unsigned char const *data;
    unsigned int length, depth, pixel_stride;
    int pixelformat, reversible, lut_policy;
    unsigned int requested_colors;
    sixel_sample_statistics_t *statistics;
} sixel_heckbert_binning_request_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_heckbert_alloc_table(sixel_heckbert_tuple_t ***result, unsigned int depth,
    unsigned int size, sixel_allocator_t *allocator);

struct sixel_filter_sample_grid;

/* A resident backend records binning into its already-open command buffer.
 * The grid and backend context are borrowed for the filter run. */
typedef SIXELSTATUS (*sixel_filter_binning_record_fn)(void *context,
    struct sixel_filter_sample_grid const *grid);

typedef struct sixel_filter_binning_config {
    sixel_palette_icc_samples_t const *icc_samples;
    sixel_palette_binning_state_t *binning;
    int input_is_float32;
    double scale[3];
    double offset[3];
    int adaptive_range;
    int metal_uniform;
    /* Nonzero when the borrowed raster contains a separate omission mask. */
    size_t visible_sample_count;
    unsigned int requested_colors;
    int quantize_model;
    sixel_filter_binning_output_order_t output_order;
    /* Heckbert owns a distinct tuple representation. Use this pair in
     * place of the generic binning state and weighted point set. */
    sixel_heckbert_binning_request_t const *heckbert;
    sixel_heckbert_histogram_t *heckbert_output;
    struct sixel_filter_sample_grid const *grid_input;
    sixel_filter_binning_record_fn record;
    void *record_context;
} sixel_filter_binning_config_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_binning_init(
    sixel_filter_t *filter,
    sixel_filter_binning_config_t const *config);

#endif /* LIBSIXEL_FILTER_BINNING_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
