/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_KMEANS_VULKAN_FLOAT32_STAGED_H
#define LIBSIXEL_PALETTE_KMEANS_VULKAN_FLOAT32_STAGED_H
#include "palette-kmeans-metal-float32-refine.h"

SIXEL_INTERNAL_API int
sixel_vk_staged_enabled(void);

SIXEL_INTERNAL_API int
sixel_vk_sort_projections(sixel_kmeans_projection_entry_t *entries,
    unsigned int count, sixel_allocator_t *allocator);

SIXEL_INTERNAL_API void
sixel_vk_score_hints(sixel_kmeans_refine_request_t const *r,
    unsigned int *hints);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_vk_kmeans_bins(sixel_palette_bin_histogram_t *histogram,
    double const *samples, float const *raster, unsigned char const *mask,
    size_t count, sixel_filter_binning_config_t const *config,
    sixel_palette_bin_range_t const *range, int soft,
    sixel_allocator_t *allocator);
#endif
