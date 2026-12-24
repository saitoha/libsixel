/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_KMEANS_METAL_FLOAT32_REFINE_H
#define LIBSIXEL_PALETTE_KMEANS_METAL_FLOAT32_REFINE_H
#include <sixel.h>
#include <6cells.h>
#include "palette-bin-histogram.h"
#include "filter-binning.h"

SIXEL_INTERNAL_API int
sixel_kmeans_metal_staged_enabled(void);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_kmeans_metal_refine_hints(sixel_kmeans_refine_request_t const *request,
    unsigned int *iterations, unsigned int *hints);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_kmeans_metal_hard_bins(sixel_palette_bin_histogram_t *histogram,
    double const *samples, size_t count,
    sixel_palette_bin_range_t const *range);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_kmeans_metal_soft_bins(sixel_palette_bin_histogram_t *histogram,
    void const *samples, size_t count, int input_is_float32);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_kmeans_metal_masked_soft_bins(sixel_palette_bin_histogram_t *histogram,
    float const *samples, unsigned char const *mask, size_t extent,
    size_t visible_count);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_kmeans_metal_icc_soft_bins(sixel_palette_bin_histogram_t *histogram,
    float const *samples, unsigned char const *mask, size_t extent,
    sixel_filter_binning_config_t const *config, sixel_allocator_t *allocator);

typedef struct sixel_kmeans_projection_entry {
    double projection;
    double weight;
    unsigned int index;
} sixel_kmeans_projection_entry_t;

SIXEL_INTERNAL_API int
sixel_kmeans_metal_sort_projections(sixel_kmeans_projection_entry_t *entries,
    double const *weights, unsigned int count);

/* Metal refines weighted k-means centers in FP32. */
/* @classid quant/kmeans.metal.float32 if HAVE_METAL */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_kmeans_metal_float32_refine_new(sixel_allocator_t *allocator,
    void **object);
#endif
