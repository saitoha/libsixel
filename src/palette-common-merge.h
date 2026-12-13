/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

/*
 * Shared helpers for the palette final-merge pipeline.  The orchestrator and
 * the quantizer implementations rely on this module to decode runtime
 * configuration, execute Ward refinement, and expose the oversplit heuristics.
 * Keeping the declarations here prevents palette.h from growing
 * k-means/Heckbert specific details while still making the services available
 * across the translation units.
*/

#ifndef LIBSIXEL_PALETTE_COMMON_MERGE_H
#define LIBSIXEL_PALETTE_COMMON_MERGE_H

#include <stdint.h>
#include "palette.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Read or publish a scalar default under the shared environment lock.
 * A publish also returns the winning value if another caller got there
 * first. On lock failure, leave caller-local storage unchanged. */
SIXEL_INTERNAL_API int
sixel_palette_option_cache(int *loaded, void *cached, void *value,
                           size_t size, int publish);

SIXEL_INTERNAL_API void
sixel_final_merge_load_env(void);

SIXEL_INTERNAL_API void
sixel_set_final_merge_target_factor_override(int enabled,
                                             double factor);

SIXEL_INTERNAL_API void
sixel_set_final_merge_lloyd_iterations_override(int enabled,
                                                unsigned int iterations);

void
sixel_set_final_merge_channel_factor_override(int enabled,
                                              double factor);

void
sixel_set_kmeans_iter_max_override(int enabled,
                                   unsigned int iter_max);

SIXEL_INTERNAL_API unsigned int
sixel_final_merge_lloyd_iterations(int merge_mode);

SIXEL_INTERNAL_API unsigned int
sixel_final_merge_target(unsigned int reqcolors, int final_merge_mode);

SIXEL_INTERNAL_API int
sixel_resolve_final_merge_mode(int final_merge_mode);

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
/* Byte palettes have at most 256 entries and oversplit by at most 3. */
#define SIXEL_WARD_MAX_CLUSTERS (3u * SIXEL_PALETTE_MAX)
typedef struct sixel_ward_pair {
    uint16_t kept, removed;
} sixel_ward_pair_t;

/* Capability checks distinguish unsupported hardware from setup errors. */
typedef enum sixel_ward_gpu_status {
    SIXEL_WARD_GPU_ERROR = -1,
    SIXEL_WARD_GPU_UNSUPPORTED,
    SIXEL_WARD_GPU_READY
} sixel_ward_gpu_status_t;

#if defined(HAVE_METAL)
/* The shader reserves one partial minimum per group down to eight lanes. */
static inline unsigned int
sixel_ward_metal_merge_lanes(unsigned int count, unsigned int width,
                            unsigned int limit)
{
    unsigned int lanes;

    if (width < 8u || width > limit)
        return 0;
    /* Align to the largest supported width to keep the final group full,
     * even if the shader and pipeline report different widths. */
    lanes = ((count + 31u) / 32u) * 32u;
    return lanes <= limit ? lanes : 0u;
}

SIXEL_INTERNAL_API sixel_ward_gpu_status_t
sixel_ward_metal_check(unsigned int count);

SIXEL_INTERNAL_API int
sixel_ward_metal_is_ready(void);

SIXEL_INTERNAL_API int
sixel_ward_metal_pairs(float const *input, unsigned int count,
    unsigned int merges, sixel_ward_pair_t *pairs);
#else
SIXEL_INTERNAL_API sixel_ward_gpu_status_t
sixel_ward_vulkan_check(unsigned int count);

SIXEL_INTERNAL_API int
sixel_ward_vulkan_is_ready(unsigned int count);

SIXEL_INTERNAL_API int
sixel_ward_vulkan_pairs(float const *input, unsigned int count,
    unsigned int merges, sixel_ward_pair_t *pairs);
#endif
#endif

/* Optional representative statistics follow Ward membership without affecting
 * its centroid objective. Each source tuple is one distinct histogram color. */
typedef struct sixel_palette_rep_stats {
    unsigned int colors;
    double sums[4];
    double min[4];
    double max[4];
} sixel_palette_rep_stats_t;

SIXEL_INTERNAL_API int
sixel_palette_merge_representatives(unsigned long *weights,
                                    double *sums,
                                    unsigned int depth,
                                    int gpu_policy,
                                    int cluster_count,
                                    int target,
                                    int final_merge_mode,
                                    int use_reversible,
                                    int pixelformat,
                                    int preserve_extended,
                                    sixel_palette_rep_stats_t *stats,
                                    sixel_allocator_t *allocator);

/* Nominal byte-scaled double coordinates may remain out of range when
 * preserve_extended is set. Returns -1 on workspace allocation failure in
 * that mode; callers must report failure rather than truncate the palette. */
SIXEL_INTERNAL_API int
sixel_palette_apply_merge(unsigned long *weights,
                          double *sums,
                          unsigned int depth,
                          int cluster_count,
                          int target,
                          int final_merge_mode,
                          int use_reversible,
                          int pixelformat,
                          int preserve_extended,
                          sixel_allocator_t *allocator);

/* Same reduction with finite nonnegative double populations. Positive
 * fractions, including results below one, are retained without rounding;
 * zero marks an inactive cluster. Input sums use the supplied populations. */
SIXEL_INTERNAL_API int
sixel_palette_merge_weighted(double *populations,
                             double *sums,
                             unsigned int depth,
                             int gpu_policy,
                             int cluster_count,
                             int target,
                             int final_merge_mode,
                             int use_reversible,
                             int pixelformat,
                             int preserve_extended,
                             sixel_allocator_t *allocator);

#ifdef __cplusplus
}
#endif

#endif /* LIBSIXEL_PALETTE_COMMON_MERGE_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
