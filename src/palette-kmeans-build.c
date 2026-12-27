/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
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
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/*
 * K-means sample preprocessing, iteration orchestration, and palette export.
 * Assignment kernels and bound math live in palette-kmeans-assign.c.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "threading.h"

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#if HAVE_LIMITS_H
# include <limits.h>
#endif
#if HAVE_MATH_H
# include <math.h>
#endif
#if HAVE_FLOAT_H
# include <float.h>
#endif

#include "allocator.h"
#include "compat_stub.h"
#include "filter-binning.h"
#include "palette-sample.h"
#include "filter-factory-binning.h"
#include "filter.h"
#include "sample-stream.h"
#include "timeline-logger.h"
#include "palette-bin-histogram.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "palette-kmeans.h"
#include "palette-kmeans-assign.h"
#include "palette-kmeans-build.h"
#include "palette-kmeans-refine.h"
#include "palette-kmeans-metal-float32-refine.h"
#include "palette-kmeans-vulkan-float32-staged.h"
#include "options.h"
#include "palette-plan.h"
#include "palette-private.h"
#include "pixelformat.h"
#include "status.h"
#include "timer.h"
#include "weighted-point-set.h"

static char const *
sixel_kmeans_build_init_type_to_string(sixel_kmeans_init_type init_type)
{
    switch (init_type) {
    case SIXEL_PALETTE_KMEANS_INIT_AUTO:
        return "auto";
    case SIXEL_PALETTE_KMEANS_INIT_NONE:
        return "none";
    case SIXEL_PALETTE_KMEANS_INIT_PCA:
        return "pca";
    default:
        return "auto";
    }
}

static char const *
sixel_kmeans_build_prune_policy_to_string(sixel_kmeans_prune_policy policy)
{
    switch (policy) {
    case SIXEL_PALETTE_KMEANS_PRUNE_AUTO:
        return "auto";
    case SIXEL_PALETTE_KMEANS_PRUNE_NONE:
        return "none";
    case SIXEL_PALETTE_KMEANS_PRUNE_HAMERLY:
        return "hamerly";
    case SIXEL_PALETTE_KMEANS_PRUNE_ELKAN:
        return "elkan";
    case SIXEL_PALETTE_KMEANS_PRUNE_YINYANG:
        return "yinyang";
    case SIXEL_PALETTE_KMEANS_PRUNE_AABB:
        return "aabb";
    default:
        return "auto";
    }
}

static int
sixel_kmeans_float32_alpha_visible(double alpha)
{
#if HAVE_MATH_H
    if (!isfinite(alpha)) {
        return 0;
    }
#endif

    return alpha > 0.0;
}

/*
 * Tighten Elkan/Yinyang bounds after centre movement.  Keeping this in the
 * build translation unit helps pcc avoid a large monolithic assign module
 * while preserving the exact update semantics.
 */
static void
sixel_kmeans_update_yinyang_bounds(unsigned int sample_count,
                                   unsigned int k,
                                   unsigned int group_count,
                                   unsigned int const *membership,
                                   unsigned int const *center_groups,
                                   double const *weights,
                                   double *upper_bounds,
                                   double *lower_bounds,
                                   double *lower_matrix,
                                   double *group_lower_bounds,
                                   double const *center_shift,
                                   double *group_shift)
{
    unsigned int sample_index;
    unsigned int center_index;
    unsigned int best_index;
    unsigned int group_index;
    size_t matrix_base;
    size_t group_base;
    double sample_weight;
    double upper;
    double lower;
    double bound;

    sample_index = 0u;
    center_index = 0u;
    best_index = 0u;
    group_index = 0u;
    matrix_base = 0u;
    group_base = 0u;
    sample_weight = 0.0;
    upper = 0.0;
    lower = 0.0;
    bound = 0.0;
    if (membership == NULL || center_groups == NULL
            || upper_bounds == NULL || lower_bounds == NULL
            || lower_matrix == NULL || group_lower_bounds == NULL
            || center_shift == NULL || group_shift == NULL
            || k == 0u || group_count == 0u) {
        return;
    }
    for (group_index = 0u; group_index < group_count; ++group_index) {
        group_shift[group_index] = 0.0;
    }
    for (center_index = 0u; center_index < k; ++center_index) {
        group_index = center_groups[center_index];
        if (group_index >= group_count) {
            continue;
        }
        if (center_shift[center_index] > group_shift[group_index]) {
            group_shift[group_index] = center_shift[center_index];
        }
    }
    for (sample_index = 0u; sample_index < sample_count; ++sample_index) {
        sample_weight = 1.0;
        if (weights != NULL) {
            sample_weight = weights[sample_index];
        }
        matrix_base = (size_t)sample_index * (size_t)k;
        group_base = (size_t)sample_index * (size_t)group_count;
        if (sample_weight <= 0.0) {
            upper_bounds[sample_index] = 0.0;
            lower_bounds[sample_index] = 0.0;
            for (center_index = 0u; center_index < k; ++center_index) {
                lower_matrix[matrix_base + center_index] = 0.0;
            }
            for (group_index = 0u; group_index < group_count; ++group_index) {
                group_lower_bounds[group_base + group_index] = 0.0;
            }
            continue;
        }
        best_index = membership[sample_index];
        if (best_index >= k) {
            best_index = 0u;
        }
        upper = upper_bounds[sample_index] + center_shift[best_index];
        upper_bounds[sample_index] = upper;
        lower_matrix[matrix_base + best_index] = upper;

        lower = DBL_MAX;
        for (center_index = 0u; center_index < k; ++center_index) {
            if (center_index == best_index) {
                continue;
            }
            bound = lower_matrix[matrix_base + center_index];
            if (bound > center_shift[center_index]) {
                bound -= center_shift[center_index];
            } else {
                bound = 0.0;
            }
            lower_matrix[matrix_base + center_index] = bound;
            if (bound < lower) {
                lower = bound;
            }
        }
        if (k < 2u || lower == DBL_MAX) {
            lower = upper;
        }
        lower_bounds[sample_index] = lower;
        for (group_index = 0u; group_index < group_count; ++group_index) {
            bound = group_lower_bounds[group_base + group_index];
            if (bound > group_shift[group_index]) {
                bound -= group_shift[group_index];
            } else {
                bound = 0.0;
            }
            group_lower_bounds[group_base + group_index] = bound;
        }
    }
}

double
sixel_kmeans_assign_samples_full_second(double const *centers,
                                        unsigned int k,
                                        double const *samples,
                                        double const *weights,
                                        unsigned int sample_count,
                                        unsigned int *membership,
                                        double *distance_cache,
                                        double *cluster_weights,
                                        double *accum,
                                        double *upper_bounds,
                                        double *lower_bounds)
{
    unsigned int sample_index;
    unsigned int center_index;
    unsigned int channel;
    unsigned int best_index;
    size_t sum_index;
    double objective;
    double sample_weight;
    double distance_sq;
    double best_distance_sq;
    double second_distance_sq;
    double diff;

    sample_index = 0u;
    center_index = 0u;
    channel = 0u;
    best_index = 0u;
    sum_index = 0u;
    objective = 0.0;
    sample_weight = 0.0;
    distance_sq = 0.0;
    best_distance_sq = 0.0;
    second_distance_sq = 0.0;
    diff = 0.0;
    if (centers == NULL || samples == NULL || membership == NULL
            || distance_cache == NULL || cluster_weights == NULL
            || accum == NULL || upper_bounds == NULL
            || lower_bounds == NULL) {
        return 0.0;
    }
    for (center_index = 0u; center_index < k; ++center_index) {
        cluster_weights[center_index] = 0.0;
    }
    for (sum_index = 0u; sum_index < (size_t)k * 3u; ++sum_index) {
        accum[sum_index] = 0.0;
    }
    for (sample_index = 0u; sample_index < sample_count; ++sample_index) {
        sample_weight = 1.0;
        if (weights != NULL) {
            sample_weight = weights[sample_index];
        }
        if (sample_weight <= 0.0) {
            membership[sample_index] = 0u;
            distance_cache[sample_index] = 0.0;
            upper_bounds[sample_index] = 0.0;
            lower_bounds[sample_index] = 0.0;
            continue;
        }
        best_index = membership[sample_index];
        if (best_index >= k) best_index = 0u;
        best_distance_sq = 0.0;
        for (channel = 0u; channel < 3u; ++channel) {
            diff = samples[sample_index * 3u + channel]
                - centers[best_index * 3u + channel];
            best_distance_sq += diff * diff;
        }
        second_distance_sq = DBL_MAX;
        for (center_index = 0u; center_index < k; ++center_index) {
            if (center_index == membership[sample_index]) continue;
            distance_sq = 0.0;
            for (channel = 0u; channel < 3u; ++channel) {
                diff = samples[sample_index * 3u + channel]
                    - centers[center_index * 3u + channel];
                distance_sq += diff * diff;
            }
            if (distance_sq < best_distance_sq) {
                second_distance_sq = best_distance_sq;
                best_distance_sq = distance_sq;
                best_index = center_index;
            } else if (distance_sq < second_distance_sq) {
                second_distance_sq = distance_sq;
            }
        }
        if (k < 2u || second_distance_sq == DBL_MAX) {
            second_distance_sq = best_distance_sq;
        }
        membership[sample_index] = best_index;
        upper_bounds[sample_index] = sqrt(best_distance_sq);
        lower_bounds[sample_index] = sqrt(second_distance_sq);
        distance_cache[sample_index] = best_distance_sq * sample_weight;
        objective += distance_cache[sample_index];
        cluster_weights[best_index] += sample_weight;
        for (channel = 0u; channel < 3u; ++channel) {
            accum[(size_t)best_index * 3u + channel] +=
                samples[sample_index * 3u + channel] * sample_weight;
        }
    }
    return objective;
}

double
sixel_kmeans_assign_samples_hamerly(double const *centers,
                                    unsigned int k,
                                    double const *samples,
                                    double const *weights,
                                    unsigned int sample_count,
                                    unsigned int *membership,
                                    double *distance_cache,
                                    double *cluster_weights,
                                    double *accum,
                                    double *upper_bounds,
                                    double *lower_bounds,
                                    double const *half_center_dist)
{
    unsigned int sample_index;
    unsigned int center_index;
    unsigned int channel;
    unsigned int best_index;
    size_t sum_index;
    double objective;
    double sample_weight;
    double diff;
    double distance_sq;
    double best_distance_sq;
    double second_distance_sq;
    double upper;
    double lower;
    double skip_limit;

    sample_index = 0u;
    center_index = 0u;
    channel = 0u;
    best_index = 0u;
    sum_index = 0u;
    objective = 0.0;
    sample_weight = 0.0;
    diff = 0.0;
    distance_sq = 0.0;
    best_distance_sq = 0.0;
    second_distance_sq = 0.0;
    upper = 0.0;
    lower = 0.0;
    skip_limit = 0.0;
    if (centers == NULL || samples == NULL || membership == NULL
            || distance_cache == NULL || cluster_weights == NULL
            || accum == NULL || upper_bounds == NULL
            || lower_bounds == NULL || half_center_dist == NULL) {
        return 0.0;
    }
    for (center_index = 0u; center_index < k; ++center_index) {
        cluster_weights[center_index] = 0.0;
    }
    for (sum_index = 0u; sum_index < (size_t)k * 3u; ++sum_index) {
        accum[sum_index] = 0.0;
    }
    for (sample_index = 0u; sample_index < sample_count; ++sample_index) {
        sample_weight = 1.0;
        if (weights != NULL) {
            sample_weight = weights[sample_index];
        }
        if (sample_weight <= 0.0) {
            membership[sample_index] = 0u;
            distance_cache[sample_index] = 0.0;
            upper_bounds[sample_index] = 0.0;
            lower_bounds[sample_index] = 0.0;
            continue;
        }
        best_index = membership[sample_index];
        if (best_index >= k) {
            best_index = 0u;
        }
        best_distance_sq = 0.0;
        for (channel = 0u; channel < 3u; ++channel) {
            diff = samples[sample_index * 3u + channel]
                - centers[(size_t)best_index * 3u + channel];
            best_distance_sq += diff * diff;
        }
        upper = sqrt(best_distance_sq);
        upper_bounds[sample_index] = upper;
        lower = lower_bounds[sample_index];
        skip_limit = half_center_dist[best_index];
        if (lower > skip_limit) {
            skip_limit = lower;
        }
        if (upper > skip_limit) {
            second_distance_sq = DBL_MAX;
            for (center_index = 0u; center_index < k; ++center_index) {
                if (center_index == best_index) {
                    continue;
                }
                distance_sq = 0.0;
                for (channel = 0u; channel < 3u; ++channel) {
                    diff = samples[sample_index * 3u + channel]
                        - centers[(size_t)center_index * 3u + channel];
                    distance_sq += diff * diff;
                }
                if (distance_sq < best_distance_sq) {
                    second_distance_sq = best_distance_sq;
                    best_distance_sq = distance_sq;
                    best_index = center_index;
                } else if (distance_sq < second_distance_sq) {
                    second_distance_sq = distance_sq;
                }
            }
            if (k < 2u || second_distance_sq == DBL_MAX) {
                second_distance_sq = best_distance_sq;
            }
            membership[sample_index] = best_index;
            upper_bounds[sample_index] = sqrt(best_distance_sq);
            lower_bounds[sample_index] = sqrt(second_distance_sq);
        }
        distance_cache[sample_index] = best_distance_sq * sample_weight;
        objective += distance_cache[sample_index];
        cluster_weights[best_index] += sample_weight;
        for (channel = 0u; channel < 3u; ++channel) {
            accum[(size_t)best_index * 3u + channel] +=
                samples[sample_index * 3u + channel] * sample_weight;
        }
    }
    return objective;
}

static double
sixel_kmeans_assign_samples_hinted(double const *centers,
                            unsigned int k,
                            double const *samples,
                            double const *weights,
                            unsigned int sample_count,
                            unsigned int *membership,
                            double *distance_cache,
                            double *cluster_weights,
                            double *accum,
                            unsigned int const *hints)
{
    unsigned int sample_index;
    unsigned int center_index;
    unsigned int channel;
    unsigned int best_index;
    unsigned int hint;
    size_t sum_index;
    double objective;
    double sample_weight;
    double distance;
    double best_distance;
    double diff;

    sample_index = 0u;
    center_index = 0u;
    channel = 0u;
    best_index = 0u;
    sum_index = 0u;
    objective = 0.0;
    sample_weight = 1.0;
    distance = 0.0;
    best_distance = 0.0;
    diff = 0.0;
    if (centers == NULL || samples == NULL || distance_cache == NULL
            || cluster_weights == NULL || accum == NULL) {
        return 0.0;
    }
    for (center_index = 0u; center_index < k; ++center_index) {
        cluster_weights[center_index] = 0.0;
    }
    for (sum_index = 0u; sum_index < (size_t)k * 3u; ++sum_index) {
        accum[sum_index] = 0.0;
    }
    for (sample_index = 0u; sample_index < sample_count; ++sample_index) {
        sample_weight = 1.0;
        if (weights != NULL) {
            sample_weight = weights[sample_index];
        }
        if (sample_weight <= 0.0) {
            if (membership != NULL) {
                membership[sample_index] = 0u;
            }
            distance_cache[sample_index] = 0.0;
            continue;
        }

        hint = hints == NULL ? k : hints[sample_index];
        best_index = hint < k ? hint :
            membership == NULL ? 0u : membership[sample_index];
        if (best_index >= k) best_index = 0u;
        best_distance = 0.0;
        for (channel = 0u; channel < 3u; ++channel) {
            diff = samples[sample_index * 3u + channel]
                - centers[best_index * 3u + channel];
            best_distance += diff * diff;
        }
        for (center_index = 0u; hint >= k && center_index < k; ++center_index) {
            distance = 0.0;
            for (channel = 0u; channel < 3u; ++channel) {
                diff = samples[sample_index * 3u + channel]
                    - centers[center_index * 3u + channel];
                distance += diff * diff;
            }
            if (distance < best_distance) {
                best_distance = distance;
                best_index = center_index;
            }
        }
        if (membership != NULL) {
            membership[sample_index] = best_index;
        }
        distance_cache[sample_index] = best_distance * sample_weight;
        objective += distance_cache[sample_index];
        cluster_weights[best_index] += sample_weight;
        for (channel = 0u; channel < 3u; ++channel) {
            accum[(size_t)best_index * 3u + channel] +=
                samples[sample_index * 3u + channel] * sample_weight;
        }
    }

    return objective;
}

double
sixel_kmeans_assign_samples(double const *centers, unsigned int k,
    double const *samples, double const *weights, unsigned int sample_count,
    unsigned int *membership, double *distance_cache, double *cluster_weights,
    double *accum)
{
    return sixel_kmeans_assign_samples_hinted(centers, k, samples, weights,
        sample_count, membership, distance_cache, cluster_weights, accum,
        NULL);
}

/*
 * Probe the input stream to count unique colours up to the requested limit.
 * The helper is used to skip the expensive merge stage when the source image
 * already fits within the desired palette size.  The function only considers
 * opaque pixels to remain consistent with the quantizer sampling logic.
 */
static SIXELSTATUS
sixel_palette_count_unique_within_limit(unsigned char const *data,
                                        unsigned int length,
                                        unsigned int channels,
                                        unsigned int limit,
                                        unsigned int *unique_count,
                                        int *within_limit,
                                        sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    uint32_t *table;
    unsigned int table_size;
    unsigned int mask;
    unsigned int pixel_count;
    unsigned int index;
    unsigned int base;
    unsigned int slot;
    unsigned int unique;
    uint32_t color;
    int limited;

    status = SIXEL_BAD_ARGUMENT;
    table = NULL;
    table_size = 0u;
    mask = 0u;
    pixel_count = 0u;
    index = 0u;
    base = 0u;
    slot = 0u;
    unique = 0u;
    color = 0u;
    limited = 0;

    if (unique_count != NULL) {
        *unique_count = 0u;
    }
    if (within_limit != NULL) {
        *within_limit = 0;
    }
    if (data == NULL || allocator == NULL) {
        return status;
    }
    if (channels != 3u && channels != 4u) {
        return status;
    }
    if (limit == 0u) {
        return status;
    }

    pixel_count = length / channels;
    if (pixel_count == 0u) {
        status = SIXEL_OK;
        if (within_limit != NULL) {
            *within_limit = 1;
        }
        return status;
    }

    table_size = 1u;
    while (table_size < limit * 2u) {
        table_size <<= 1u;
    }
    if (table_size < 8u) {
        table_size = 8u;
    }
    mask = table_size - 1u;

    table = (uint32_t *)sixel_allocator_malloc(
        allocator, (size_t)table_size * sizeof(uint32_t));
    if (table == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    for (index = 0u; index < table_size; ++index) {
        table[index] = 0xffffffffu;
    }

    limited = 1;
    for (index = 0u; index < pixel_count; ++index) {
        base = index * channels;
        if (channels == 4u && data[base + 3u] == 0u) {
            continue;
        }
        color = ((uint32_t)data[base] << 16)
              | ((uint32_t)data[base + 1u] << 8)
              | (uint32_t)data[base + 2u];
        slot = (unsigned int)(
            (uint32_t)((uint64_t)0x9e3779b9u * color) & mask);
        while (table[slot] != 0xffffffffu && table[slot] != color) {
            slot = (slot + 1u) & mask;
        }
        if (table[slot] == color) {
            continue;
        }
        table[slot] = color;
        ++unique;
        if (unique > limit) {
            limited = 0;
            unique = limit + 1u;
            break;
        }
    }

    status = SIXEL_OK;
    if (unique_count != NULL) {
        *unique_count = unique;
    }
    if (within_limit != NULL) {
        *within_limit = limited;
    }

    sixel_allocator_free(allocator, table);
    return status;
}

/* Count the actual retained coordinates, not a clipped byte projection.
 * Slots borrow point indices, so memory depends on K rather than image size.
 * Canonical zero hashing agrees with numeric equality for +0 and -0. */
static SIXELSTATUS
sixel_kmeans_float_unique(double const *points, unsigned int count,
                          unsigned int limit, int *within,
                          sixel_allocator_t *allocator)
{
    unsigned int *table;
    unsigned int size;
    unsigned int row;
    unsigned int slot;
    unsigned int other;
    unsigned int unique;
    unsigned int channel;
    size_t byte;
    uint32_t hash;
    double key[3];
    unsigned char bytes[sizeof(key)];

    if (limit == 0 || limit > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    size = 8;
    while (size < limit * 2u) {
        size *= 2u;
    }
    table = sixel_allocator_calloc(allocator, size, sizeof(*table));
    if (table == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    unique = 0;
    *within = 1;
    for (row = 0; row < count; ++row) {
        for (channel = 0; channel < 3; ++channel) {
            key[channel] = points[(size_t)row * 3u + channel];
            if (key[channel] == 0.0) {
                key[channel] = 0.0;
            }
        }
        /* Copy the complete object representation before byte hashing. */
        memcpy(bytes, key, sizeof(bytes));
        hash = 2166136261u;
        for (byte = 0; byte < sizeof(key); ++byte) {
            hash = (uint32_t)((uint64_t)(hash ^ bytes[byte]) * 16777619u);
        }
        slot = hash & (size - 1u);
        while (table[slot] != 0) {
            other = table[slot] - 1u;
            for (channel = 0; channel < 3; ++channel) {
                if (key[channel] != points[(size_t)other * 3u + channel]) {
                    break;
                }
            }
            if (channel == 3) {
                break;
            }
            slot = (slot + 1u) & (size - 1u);
        }
        if (table[slot] == 0) {
            table[slot] = row + 1u;
            if (++unique > limit) {
                *within = 0;
                break;
            }
        }
    }
    sixel_allocator_free(allocator, table);
    return SIXEL_OK;
}

static double
sixel_palette_kmeans_sum_float_to_byte(double component,
                                       double sample_total,
                                       unsigned int channel,
                                       double const *scale,
                                       double const *offset)
{
    double scaled;

    if (scale == NULL || offset == NULL) {
        return component;
    }
    if (scale[channel] <= 0.0) {
        return 0.0;
    }

    scaled = component * scale[channel];
    scaled += (double)sample_total * offset[channel];
    return scaled;
}

static double
sixel_palette_kmeans_sum_byte_to_float(double component,
                                       double sample_total,
                                       unsigned int channel,
                                       double const *scale,
                                       double const *offset)
{
    double restored;

    if (scale == NULL || offset == NULL) {
        return component;
    }
    if (scale[channel] <= 0.0) {
        return 0.0;
    }

    restored = component - (double)sample_total * offset[channel];
    restored /= scale[channel];
    return restored;
}

static sixel_palette_binning_grid_map_t
sixel_kmeans_binning_grid_from_mapping(sixel_kmeans_mapping_mode mode)
{
    if (mode == SIXEL_PALETTE_KMEANS_MAPPING_SRGB) {
        return SIXEL_PALETTE_BINNING_GRID_SRGB;
    }
    return SIXEL_PALETTE_BINNING_GRID_UNIFORM;
}

/* Keep the source metadata together and the helper below PCC's
 * 17-parameter limit when emitting debug information. */
typedef struct sixel_kmeans_point_source {
    double *samples;
    sixel_sample_stream_t *stream;
    sixel_palette_icc_samples_t const *icc;
    unsigned int sample_count;
} sixel_kmeans_point_source_t;

static SIXELSTATUS
sixel_kmeans_build_point_set(
    sixel_kmeans_point_source_t const *source,
    unsigned int requested_colors,
    int input_is_float32,
    int pixelformat,
    double const scale[3],
    double const offset[3],
    sixel_sample_statistics_t *statistics,
    sixel_palette_binning_state_t *binning_state,
    unsigned int bits_per_axis,
    sixel_kmeans_mapping_mode mapping_mode,
    sixel_kmeans_softdist_mode softdist_mode,
    int gpu_policy,
    sixel_allocator_t *allocator,
    sixel_timeline_logger_t *logger,
    sixel_weighted_point_set_t *output)
{
    SIXELSTATUS status;
    sixel_palette_binning_policy_t requested;
    sixel_palette_binning_policy_t effective;
    sixel_palette_binning_grid_map_t grid_map;
    sixel_palette_binning_kernel_t kernel;
    sixel_palette_binning_backend_t backend;
    sixel_palette_quantizer_capabilities_t capabilities;
    sixel_palette_binning_resolver_input_t resolver_input;
    sixel_palette_binning_selection_t selection;
    sixel_palette_binning_state_t raw_state;
    sixel_palette_binning_state_t local_binning;
    sixel_palette_binning_state_t *binning;
    sixel_weighted_point_set_t raw_points;
    sixel_filter_binning_config_t config;
    sixel_filter_t *filter;
    double *samples;
    sixel_sample_stream_t *stream;
    unsigned int sample_count;
    int colorspace, trace;
    double bin_start;

    samples = source->samples;
    stream = source->stream;
    sample_count = source->sample_count;
    status = SIXEL_FALSE;
    requested = SIXEL_PALETTE_BINNING_AUTO;
    effective = SIXEL_PALETTE_BINNING_AUTO;
    grid_map = SIXEL_PALETTE_BINNING_GRID_NONE;
    kernel = SIXEL_PALETTE_BINNING_KERNEL_NONE;
    backend = SIXEL_PALETTE_BINNING_BACKEND_DIRECT;
    memset(&capabilities, 0, sizeof(capabilities));
    memset(&resolver_input, 0, sizeof(resolver_input));
    memset(&selection, 0, sizeof(selection));
    binning = binning_state;
    sixel_palette_binning_state_init(
        &raw_state,
        SIXEL_PALETTE_BINNING_NONE,
        SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT);
    if (binning == NULL) {
        sixel_palette_binning_state_init(
            &local_binning,
            requested,
            SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT);
        binning = &local_binning;
    } else {
        if (binning->policy.phase !=
                SIXEL_PALETTE_POLICY_UNRESOLVED) {
            return SIXEL_LOGIC_ERROR;
        }
        /* The frame plan owns the policy selected for this build attempt. */
        requested = (sixel_palette_binning_policy_t)
            binning->policy.requested;
    }
    sixel_weighted_point_set_init(&raw_points);
    memset(&config, 0, sizeof(config));
    filter = NULL;
    colorspace = sixel_pixelformat_get_colorspace(pixelformat);
    if ((samples == NULL && stream == NULL) || sample_count == 0u ||
            allocator == NULL ||
            output == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_palette_quantizer_capabilities_get(
        SIXEL_QUANTIZE_MODEL_KMEANS,
        &capabilities);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    resolver_input.requested = requested;
    resolver_input.bits_per_axis = bits_per_axis;
    resolver_input.grid_map =
        sixel_kmeans_binning_grid_from_mapping(mapping_mode);
    resolver_input.kernel = SIXEL_PALETTE_BINNING_KERNEL_TRILINEAR;
    resolver_input.backend =
        SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE;
    resolver_input.source_point_count = sample_count;
    status = sixel_palette_binning_select(&resolver_input,
                                          &capabilities,
                                          &selection);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    effective = selection.effective;
    grid_map = selection.grid_map;
    kernel = selection.kernel;
    backend = selection.backend;
    if (selection.effective == SIXEL_PALETTE_BINNING_SOFT) {
        if (softdist_mode != SIXEL_PALETTE_KMEANS_SOFTDIST_TRILINEAR) {
            status = SIXEL_BAD_ARGUMENT;
            goto cleanup;
        }
    }
    status = sixel_palette_binning_resolve(binning,
                                           effective,
                                           selection.bits_per_axis,
                                           grid_map,
                                           kernel,
                                           backend,
                                           sample_count,
                                           selection.reason);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    if (effective == SIXEL_PALETTE_BINNING_NONE) {
        status = sixel_weighted_point_set_bind_borrowed(
            output,
            samples,
            NULL,
            sample_count,
            sample_count,
            colorspace,
            binning);
        goto cleanup;
    }

    if (stream == NULL) {
        status = sixel_palette_binning_resolve(
            &raw_state, SIXEL_PALETTE_BINNING_NONE, 0u,
            SIXEL_PALETTE_BINNING_GRID_NONE,
            SIXEL_PALETTE_BINNING_KERNEL_NONE,
            SIXEL_PALETTE_BINNING_BACKEND_DIRECT, sample_count,
            SIXEL_PALETTE_RESOLUTION_EXPLICIT);
        if (SIXEL_FAILED(status)) {
            goto cleanup;
        }
        status = sixel_weighted_point_set_bind_borrowed(&raw_points,
            samples, NULL, sample_count, sample_count, colorspace,
            &raw_state);
        if (SIXEL_FAILED(status)) {
            goto cleanup;
        }
        raw_points.statistics = statistics;
        sixel_sample_statistics_ref(statistics);
    }
    config.binning = binning;
    config.icc_samples = source->icc;
    config.adaptive_range = requested == SIXEL_PALETTE_BINNING_AUTO;
#if defined(HAVE_METAL)
    config.gpu_uniform = sixel_kmeans_metal_staged_enabled() &&
        (gpu_policy == SIXEL_GPU_POLICY_OFFLOAD ||
         gpu_policy == SIXEL_GPU_POLICY_FORCE) &&
        sixel_get_kmeans_backend() != SIXEL_PALETTE_KMEANS_BACKEND_CPU;
#elif defined(HAVE_VULKAN)
    config.gpu_uniform = sixel_vk_staged_enabled() &&
        (gpu_policy == SIXEL_GPU_POLICY_OFFLOAD ||
         gpu_policy == SIXEL_GPU_POLICY_FORCE) &&
        sixel_get_kmeans_backend() != SIXEL_PALETTE_KMEANS_BACKEND_CPU;
#else
    (void)gpu_policy;
#endif
    if (stream != NULL && stream->transparency.transparent_mask != NULL)
        config.visible_sample_count = sample_count;
    config.requested_colors = requested_colors;
    config.quantize_model = SIXEL_QUANTIZE_MODEL_KMEANS;
    config.input_is_float32 = input_is_float32;
    memcpy(config.scale, scale, sizeof(config.scale));
    memcpy(config.offset, offset, sizeof(config.offset));
    if (input_is_float32 &&
            (effective == SIXEL_PALETTE_BINNING_HARD ||
             effective == SIXEL_PALETTE_BINNING_SOFT)) {
        /* Keep the solver's nominal scaling untouched. It also defines
         * convergence tolerances and compatibility byte projections. */
        status = sixel_palette_bin_expand_bounds(
            stream == NULL ? (void const *)samples : stream->buffer,
            stream == NULL ? sample_count : (unsigned int)stream->point_count,
            stream != NULL,
            stream == NULL ? NULL : stream->transparency.transparent_mask,
            source->icc, config.scale, config.offset);
        if (SIXEL_FAILED(status)) {
            goto cleanup;
        }
    }
    status = sixel_filter_factory_create_binning(&config, &filter);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }
    if (stream != NULL)
        sixel_filter_bind_sample_input(filter, stream);
    else
        sixel_filter_bind_weighted_input(filter, &raw_points);
    sixel_filter_bind_weighted_output(filter, output, colorspace);
    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    bin_start = trace ? sixel_timer_now() : 0.0;
    status = sixel_filter_run(filter, allocator, logger);
    if (trace)
        fprintf(stderr, "LSXKMBIN1|samples=%u|wall_ms=%.6f|\n",
            sample_count, (sixel_timer_now() - bin_start) * 1000.0);

cleanup:
    sixel_filter_free(filter);
    sixel_weighted_point_set_dispose(&raw_points);
    if (SIXEL_FAILED(status)) {
        sixel_weighted_point_set_dispose(output);
    }
    return status;
}

/*
 * Build a residual histogram from current assignment errors and reposition
 * the weakest cluster to the highest-residual bin centroid.
 */
static SIXELSTATUS
sixel_kmeans_apply_histogram_feedback(
    double *centers,
    unsigned int k,
    double const *samples,
    double const *weights,
    unsigned int sample_count,
    double const *distance_cache,
    double const *cluster_weights,
    int input_is_float32,
    int pixelformat,
    double const *scale,
    double const *offset,
    unsigned int binbits,
    sixel_kmeans_mapping_mode mapping_mode,
    unsigned int feedback_slots,
    int use_reversible,
    sixel_allocator_t *allocator,
    double *delta_out)
{
    SIXELSTATUS status;
    sixel_palette_bin_histogram_t histogram;
    size_t expected_entries;
    unsigned int index;
    unsigned int channel;
    unsigned int weakest_index;
    unsigned int slot_index;
    size_t weakest_base;
    unsigned int slot_budget;
    unsigned char *used_clusters;
    double weakest_weight;
    double sample_weight;
    double residual_weight;
    double bin_scale[3];
    double bin_offset[3];
    double mapped[3];
    double sample[3];
    double snapped_center[3];
    double diff;
    double move_delta;
    sixel_palette_bin_entry_t *entry;
    sixel_palette_bin_entry_t *best_entry;

    status = SIXEL_OK;
    sixel_palette_bin_histogram_clear(&histogram);
    expected_entries = 0u;
    index = 0u;
    channel = 0u;
    weakest_index = 0u;
    slot_index = 0u;
    weakest_base = 0u;
    slot_budget = 0u;
    used_clusters = NULL;
    weakest_weight = 0.0;
    sample_weight = 0.0;
    residual_weight = 0.0;
    mapped[0] = 0.0;
    mapped[1] = 0.0;
    mapped[2] = 0.0;
    sample[0] = 0.0;
    sample[1] = 0.0;
    sample[2] = 0.0;
    snapped_center[0] = 0.0;
    snapped_center[1] = 0.0;
    snapped_center[2] = 0.0;
    diff = 0.0;
    move_delta = 0.0;
    entry = NULL;
    best_entry = NULL;
    if (centers == NULL || samples == NULL || distance_cache == NULL ||
            cluster_weights == NULL || allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (k == 0u || sample_count == 0u) {
        return SIXEL_OK;
    }

    memcpy(bin_scale, scale, sizeof(bin_scale));
    memcpy(bin_offset, offset, sizeof(bin_offset));
    if (input_is_float32) {
        /* Residual bins must distinguish out-of-range samples too. Keep
         * their source moments and the solver's distance scales unchanged. */
        status = sixel_palette_bin_expand_bounds(samples, sample_count, 0,
            NULL, NULL, bin_scale, bin_offset);
        if (SIXEL_FAILED(status)) {
            goto cleanup;
        }
    }

    expected_entries = (size_t)sample_count;
    status = sixel_palette_bin_histogram_init(&histogram,
                                              expected_entries,
                                              binbits,
                                              allocator);
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }

    for (index = 0u; index < sample_count; ++index) {
        sample_weight = 1.0;
        if (weights != NULL) {
            sample_weight = weights[index];
        }
        if (sample_weight <= 0.0) {
            continue;
        }
        residual_weight = distance_cache[index];
        if (residual_weight <= 0.0) {
            continue;
        }
        sample[0] = samples[(size_t)index * 3u + 0u];
        sample[1] = samples[(size_t)index * 3u + 1u];
        sample[2] = samples[(size_t)index * 3u + 2u];
        for (channel = 0u; channel < 3u; ++channel) {
            mapped[channel] = sixel_palette_bin_map_sample_to_unit(
                sample[channel],
                input_is_float32,
                channel,
                bin_scale,
                bin_offset,
                mapping_mode == SIXEL_PALETTE_KMEANS_MAPPING_SRGB
                    ? SIXEL_PALETTE_BINNING_GRID_SRGB
                    : SIXEL_PALETTE_BINNING_GRID_UNIFORM);
        }
        status = sixel_palette_bin_histogram_add_hard(&histogram,
                                                      sample,
                                                      mapped,
                                                      residual_weight,
                                                      allocator);
        if (SIXEL_FAILED(status)) {
            goto cleanup;
        }
    }

    slot_budget = feedback_slots;
    if (slot_budget < 1u) {
        slot_budget = 1u;
    }
    if (slot_budget > k) {
        slot_budget = k;
    }
    used_clusters = (unsigned char *)sixel_allocator_malloc(
        allocator, (size_t)k);
    if (used_clusters == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto cleanup;
    }
    memset(used_clusters, 0, (size_t)k);

    for (slot_index = 0u; slot_index < slot_budget; ++slot_index) {
        weakest_weight = 0.0;
        weakest_index = 0u;
        for (index = 0u; index < k; ++index) {
            if (used_clusters[index] != 0u) {
                continue;
            }
            weakest_weight = cluster_weights[index];
            weakest_index = index;
            break;
        }
        for (; index < k; ++index) {
            if (used_clusters[index] != 0u) {
                continue;
            }
            if (cluster_weights[index] < weakest_weight) {
                weakest_weight = cluster_weights[index];
                weakest_index = index;
            }
        }
        used_clusters[weakest_index] = 1u;

        best_entry = NULL;
        for (index = 0u; index < histogram.capacity; ++index) {
            entry = histogram.entries + index;
            if (entry->weight <= 0.0) {
                continue;
            }
            if (best_entry == NULL || entry->weight > best_entry->weight) {
                best_entry = entry;
            }
        }
        if (best_entry == NULL || best_entry->weight <= 0.0) {
            break;
        }

        for (channel = 0u; channel < 3u; ++channel) {
            snapped_center[channel] = best_entry->sum[channel]
                / best_entry->weight;
        }
        sixel_palette_snap_triple(snapped_center,
                                  use_reversible,
                                  pixelformat,
                                  SIXEL_PALETTE_SNAP_STAGE_QUANTIZER_ITER);

        weakest_base = (size_t)weakest_index * 3u;
        move_delta = 0.0;
        for (channel = 0u; channel < 3u; ++channel) {
            diff = centers[weakest_base + channel] - snapped_center[channel];
            move_delta += diff * diff;
            centers[weakest_base + channel] = snapped_center[channel];
        }
        if (delta_out != NULL) {
            *delta_out += move_delta;
        }
        best_entry->weight = -1.0;
    }

cleanup:
    if (used_clusters != NULL) {
        sixel_allocator_free(allocator, used_clusters);
    }
    sixel_palette_bin_histogram_dispose(&histogram, allocator);

    return status;
}

/*
 * Execute the full k-means clustering routine and return the generated palette
 * as a freshly allocated RGB array.  The implementation mirrors the previous
 * palette.c logic but is reorganised around clearly labelled segments:
 *
 *   - Sample ingestion: consume every pixel provided by the encoder's sampler
 *     so palette generation retains spatial coverage.
 *   - K-means++ seeding: initialise cluster centres in a distance-aware order.
 *   - Lloyd refinement: iterate until convergence or an iteration budget is
 *     reached.
 *   - Optional Ward/HK-means merge: reuse the palette final-merge utilities to
 *     trim excess clusters.
 *   - Palette export: copy the finished centroids into a compact RGB buffer.
 */
typedef struct sixel_palette_kmeans_build_request {
    unsigned char **result;
    float **result_float32;
    unsigned char const *data;
    unsigned int length;
    unsigned int depth;
    unsigned int reqcolors;
    unsigned int *ncolors;
    unsigned int *origcolors;
    int quality_mode;
    int force_palette;
    int use_reversible;
    int final_merge_mode;
    int gpu_policy;
    sixel_sample_statistics_t *statistics;
    sixel_palette_binning_state_t *binning_state;
    sixel_allocator_t *allocator;
    int pixelformat;
    int treat_input_as_float32;
    unsigned char const *construction_mask;
    sixel_palette_icc_samples_t const *construction_icc;
    sixel_timeline_logger_t *logger;
    int *job_seq;
    char const *engine_name;
    sixel_palette_telemetry_t *telemetry;
} sixel_palette_kmeans_build_request_t;

/* Rejected requests are observable even when no restart can complete. */
static void
sixel_kmeans_trace_rejection(sixel_kmeans_backend backend,
                              SIXELSTATUS status, char const *reason,
                              unsigned int m, unsigned int k,
                              unsigned int restart, unsigned int limit)
{
    if (sixel_diagnostics_trace_topic_is_enabled("kmeans_backend")) {
        fprintf(stderr,
            "LSXKMEANS1|requested=%s|effective=rejected|iterations=0|"
            "status=0x%04x|reason=%s|M=%u|K=%u|restart=%u|prune=none|"
            "gpu_used=0|speedup=unmeasured|limit=%u|\n",
            backend == SIXEL_PALETTE_KMEANS_BACKEND_AUTO ? "auto" : "gpu",
            (unsigned int)status, reason, m, k, restart, limit);
    }
}

/* Pruning tables belong to CPU iteration, never to GPU admission. Reuse
 * larger tables across restarts and Ward polishing; failed allocations are
 * owned by the caller's ordinary cleanup even before ready becomes true. */
typedef struct sixel_kmeans_bounds {
    int ready;
    double *upper_bounds;
    double *lower_bounds;
    double *half_center_dist;
    double *center_shift;
    double *center_prev;
    double *elkan_lower_bounds;
    double *half_center_matrix;
    unsigned int *yinyang_group_offsets;
    unsigned int *yinyang_center_groups;
    double *yinyang_group_lower_bounds;
    double *yinyang_group_shift;
    unsigned int yinyang_group_count;
} sixel_kmeans_bounds_t;

static SIXELSTATUS
sixel_kmeans_prepare_bounds(sixel_kmeans_bounds_t *bounds,
                             unsigned int work_sample_count,
                             unsigned int k,
                             sixel_kmeans_prune_policy prune_policy,
                             sixel_allocator_t *allocator)
{
    size_t elkan_bound_count;
    size_t yinyang_group_bound_count;
    int hamerly_active;
    int elkan_active;
    int yinyang_active;

    hamerly_active = prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_HAMERLY;
    elkan_active = prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_ELKAN;
    yinyang_active = prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_YINYANG;
    if (!bounds->ready &&
            (hamerly_active || elkan_active || yinyang_active)) {
        bounds->upper_bounds = (double *)sixel_allocator_malloc(
            allocator, (size_t)work_sample_count * sizeof(double));
        bounds->lower_bounds = (double *)sixel_allocator_malloc(
            allocator, (size_t)work_sample_count * sizeof(double));
        bounds->half_center_dist = (double *)sixel_allocator_malloc(
            allocator, (size_t)k * sizeof(double));
        bounds->center_shift = (double *)sixel_allocator_malloc(
            allocator, (size_t)k * sizeof(double));
        bounds->center_prev = (double *)sixel_allocator_malloc(
            allocator, (size_t)k * 3u * sizeof(double));
        if (bounds->upper_bounds == NULL || bounds->lower_bounds == NULL
                || bounds->half_center_dist == NULL
                || bounds->center_shift == NULL
                || bounds->center_prev == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
    }
    if (!bounds->ready && (elkan_active || yinyang_active)) {
        if (work_sample_count > 0u
                && k > 0u
                && (size_t)work_sample_count > SIZE_MAX / (size_t)k) {
            return SIXEL_BAD_ALLOCATION;
        }
        elkan_bound_count = (size_t)work_sample_count * (size_t)k;
        if (elkan_bound_count > SIZE_MAX / sizeof(double)) {
            return SIXEL_BAD_ALLOCATION;
        }
        bounds->elkan_lower_bounds = (double *)sixel_allocator_malloc(
            allocator, elkan_bound_count * sizeof(double));
        bounds->half_center_matrix = (double *)sixel_allocator_malloc(
            allocator,
            (size_t)k * (size_t)k * sizeof(double));
        if (bounds->elkan_lower_bounds == NULL
                || bounds->half_center_matrix == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
    }
    if (!bounds->ready && yinyang_active) {
        bounds->yinyang_group_count = sixel_kmeans_yinyang_group_count(k);
        if (bounds->yinyang_group_count == 0u
                || bounds->yinyang_group_count > k) {
            return SIXEL_BAD_ALLOCATION;
        }
        if ((size_t)work_sample_count > 0u
                && (size_t)bounds->yinyang_group_count > 0u
                && (size_t)work_sample_count
                    > SIZE_MAX / (size_t)bounds->yinyang_group_count) {
            return SIXEL_BAD_ALLOCATION;
        }
        yinyang_group_bound_count =
            (size_t)work_sample_count * (size_t)bounds->yinyang_group_count;
        if (yinyang_group_bound_count > SIZE_MAX / sizeof(double)) {
            return SIXEL_BAD_ALLOCATION;
        }
        bounds->yinyang_group_offsets = (unsigned int *)sixel_allocator_malloc(
            allocator,
            ((size_t)bounds->yinyang_group_count + 1u) * sizeof(unsigned int));
        bounds->yinyang_center_groups = (unsigned int *)sixel_allocator_malloc(
            allocator,
            (size_t)k * sizeof(unsigned int));
        bounds->yinyang_group_lower_bounds = (double *)sixel_allocator_malloc(
            allocator,
            yinyang_group_bound_count * sizeof(double));
        bounds->yinyang_group_shift = (double *)sixel_allocator_malloc(
            allocator,
            (size_t)bounds->yinyang_group_count * sizeof(double));
        if (bounds->yinyang_group_offsets == NULL
                || bounds->yinyang_center_groups == NULL
                || bounds->yinyang_group_lower_bounds == NULL
                || bounds->yinyang_group_shift == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
    }
    if (yinyang_active) {
        bounds->yinyang_group_count = sixel_kmeans_yinyang_group_count(k);
        sixel_kmeans_build_yinyang_groups(k, bounds->yinyang_group_count,
            bounds->yinyang_group_offsets, bounds->yinyang_center_groups);
    }
    bounds->ready = 1;
    return SIXEL_OK;
}

#define SIXEL_KMEANS_DONOR_BLOCK_SIZE 32u
#define SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE 16u
#define SIXEL_KMEANS_DONOR_TILE_CAPACITY 32u
#define SIXEL_KMEANS_DONOR_BLOCK_CAPACITY \
    (SIXEL_KMEANS_DONOR_TILE_CAPACITY * SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE)

typedef struct sixel_kmeans_donor_cache {
    unsigned int blocks[SIXEL_KMEANS_DONOR_BLOCK_CAPACITY];
    unsigned int tiles[SIXEL_KMEANS_DONOR_TILE_CAPACITY];
    /* A fresh assignment invalidates every entry. */
    unsigned int previous;
} sixel_kmeans_donor_cache_t;

static unsigned int
sixel_kmeans_donor_scan(double const *distances,
                       unsigned int begin, unsigned int end)
{
    unsigned int index, best;
    double farthest, distance;

    best = begin;
    farthest = -1.0;
    for (index = begin; index < end; ++index) {
        distance = distances[index];
        if (distance > farthest) {
            best = index;
            farthest = distance;
        }
    }
    return best;
}

static unsigned int
sixel_kmeans_donor_maximum(double const *distances,
                          unsigned int const *candidates, unsigned int count)
{
    unsigned int index, best;
    double farthest, distance;

    best = candidates[0];
    farthest = -1.0;
    for (index = 0u; index < count; ++index) {
        distance = distances[candidates[index]];
        if (distance > farthest) {
            best = candidates[index];
            farthest = distance;
        }
    }
    return best;
}

static unsigned int
sixel_kmeans_find_donor(sixel_kmeans_donor_cache_t *cache,
                       double const *distances, unsigned int points)
{
    unsigned int blocks, tiles, first_block, last_block, block;
    unsigned int first_tile, last_tile, tile, begin, end;

    /* Match the GPU tile layout with bounded stack storage. Very small
     * and larger point sets can use the linear search without a cache. */
    if (points <= SIXEL_KMEANS_DONOR_BLOCK_SIZE ||
            points > SIXEL_KMEANS_DONOR_BLOCK_CAPACITY *
                     SIXEL_KMEANS_DONOR_BLOCK_SIZE) {
        return sixel_kmeans_donor_scan(distances, 0u, points);
    }
    blocks = (points + SIXEL_KMEANS_DONOR_BLOCK_SIZE - 1u) /
        SIXEL_KMEANS_DONOR_BLOCK_SIZE;
    tiles = (blocks + SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE - 1u) /
        SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE;
    first_block = 0u;
    last_block = blocks;
    first_tile = 0u;
    last_tile = tiles;
    if (cache->previous < points) {
        /* Repair sets just the consumed donor's residual to zero. */
        first_block = cache->previous / SIXEL_KMEANS_DONOR_BLOCK_SIZE;
        last_block = first_block + 1u;
        first_tile = first_block / SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE;
        last_tile = first_tile + 1u;
    }
    /* Visit blocks and tiles in increasing order. Strict comparisons
     * preserve the lowest index on ties, including the zero-residual case.
     * Build lazily because many iterations have no empty clusters.
     * Both ranges are nonempty: a fresh cache visits all blocks and tiles,
     * and an incremental update visits the donor's block and tile. */
    block = first_block;
    do {
        begin = block * SIXEL_KMEANS_DONOR_BLOCK_SIZE;
        end = begin + SIXEL_KMEANS_DONOR_BLOCK_SIZE;
        cache->blocks[block] = sixel_kmeans_donor_scan(
            distances, begin, end < points ? end : points);
    } while (++block < last_block);
    tile = first_tile;
    do {
        begin = tile * SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE;
        end = begin + SIXEL_KMEANS_DONOR_BLOCKS_PER_TILE;
        cache->tiles[tile] = sixel_kmeans_donor_maximum(
            distances, cache->blocks + begin,
            (end < blocks ? end : blocks) - begin);
    } while (++tile < last_tile);
    cache->previous = sixel_kmeans_donor_maximum(
        distances, cache->tiles, tiles);
    return cache->previous;
}

static SIXELSTATUS
build_palette_kmeans(sixel_palette_kmeans_build_request_t const *request)
{
    static float const black[3] = {0.0f, 0.0f, 0.0f};
    sixel_frame_transparency_t transparency;
    size_t visible_count;
    sixel_sample_statistics_t *statistics;
    SIXELSTATUS status;
    SIXELSTATUS gpu_status;
    sixel_kmeans_refine_request_t gpu_request;
    unsigned int gpu_iterations;
    int gpu_requested;
    int gpu_required;
    int gpu_completed;
    sixel_kmeans_backend backend;
    char const *gpu_reason;
    char const *selection_reason;
    unsigned char **result;
    float **result_float32;
    unsigned char const *data;
    unsigned int length;
    unsigned int depth;
    unsigned int reqcolors;
    unsigned int *ncolors;
    unsigned int *origcolors;
    int quality_mode;
    int force_palette;
    int use_reversible;
    int final_merge_mode;
    sixel_palette_binning_state_t *binning_state;
    sixel_allocator_t *allocator;
    int pixelformat;
    int treat_input_as_float32;
    sixel_timeline_logger_t *logger;
    int *job_seq;
    char const *engine_name;
    sixel_palette_telemetry_t *telemetry;
    unsigned int channels;
    unsigned int pixel_stride;
    unsigned int pixel_count;
    unsigned int sample_cap;
    unsigned int valid_seen;
    unsigned int sample_count;
    unsigned int work_sample_count;
    unsigned int k;
    unsigned int index;
    unsigned int channel;
    unsigned int center_index;
    unsigned int sample_index;
    unsigned int max_iterations;
    unsigned int iteration;
    unsigned int restart_count;
    unsigned int restart_index;
    unsigned int hamerly_initialized;
    unsigned int elkan_initialized;
    unsigned int refine_hamerly_initialized;
    unsigned int refine_elkan_initialized;
    unsigned int min_iterations;
    unsigned int iter_override;
    unsigned int iter_cap;
    unsigned int polish_iterations;
    unsigned int feedback_slots;
    unsigned int feedback_interval;
    unsigned int best_index;
    unsigned int old_cluster;
    sixel_kmeans_donor_cache_t donor_cache;
    unsigned int farthest_index;
    unsigned int fill;
    unsigned int source;
    unsigned int swap_temp;
    unsigned int base;
    unsigned int binbits;
    double removed_component;
    double sample_weight;
    double old_weight;
    double cluster_weight;
    double farthest_sample_weight;
    unsigned int unique_colors;
    unsigned int *membership;
    unsigned int *best_membership;
    unsigned int *score_hints;
    unsigned int certified;
    unsigned int *order;
    double *samples;
    double *work_samples;
    double *work_weights;
    unsigned char *palette;
    unsigned char *new_palette;
    double *centers;
    double *distance_cache;
    double *best_centers;
    double best_distance;
    double distance;
    double diff;
    double update;
    double delta;
    double center_move_sq;
    double max_center_shift;
    double objective;
    double best_objective;
    double lloyd_threshold;
    double threshold_scale;
    double merge_component;
    double restored_component;
    double float32_channel_scale[3];
    double float32_channel_offset[3];
    double float32_lloyd_scale;
    double snapped_center[3];
    double previous_center[3];
    float *float_palette;
    float *float_palette_new;
    sixel_kmeans_init_type init_type;
    sixel_kmeans_mapping_mode mapping_mode;
    sixel_kmeans_softdist_mode softdist_mode;
    sixel_kmeans_feedback_mode feedback_mode;
    sixel_kmeans_prune_policy prune_policy;
    sixel_kmeans_bounds_t bounds;
    sixel_kmeans_aabb_t *aabb;
    int aabb_prepared;
    int auto_prune;
    double *merge_weights;
    double *cluster_weights;
    double *accum;
    double *channel_sum;
    double *merge_sums;
    size_t farthest_base;
    int apply_merge;
    int resolved_merge;
    int iter_enabled;
    int seed_enabled;
    int hamerly_active;
    int elkan_active;
    int yinyang_active;
    unsigned int overshoot;
    unsigned int refine_iterations;
    int cluster_total;
    int unique_within;
    int input_is_float32;
    float const *fpixels;
    float float_minimum;
    float float_maximum;
    double range;
    SIXELSTATUS unique_status;
    int job_init;
    int job_iteration;
    int job_merge;
    int job_export;
    int override_lock_acquired;
    char log_detail[128];
    double wall_start;
    double restart_start;
    double seeded;
    double solved;
    double scored;
    int trace_kmeans;
    double init_stop;
    double iterate_start;
    double iterate_stop;
    double iteration_wall_start;
    double iteration_wall_stop;
    double merge_start;
    double merge_stop;
    double export_start;
    double export_stop;
    unsigned int lloyd_iterations;
    unsigned int merge_iterations;
    uint32_t seed_value;
    uint32_t restart_seed;
    uint32_t *rng_state_ptr;
    sixel_weighted_point_set_t point_set;
    sixel_sample_stream_t sample_stream;
    sixel_kmeans_point_source_t point_source;

    memset(&bounds, 0, sizeof(bounds));
    status = SIXEL_BAD_ARGUMENT;
    if (request == NULL) {
        return status;
    }
    override_lock_acquired = sixel_kmeans_override_lock_acquire();
    sixel_sample_stream_init(&sample_stream);
    result = request->result;
    result_float32 = request->result_float32;
    data = request->data;
    length = request->length;
    depth = request->depth;
    reqcolors = request->reqcolors;
    ncolors = request->ncolors;
    origcolors = request->origcolors;
    quality_mode = request->quality_mode;
    force_palette = request->force_palette;
    use_reversible = request->use_reversible;
    final_merge_mode = request->final_merge_mode;
    statistics = request->statistics;
    sixel_sample_statistics_ref(statistics);
    binning_state = request->binning_state;
    allocator = request->allocator;
    pixelformat = request->pixelformat;
    treat_input_as_float32 = request->treat_input_as_float32;
    logger = request->logger;
    job_seq = request->job_seq;
    engine_name = request->engine_name;
    telemetry = request->telemetry;
    channels = depth;
    pixel_stride = depth;
    pixel_count = 0u;
    sample_cap = 0u;
    valid_seen = 0u;
    sample_count = 0u;
    work_sample_count = 0u;
    k = 0u;
    index = 0u;
    channel = 0u;
    center_index = 0u;
    sample_index = 0u;
    max_iterations = 0u;
    iteration = 0u;
    restart_count = 1u;
    restart_index = 0u;
    hamerly_initialized = 0u;
    elkan_initialized = 0u;
    refine_hamerly_initialized = 0u;
    refine_elkan_initialized = 0u;
    min_iterations = 0u;
    iter_override = 0u;
    iter_cap = 0u;
    polish_iterations = 0u;
    feedback_slots = 1u;
    feedback_interval = 1u;
    best_index = 0u;
    old_cluster = 0u;
    farthest_index = 0u;
    fill = 0u;
    source = 0u;
    swap_temp = 0u;
    base = 0u;
    binbits = 0u;
    removed_component = 0.0;
    sample_weight = 0.0;
    old_weight = 0.0;
    cluster_weight = 0.0;
    farthest_sample_weight = 0.0;
    unique_colors = 0u;
    membership = NULL;
    best_membership = NULL;
    score_hints = NULL;
    order = NULL;
    samples = NULL;
    work_samples = NULL;
    work_weights = NULL;
    palette = NULL;
    new_palette = NULL;
    centers = NULL;
    distance_cache = NULL;
    best_centers = NULL;
    bounds.upper_bounds = NULL;
    bounds.lower_bounds = NULL;
    bounds.elkan_lower_bounds = NULL;
    bounds.half_center_dist = NULL;
    bounds.half_center_matrix = NULL;
    bounds.yinyang_group_lower_bounds = NULL;
    bounds.yinyang_group_shift = NULL;
    bounds.center_shift = NULL;
    bounds.center_prev = NULL;
    merge_weights = NULL;
    cluster_weights = NULL;
    accum = NULL;
    channel_sum = NULL;
    merge_sums = NULL;
    best_distance = 0.0;
    distance = 0.0;
    diff = 0.0;
    update = 0.0;
    farthest_base = 0u;
    delta = 0.0;
    center_move_sq = 0.0;
    max_center_shift = 0.0;
    objective = 0.0;
    best_objective = 0.0;
    lloyd_threshold = 0.0;
    threshold_scale = 0.0;
    merge_component = 0.0;
    restored_component = 0.0;
    apply_merge = 0;
    resolved_merge = SIXEL_FINAL_MERGE_NONE;
    iter_enabled = 0;
    seed_enabled = 0;
    overshoot = 0u;
    refine_iterations = 0u;
    cluster_total = 0;
    unique_within = 0;
    input_is_float32 = 0;
    unique_status = SIXEL_OK;
    job_init = -1;
    job_iteration = -1;
    job_merge = -1;
    job_export = -1;
    log_detail[0] = '\0';
    wall_start = sixel_timer_now();
    init_stop = wall_start;
    iterate_start = wall_start;
    iterate_stop = wall_start;
    iteration_wall_start = wall_start;
    iteration_wall_stop = wall_start;
    merge_start = wall_start;
    merge_stop = wall_start;
    export_start = wall_start;
    export_stop = wall_start;
    lloyd_iterations = 0u;
    merge_iterations = 0u;
    seed_value = 0u;
    restart_seed = 0u;
    rng_state_ptr = NULL;
    sixel_weighted_point_set_init(&point_set);
    float32_channel_scale[0u] = 0.0;
    float32_channel_scale[1u] = 0.0;
    float32_channel_scale[2u] = 0.0;
    float32_channel_offset[0u] = 0.0;
    float32_channel_offset[1u] = 0.0;
    float32_channel_offset[2u] = 0.0;
    float32_lloyd_scale = 0.0;
    float_palette = NULL;
    float_palette_new = NULL;
    init_type = SIXEL_PALETTE_KMEANS_INIT_AUTO;
    mapping_mode = SIXEL_PALETTE_KMEANS_MAPPING_UNIFORM;
    softdist_mode = SIXEL_PALETTE_KMEANS_SOFTDIST_TRILINEAR;
    feedback_mode = SIXEL_PALETTE_KMEANS_FEEDBACK_OFF;
    prune_policy = SIXEL_PALETTE_KMEANS_PRUNE_HAMERLY;
    gpu_completed = 0;
    aabb = NULL;
    aabb_prepared = 0;
    auto_prune = 0;
    hamerly_active = 0;
    elkan_active = 0;
    yinyang_active = 0;
    bounds.yinyang_group_count = 1u;
    bounds.yinyang_group_offsets = NULL;
    bounds.yinyang_center_groups = NULL;

    if (result != NULL) {
        *result = NULL;
    }
    if (result_float32 != NULL) {
        *result_float32 = NULL;
    }
    if (ncolors != NULL) {
        *ncolors = 0u;
    }
    if (origcolors != NULL) {
        *origcolors = 0u;
    }
    if (allocator == NULL) {
        goto end;
    }

    job_init = sixel_palette_kmeans_log_start(logger,
                                              job_seq,
                                              engine_name,
                                              "palette/init",
                                              "init");

    channels = depth;
    pixel_stride = depth;
    input_is_float32 = (treat_input_as_float32
                           && SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat));
    if (input_is_float32) {
        for (channel = 0u; channel < 3u; ++channel) {
            float_minimum = sixel_pixelformat_float_channel_min(
                pixelformat, (int)channel);
            float_maximum = sixel_pixelformat_float_channel_max(
                pixelformat, (int)channel);
            range = (double)float_maximum - (double)float_minimum;
            if (range <= 0.0) {
                float32_channel_scale[channel] = 0.0;
                float32_channel_offset[channel] = 0.0;
                continue;
            }
            float32_channel_scale[channel] = 255.0 / range;
            float32_channel_offset[channel] =
                -((double)float_minimum) * float32_channel_scale[channel];
            if (float32_channel_scale[channel] > float32_lloyd_scale) {
                float32_lloyd_scale = float32_channel_scale[channel];
            }
        }
        if (depth == 0u || depth % (unsigned int)sizeof(float) != 0u) {
            goto end;
        }
        channels = depth / (unsigned int)sizeof(float);
        pixel_stride = channels * (unsigned int)sizeof(float);
    }
    if (channels != 3u && channels != 4u) {
        goto end;
    }
    if (pixel_stride == 0u) {
        goto end;
    }
    pixel_count = length / pixel_stride;
    if (pixel_count == 0u) {
        status = SIXEL_OK;
        goto end;
    }

    /*
     * The encoder performs spatial sampling before invoking the palette
     * builder.  Consume every surviving pixel so k-means operates on the
     * caller's full reservoir instead of applying a second stage of
     * reservoir sampling here.
     */
    sample_cap = pixel_count;
    if (request->construction_mask != NULL) {
        memset(&transparency, 0, sizeof(transparency));
        /* Sample streams only read the borrowed frame mask. */
        transparency.transparent_mask =
            (unsigned char *)request->construction_mask;
        transparency.transparent_mask_size = pixel_count;
        visible_count = 0;
        for (index = 0u; index < pixel_count; ++index)
            visible_count += request->construction_mask[index] == 0u;
        if (visible_count == 0u) {
            /* A completely hidden frame uses the legacy black candidate. */
            status = sixel_sample_stream_bind_borrowed_buffer(&sample_stream,
                black, sizeof(black), pixelformat,
                sixel_pixelformat_get_colorspace(pixelformat), NULL,
                SIXEL_PALETTE_SAMPLING_FULL_FRAME,
                SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME);
            visible_count = 1;
        } else {
            status = sixel_sample_stream_bind_borrowed_buffer(&sample_stream,
                data, length, pixelformat,
                sixel_pixelformat_get_colorspace(pixelformat), &transparency,
                SIXEL_PALETTE_SAMPLING_FULL_FRAME,
                SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME);
        }
        if (SIXEL_FAILED(status))
            goto end;
        valid_seen = sample_count = (unsigned int)visible_count;
    } else if (sample_cap > SIXEL_ALLOCATE_BYTES_MAX / (3u * sizeof(double)) &&
            input_is_float32 && channels == 3u && binning_state != NULL &&
            binning_state->policy.requested == SIXEL_PALETTE_BINNING_SOFT) {
        /* Packed FP32 soft-bin input already has samples in raster order.
         * Borrow it when a widened copy would exceed the allocation limit.
         * The binning filter can read it on either CPU or Metal. */
        status = sixel_sample_stream_bind_borrowed_buffer(&sample_stream,
            data, (size_t)sample_cap * pixel_stride, pixelformat,
            sixel_pixelformat_get_colorspace(pixelformat), NULL,
            SIXEL_PALETTE_SAMPLING_FULL_FRAME,
            SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME);
        if (SIXEL_FAILED(status))
            goto end;
        valid_seen = sample_count = pixel_count;
    } else {
        samples = (double *)sixel_allocator_malloc(
            allocator, (size_t)sample_cap * 3u * sizeof(double));
        if (samples == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
    }

    for (index = 0u; samples != NULL && index < pixel_count; ++index) {
        base = index * pixel_stride;
        if (input_is_float32) {
            fpixels = (float const *)(void const *)(data + base);
            if (channels == 4u
                && !sixel_kmeans_float32_alpha_visible(
                       (double)fpixels[3u])) {
                continue;
            }
            /* A typed float error must not reach distance arithmetic or
             * be hidden by a later byte projection. Transparent samples
             * remain excluded by the visibility contract above. */
            for (channel = 0u; channel < 3u; ++channel) {
                if (!isfinite(fpixels[channel])) {
                    status = SIXEL_BAD_INPUT;
                    goto end;
                }
            }
            ++valid_seen;
            if (sample_count < sample_cap) {
                for (channel = 0u; channel < 3u; ++channel) {
                    samples[sample_count * 3u + channel] =
                        (double)fpixels[channel];
                }
                ++sample_count;
            }
        } else {
            if (channels == 4u && data[base + 3u] == 0u) {
                continue;
            }
            ++valid_seen;
            if (sample_count < sample_cap) {
                for (channel = 0u; channel < 3u; ++channel) {
                    samples[sample_count * 3u + channel] =
                        (double)data[base + channel];
                }
                ++sample_count;
            }
        }
    }

    if (origcolors != NULL) {
        *origcolors = valid_seen;
    }
    if (sample_count == 0u) {
        goto end;
    }

    if (reqcolors == 0u) {
        reqcolors = 1u;
    }
    binbits = sixel_get_kmeans_binbits();
    mapping_mode = sixel_get_kmeans_mapping_mode();
    softdist_mode = sixel_get_kmeans_softdist_mode();
    feedback_mode = sixel_get_kmeans_feedback_mode();
    prune_policy = sixel_get_kmeans_prune_policy();
    auto_prune = prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_AUTO;
    if (auto_prune) prune_policy = SIXEL_PALETTE_KMEANS_PRUNE_HAMERLY;
    restart_count = sixel_get_kmeans_restarts();
    feedback_slots = sixel_get_kmeans_feedback_slots();
    feedback_interval = sixel_get_kmeans_feedback_interval();
    iter_override = sixel_get_kmeans_iter();
    iter_enabled = sixel_get_kmeans_iter_enabled();
    min_iterations = sixel_get_kmeans_miniter();
    polish_iterations = sixel_get_kmeans_polish_iter();
    seed_value = sixel_get_kmeans_seed();
    seed_enabled = sixel_get_kmeans_seed_enabled();
    hamerly_active = 0;
    elkan_active = 0;
    yinyang_active = 0;
    if (prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_HAMERLY) {
        hamerly_active = 1;
    } else if (prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_ELKAN) {
        elkan_active = 1;
    } else if (prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_YINYANG) {
        yinyang_active = 1;
    }
    if (restart_count < 1u) {
        restart_count = 1u;
    }
    if (restart_count > 32u) {
        restart_count = 32u;
    }
    if (feedback_slots < 1u) {
        feedback_slots = 1u;
    }
    if (feedback_interval < 1u) {
        feedback_interval = 1u;
    }
    if (polish_iterations > 16u) {
        polish_iterations = 16u;
    }
    if (seed_enabled && seed_value == 0u) {
        seed_value = 1u;
    }
    if (statistics == NULL &&
            (binning_state == NULL || binning_state->policy.requested ==
                SIXEL_PALETTE_BINNING_AUTO) &&
            sixel_palette_bin_range_get_strength() != 0u) {
        status = sixel_palette_prepare_sample_statistics(data, length,
            pixelformat, sixel_pixelformat_get_colorspace(pixelformat),
            1, &statistics, allocator, logger);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    point_source.samples = samples;
    point_source.stream = samples == NULL ? &sample_stream : NULL;
    point_source.icc = request->construction_icc;
    point_source.sample_count = sample_count;
    status = sixel_kmeans_build_point_set(&point_source,
                                          reqcolors,
                                          input_is_float32,
                                          pixelformat,
                                          float32_channel_scale,
                                          float32_channel_offset,
                                          statistics,
                                          binning_state,
                                          binbits,
                                          mapping_mode,
                                          softdist_mode,
                                          request->gpu_policy,
                                          allocator,
                                          logger,
                                          &point_set);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (point_set.point_count == 0u || point_set.point_count > UINT_MAX) {
        status = SIXEL_LOGIC_ERROR;
        goto end;
    }
    work_samples = point_set.coordinates;
    work_weights = point_set.weights;
    work_sample_count = (unsigned int)point_set.point_count;

    resolved_merge = sixel_resolve_final_merge_mode(final_merge_mode);
    apply_merge = (resolved_merge == SIXEL_FINAL_MERGE_WARD);
    if (apply_merge) {
        if (input_is_float32) {
            unique_status = sixel_kmeans_float_unique(work_samples,
                work_sample_count, reqcolors, &unique_within, allocator);
            if (SIXEL_FAILED(unique_status)) {
                status = unique_status;
                goto end;
            }
        } else {
            unique_status = sixel_palette_count_unique_within_limit(
                data,
                length,
                channels,
                reqcolors,
                &unique_colors,
                &unique_within,
                allocator);
        }
        if (unique_status == SIXEL_OK && unique_within != 0) {
            apply_merge = 0;
        }
    }
    overshoot = reqcolors;
    if (apply_merge) {
        sixel_final_merge_load_env();
        refine_iterations =
            sixel_final_merge_lloyd_iterations(resolved_merge);
        overshoot = sixel_final_merge_target(reqcolors, resolved_merge);
        sixel_debugf("overshoot: %u", overshoot);
    }
    if (overshoot > work_sample_count) {
        overshoot = work_sample_count;
    }
    k = overshoot;
    if (k == 0u) {
        goto end;
    }

    centers = (double *)sixel_allocator_malloc(
        allocator, (size_t)k * 3u * sizeof(double));
    distance_cache = (double *)sixel_allocator_malloc(
        allocator, (size_t)work_sample_count * sizeof(double));
    cluster_weights = (double *)sixel_allocator_malloc(
        allocator, (size_t)k * sizeof(double));
    accum = (double *)sixel_allocator_malloc(
        allocator, (size_t)k * 3u * sizeof(double));
    membership = (unsigned int *)sixel_allocator_malloc(
        allocator, (size_t)work_sample_count * sizeof(unsigned int));
    if (centers == NULL || distance_cache == NULL || cluster_weights == NULL
            || accum == NULL || membership == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    if (restart_count > 1u) {
        best_centers = (double *)sixel_allocator_malloc(
            allocator, (size_t)k * 3u * sizeof(double));
        best_membership = (unsigned int *)sixel_allocator_malloc(
            allocator, (size_t)work_sample_count * sizeof(*best_membership));
        if (best_centers == NULL || best_membership == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
    }

    init_type = sixel_get_kmeans_init_type();

    switch (quality_mode) {
    case SIXEL_QUALITY_LOW:
        max_iterations = 6u;
        break;
    case SIXEL_QUALITY_HIGH:
        max_iterations = 24u;
        break;
    case SIXEL_QUALITY_FULL:
        max_iterations = 48u;
        break;
    case SIXEL_QUALITY_HIGHCOLOR:
        max_iterations = 24u;
        break;
    case SIXEL_QUALITY_AUTO:
    default:
        max_iterations = 12u;
        break;
    }
    if (max_iterations == 0u) {
        max_iterations = 1u;
    }
    if (iter_enabled) {
        max_iterations = iter_override;
    } else {
        iter_cap = sixel_palette_kmeans_iter_max();
        if (max_iterations > iter_cap) {
            max_iterations = iter_cap;
        }
        if (max_iterations == 0u) {
            max_iterations = 1u;
        }
    }
    if (polish_iterations > 0u) {
        if (max_iterations <= UINT_MAX - polish_iterations) {
            max_iterations += polish_iterations;
        } else {
            max_iterations = UINT_MAX;
        }
        if (min_iterations <= UINT_MAX - polish_iterations) {
            min_iterations += polish_iterations;
        } else {
            min_iterations = max_iterations;
        }
    }
    if (min_iterations > max_iterations) {
        min_iterations = max_iterations;
    }
    lloyd_threshold = sixel_palette_kmeans_threshold();
    if (input_is_float32 && float32_lloyd_scale > 0.0) {
        threshold_scale = float32_lloyd_scale * float32_lloyd_scale;
        lloyd_threshold /= threshold_scale;
    }
    init_stop = sixel_timer_now();
    iterate_start = init_stop;
    (void)snprintf(log_detail,
                   sizeof(log_detail),
                   "samples=%u k=%u init=%s prune=%s restarts=%u",
                   work_sample_count,
                   k,
                   sixel_kmeans_build_init_type_to_string(init_type),
                   sixel_kmeans_build_prune_policy_to_string(auto_prune
                       ? SIXEL_PALETTE_KMEANS_PRUNE_AUTO : prune_policy),
                   restart_count);
    sixel_palette_kmeans_log_finish(logger,
                                    job_init,
                                    engine_name,
                                    "palette/init",
                                    "init",
                                    log_detail);
    best_objective = 0.0;
    memset(&gpu_request, 0, sizeof(gpu_request));
    gpu_request.points = work_samples;
    gpu_request.weights = work_weights;
    gpu_request.centers = centers;
    gpu_request.membership = membership;
    gpu_request.point_count = work_sample_count;
    gpu_request.center_count = k;
    gpu_request.max_iterations = max_iterations;
    gpu_request.min_iterations = min_iterations;
    gpu_request.threshold = lloyd_threshold;
    gpu_request.round_centers = !input_is_float32;
    /* Policy OFF and explicit CPU always win. An explicit bound-table
     * algorithm requests CPU iteration; the default Hamerly does not. */
    backend = sixel_get_kmeans_backend();
    gpu_requested = request->gpu_policy != SIXEL_GPU_POLICY_OFF &&
        backend != SIXEL_PALETTE_KMEANS_BACKEND_CPU;
    gpu_required = gpu_requested &&
        request->gpu_policy == SIXEL_GPU_POLICY_FORCE;
    selection_reason = backend == SIXEL_PALETTE_KMEANS_BACKEND_CPU
        ? "cpu-requested" : "policy-off";
    if (gpu_requested) {
        selection_reason = "eligible";
        if (feedback_mode != SIXEL_PALETTE_KMEANS_FEEDBACK_OFF) {
            selection_reason = "feedback";
        } else if (use_reversible && sixel_palette_snap_is_enabled() &&
                sixel_palette_should_snap(
                    SIXEL_PALETTE_SNAP_STAGE_QUANTIZER_ITER)) {
            selection_reason = "iteration-snap";
        } else if (elkan_active || yinyang_active ||
                prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_AABB) {
            selection_reason = "explicit-prune";
        }
        if (strcmp(selection_reason, "eligible") != 0) {
            if (gpu_required) {
                sixel_helper_set_additional_message(
                    elkan_active || yinyang_active ||
                    prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_AABB
                    ? "gpu k-means: explicit prune requires CPU iteration."
                    : "gpu k-means: feedback or iteration snap "
                      "is not supported.");
                status = SIXEL_BAD_ARGUMENT;
                sixel_kmeans_trace_rejection(backend, status,
                    selection_reason, work_sample_count, k, 1u,
                    max_iterations);
                goto end;
            }
            gpu_requested = 0;
        } else if (backend == SIXEL_PALETTE_KMEANS_BACKEND_AUTO &&
                request->gpu_policy != SIXEL_GPU_POLICY_OFFLOAD &&
                !sixel_kmeans_gpu_worthwhile(work_sample_count, k,
                    min_iterations)) {
            selection_reason = "workload-small";
            gpu_requested = 0;
        } else if (backend == SIXEL_PALETTE_KMEANS_BACKEND_AUTO &&
                request->gpu_policy != SIXEL_GPU_POLICY_OFFLOAD &&
                !sixel_kmeans_gpu_is_initialized()) {
            /* A high cap does not guarantee enough iterations to amortize
             * GPU work, and a cold process must not pay pipeline creation.
             * Explicit backend=gpu remains the opt-in cold entry point;
             * OFFLOAD pays both costs to keep the iteration off the CPU. */
            selection_reason = "pipeline-cold";
            gpu_requested = 0;
        }
    }
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    /* Amortize the final nearest-center search over a large enough frame.
     * Vulkan submits this separately after validating the final centers. */
    if (gpu_requested && input_is_float32 && k >= 64u &&
            work_sample_count >= 4096u
#if defined(HAVE_METAL)
            && sixel_kmeans_metal_staged_enabled()
#else
            && sixel_vk_staged_enabled()
            && (request->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
                request->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD)
#endif
            )
        score_hints = sixel_allocator_malloc(allocator,
            (size_t)work_sample_count * sizeof(*score_hints));
#endif
    trace_kmeans =
        sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    for (restart_index = 0u; restart_index < restart_count; ++restart_index) {
        restart_start = trace_kmeans ? sixel_timer_now() : 0.0;
        /* No previous owner exists at the start of an independent restart. */
        memset(membership, 0, (size_t)work_sample_count * sizeof(*membership));
        hamerly_initialized = 0u;
        elkan_initialized = 0u;
        if (seed_enabled) {
            /* Keep the restart sequence modulo 2^32 without relying on an
             * instrumented unsigned overflow in the multiply or add. */
            restart_seed =
                (uint32_t)((uint64_t)seed_value
                           + (uint64_t)0x9e3779b9u * restart_index);
            if (restart_seed == 0u) {
                restart_seed = 1u;
            }
            rng_state_ptr = &restart_seed;
        } else {
            rng_state_ptr = NULL;
        }

        status = sixel_kmeans_choose_initial_centroids(centers,
                                                       k,
                                                       work_samples,
                                                       work_weights,
                                                       work_sample_count,
                                                       use_reversible,
                                                       pixelformat,
                                                       distance_cache,
                                                       allocator,
                                                       init_type,
                                                       rng_state_ptr,
                                                       request->gpu_policy);
        if (SIXEL_FAILED(status)) {
            goto end;
        }

        seeded = trace_kmeans ? sixel_timer_now() : 0.0;
        gpu_completed = 0;
        gpu_iterations = 0u;
        gpu_status = SIXEL_FALSE;
        gpu_reason = selection_reason;
        /* FORCE never accepts unsafe FP32 inputs merely because AUTO's
         * size floor would avoid submitting this particular workload. */
        if (!gpu_requested && gpu_required &&
                strcmp(selection_reason, "workload-small") == 0 &&
                sixel_kmeans_gpu_check(&gpu_request) != SIXEL_OK) {
            sixel_helper_set_additional_message(
                "gpu k-means: numeric domain is not supported.");
            status = SIXEL_BAD_ARGUMENT;
            sixel_kmeans_trace_rejection(backend, status, "numeric-domain",
                work_sample_count, k, restart_index + 1u, max_iterations);
            goto end;
        }
        if (gpu_requested) {
            iteration_wall_start = sixel_timer_now();
            if (lloyd_iterations == 0u) {
                iterate_start = iteration_wall_start;
            }
            job_iteration = sixel_palette_kmeans_log_start(logger,
                job_seq, engine_name, "palette/iterate", "iterate");
            gpu_status = sixel_kmeans_gpu_check(&gpu_request);
            if (gpu_status != SIXEL_OK) {
                gpu_reason = "numeric-domain";
            } else if (!sixel_kmeans_gpu_is_available()) {
                gpu_status = SIXEL_FALSE;
                gpu_reason = "device-unavailable";
            } else {
                gpu_status = sixel_kmeans_gpu_refine_hints(&gpu_request,
                    &gpu_iterations, score_hints);
                if (gpu_status != SIXEL_OK) {
                    gpu_reason = gpu_status == SIXEL_BAD_ALLOCATION
                        ? "buffer-allocation" :
                        gpu_status == SIXEL_FEATURE_ERROR
                        ? "gpu-init" : "command-or-numeric-failure";
                }
            }
            gpu_completed = gpu_status == SIXEL_OK;
            if (gpu_completed) {
                lloyd_iterations += gpu_iterations;
                iterate_stop = sixel_timer_now();
            }
            (void)snprintf(log_detail, sizeof(log_detail),
                "backend=%s restart=%u iter=%u status=0x%04x",
                gpu_completed ? sixel_kmeans_gpu_backend_name()
                    : "cpu-fallback",
                restart_index + 1u,
                gpu_iterations, (unsigned int)gpu_status);
            sixel_debugf("k-means %s", log_detail);
            sixel_palette_kmeans_log_finish(logger, job_iteration,
                engine_name, "palette/iterate", "iterate", log_detail);
            if (!gpu_completed && gpu_required &&
                    !(backend == SIXEL_PALETTE_KMEANS_BACKEND_AUTO &&
                      strcmp(gpu_reason, "device-unavailable") == 0)) {
                sixel_helper_set_additional_message(
                    "gpu k-means: required GPU backend could not execute.");
                status = gpu_status == SIXEL_FALSE
                    ? SIXEL_FEATURE_ERROR : gpu_status;
                sixel_kmeans_trace_rejection(backend, status, gpu_reason,
                    work_sample_count, k, restart_index + 1u, max_iterations);
                goto end;
            }
        }
        if (!gpu_completed) {
            /* Small jobs cannot amortize sorting and building the tree. */
            if (!aabb_prepared &&
                    (prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_AABB ||
                     (auto_prune && k >= 64u && work_sample_count >= 2048u &&
                      max_iterations >= 4u))) {
                aabb = sixel_kmeans_aabb_new(work_samples, work_sample_count,
                    k, !input_is_float32, allocator);
                aabb_prepared = 1;
                if (aabb != NULL) {
                    prune_policy = SIXEL_PALETTE_KMEANS_PRUNE_AABB;
                    hamerly_active = 0;
                }
            }
            status = sixel_kmeans_prepare_bounds(&bounds, work_sample_count,
                k, prune_policy, allocator);
            if (status != SIXEL_OK) {
                goto end;
            }
        }
        for (iteration = 0u; !gpu_completed && iteration < max_iterations;
                ++iteration) {
            /* Return revoked loans before the next solver job. */
            sixel_thread_work_checkpoint();
            iteration_wall_start = sixel_timer_now();
            if (lloyd_iterations == 0u) {
                iterate_start = iteration_wall_start;
            }
            ++lloyd_iterations;
            job_iteration = sixel_palette_kmeans_log_start(logger,
                                                           job_seq,
                                                           engine_name,
                                                           "palette/iterate",
                                                           "iterate");
            for (index = 0u; index < k; ++index) {
                cluster_weights[index] = 0.0;
            }
            for (index = 0u; index < k * 3u; ++index) {
                accum[index] = 0.0;
            }
            if (yinyang_active) {
                memcpy(bounds.center_prev,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                if (elkan_initialized == 0u) {
                    objective = sixel_kmeans_assign_samples_full_yinyang(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds,
                        bounds.yinyang_group_count,
                        bounds.yinyang_group_offsets,
                        bounds.yinyang_group_lower_bounds);
                    elkan_initialized = 1u;
                } else {
                    sixel_kmeans_compute_half_center_distance_matrix(
                        centers,
                        k,
                        bounds.half_center_dist,
                        bounds.half_center_matrix);
                    objective = sixel_kmeans_assign_samples_yinyang(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds,
                        bounds.half_center_dist,
                        bounds.half_center_matrix,
                        bounds.yinyang_group_count,
                        bounds.yinyang_group_offsets,
                        bounds.yinyang_center_groups,
                        bounds.yinyang_group_lower_bounds);
                }
            } else if (elkan_active) {
                memcpy(bounds.center_prev,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                if (elkan_initialized == 0u) {
                    objective = sixel_kmeans_assign_samples_full_elkan(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds);
                    elkan_initialized = 1u;
                } else {
                    sixel_kmeans_compute_half_center_distance_matrix(
                        centers,
                        k,
                        bounds.half_center_dist,
                        bounds.half_center_matrix);
                    objective = sixel_kmeans_assign_samples_elkan(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds,
                        bounds.half_center_dist,
                        bounds.half_center_matrix);
                }
            } else if (hamerly_active) {
                memcpy(bounds.center_prev,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                if (hamerly_initialized == 0u) {
                    objective = sixel_kmeans_assign_samples_full_second(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds);
                    hamerly_initialized = 1u;
                } else {
                    sixel_kmeans_compute_half_center_distances(
                        centers,
                        k,
                        bounds.half_center_dist);
                    objective = sixel_kmeans_assign_samples_hamerly(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.half_center_dist);
                }
            } else if (aabb != NULL) {
                objective = sixel_kmeans_assign_samples_aabb(aabb,
                    centers, k, work_samples, work_weights, work_sample_count,
                    membership, distance_cache, cluster_weights, accum);
            } else {
                for (sample_index = 0u; sample_index < work_sample_count;
                        ++sample_index) {
                    sample_weight = 1.0;
                    if (work_weights != NULL) {
                        sample_weight = work_weights[sample_index];
                    }
                    if (sample_weight <= 0.0) {
                        distance_cache[sample_index] = 0.0;
                        membership[sample_index] = 0u;
                        continue;
                    }
                    /* Equal distances retain the previous membership. */
                    best_index = iteration == 0u
                        ? 0u : membership[sample_index];
                    distance = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff = work_samples[sample_index * 3u + channel]
                            - centers[best_index * 3u + channel];
                        distance += diff * diff;
                    }
                    best_distance = distance;
                    for (center_index = 0u; center_index < k;
                            ++center_index) {
                        distance = 0.0;
                        for (channel = 0u; channel < 3u; ++channel) {
                            diff = work_samples[sample_index * 3u + channel]
                                - centers[center_index * 3u + channel];
                            distance += diff * diff;
                        }
                        if (distance < best_distance) {
                            best_distance = distance;
                            best_index = center_index;
                        }
                    }
                    membership[sample_index] = best_index;
                    distance_cache[sample_index]
                        = best_distance * sample_weight;
                    cluster_weights[best_index] += sample_weight;
                    channel_sum = accum + (size_t)best_index * 3u;
                    for (channel = 0u; channel < 3u; ++channel) {
                        channel_sum[channel] +=
                            work_samples[sample_index * 3u + channel]
                            * sample_weight;
                    }
                }
            }
            donor_cache.previous = work_sample_count;
            for (center_index = 0u; center_index < k; ++center_index) {
                if (cluster_weights[center_index] > 0.0) {
                    continue;
                }
                farthest_index = sixel_kmeans_find_donor(
                    &donor_cache, distance_cache, work_sample_count);
                old_cluster = membership[farthest_index];
                farthest_base = (size_t)farthest_index * 3u;
                farthest_sample_weight = 1.0;
                if (work_weights != NULL) {
                    farthest_sample_weight = work_weights[farthest_index];
                }
                old_weight = cluster_weights[old_cluster];
                if (old_weight > 0.0) {
                    channel_sum = accum + (size_t)old_cluster * 3u;
                    for (channel = 0u; channel < 3u; ++channel) {
                        removed_component =
                            work_samples[farthest_base + channel]
                            * farthest_sample_weight;
                        channel_sum[channel] -= removed_component;
                        if (!input_is_float32 &&
                                channel_sum[channel] < 0.0) {
                            channel_sum[channel] = 0.0;
                        }
                    }
                    old_weight -= farthest_sample_weight;
                    if (old_weight < 0.0) {
                        old_weight = 0.0;
                    }
                    cluster_weights[old_cluster] = old_weight;
                }
                membership[farthest_index] = center_index;
                cluster_weights[center_index] = farthest_sample_weight;
                channel_sum = accum + (size_t)center_index * 3u;
                for (channel = 0u; channel < 3u; ++channel) {
                    channel_sum[channel] =
                        work_samples[farthest_base + channel]
                        * farthest_sample_weight;
                }
                distance_cache[farthest_index] = 0.0;
                if (hamerly_active || elkan_active || yinyang_active) {
                    bounds.upper_bounds[farthest_index] = 0.0;
                    bounds.lower_bounds[farthest_index] = 0.0;
                }
                if (elkan_active || yinyang_active) {
                    for (source = 0u; source < k; ++source) {
                        bounds.elkan_lower_bounds[
                            (size_t)farthest_index * (size_t)k + source] = 0.0;
                    }
                }
                if (yinyang_active) {
                    for (source = 0u; source < bounds.yinyang_group_count;
                            ++source) {
                        bounds.yinyang_group_lower_bounds[
                            (size_t)farthest_index
                            * (size_t)bounds.yinyang_group_count
                            + source] = 0.0;
                    }
                }
            }
            delta = 0.0;
            for (center_index = 0u; center_index < k; ++center_index) {
                cluster_weight = cluster_weights[center_index];
                if (cluster_weight <= 0.0) {
                    continue;
                }
                for (channel = 0u; channel < 3u; ++channel) {
                    previous_center[channel]
                        = centers[center_index * 3u + channel];
                }
                channel_sum = accum + (size_t)center_index * 3u;
                for (channel = 0u; channel < 3u; ++channel) {
                    snapped_center[channel] = channel_sum[channel]
                        / cluster_weight;
                }
                /* Snap is a policy operation, not a coordinate clamp.
                 * Inactive stages preserve the continuous Lloyd center. */
                if (use_reversible || !input_is_float32) {
                    sixel_palette_snap_triple(
                        snapped_center,
                        use_reversible,
                        pixelformat,
                        SIXEL_PALETTE_SNAP_STAGE_QUANTIZER_ITER);
                }
                for (channel = 0u; channel < 3u; ++channel) {
                    diff = previous_center[channel] - snapped_center[channel];
                    delta += diff * diff;
                    centers[center_index * 3u + channel]
                        = snapped_center[channel];
                }
            }
            if (feedback_mode == SIXEL_PALETTE_KMEANS_FEEDBACK_ON
                    && ((iteration + 1u) % feedback_interval) == 0u) {
                status = sixel_kmeans_apply_histogram_feedback(
                    centers,
                    k,
                    work_samples,
                    work_weights,
                    work_sample_count,
                    distance_cache,
                    cluster_weights,
                    input_is_float32,
                    pixelformat,
                    float32_channel_scale,
                    float32_channel_offset,
                    binbits,
                    mapping_mode,
                    feedback_slots,
                    use_reversible,
                    allocator,
                    &delta);
                if (SIXEL_FAILED(status)) {
                    goto end;
                }
            }
            if (yinyang_active) {
                for (center_index = 0u; center_index < k; ++center_index) {
                    center_move_sq = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff = bounds.center_prev[
                            (size_t)center_index * 3u + channel]
                            - centers[(size_t)center_index * 3u + channel];
                        center_move_sq += diff * diff;
                    }
                    bounds.center_shift[center_index] = sqrt(center_move_sq);
                }
                sixel_kmeans_update_yinyang_bounds(work_sample_count,
                                                   k,
                                                   bounds.yinyang_group_count,
                                                   membership,
                                                   bounds.yinyang_center_groups,
                                                   work_weights,
                                                   bounds.upper_bounds,
                                                   bounds.lower_bounds,
                                                   bounds.elkan_lower_bounds,
                    bounds.yinyang_group_lower_bounds,
                                                   bounds.center_shift,
                                                   bounds.yinyang_group_shift);
            } else if (elkan_active) {
                for (center_index = 0u; center_index < k; ++center_index) {
                    center_move_sq = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff = bounds.center_prev[
                            (size_t)center_index * 3u + channel]
                            - centers[(size_t)center_index * 3u + channel];
                        center_move_sq += diff * diff;
                    }
                    bounds.center_shift[center_index] = sqrt(center_move_sq);
                }
                sixel_kmeans_update_elkan_bounds(work_sample_count,
                                                 k,
                                                 membership,
                                                 work_weights,
                                                 bounds.upper_bounds,
                                                 bounds.lower_bounds,
                                                 bounds.elkan_lower_bounds,
                                                 bounds.center_shift);
            } else if (hamerly_active) {
                max_center_shift = 0.0;
                for (center_index = 0u; center_index < k; ++center_index) {
                    center_move_sq = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff = bounds.center_prev[
                            (size_t)center_index * 3u + channel]
                            - centers[(size_t)center_index * 3u + channel];
                        center_move_sq += diff * diff;
                    }
                    bounds.center_shift[center_index] = sqrt(center_move_sq);
                    if (bounds.center_shift[center_index] > max_center_shift) {
                        max_center_shift = bounds.center_shift[center_index];
                    }
                }
                for (sample_index = 0u; sample_index < work_sample_count;
                        ++sample_index) {
                    sample_weight = 1.0;
                    if (work_weights != NULL) {
                        sample_weight = work_weights[sample_index];
                    }
                    if (sample_weight <= 0.0) {
                        bounds.upper_bounds[sample_index] = 0.0;
                        bounds.lower_bounds[sample_index] = 0.0;
                        continue;
                    }
                    best_index = membership[sample_index];
                    if (best_index >= k) {
                        best_index = 0u;
                    }
                    bounds.upper_bounds[sample_index] +=
                        bounds.center_shift[best_index];
                    if (bounds.lower_bounds[sample_index] > max_center_shift) {
                        bounds.lower_bounds[sample_index] -= max_center_shift;
                    } else {
                        bounds.lower_bounds[sample_index] = 0.0;
                    }
                }
            }

            iteration_wall_stop = sixel_timer_now();
            iterate_stop = iteration_wall_stop;
            if (restart_count > 1u) {
                (void)snprintf(log_detail,
                               sizeof(log_detail),
                               "restart=%u iter=%u delta=%.4f threshold=%.4f",
                               restart_index + 1u,
                               lloyd_iterations,
                               delta,
                               lloyd_threshold);
            } else {
                (void)snprintf(log_detail,
                               sizeof(log_detail),
                               "iter=%u delta=%.4f threshold=%.4f",
                               lloyd_iterations,
                               delta,
                               lloyd_threshold);
            }
            sixel_palette_kmeans_log_finish(logger,
                                            job_iteration,
                                            engine_name,
                                            "palette/iterate",
                                            "iterate",
                                            log_detail);
            if (delta <= lloyd_threshold
                    && (iteration + 1u) >= min_iterations) {
                break;
            }
        }

        solved = trace_kmeans ? sixel_timer_now() : 0.0;
        if (gpu_completed && score_hints != NULL) {
            objective = sixel_kmeans_assign_samples_hinted(centers, k,
                work_samples, work_weights, work_sample_count, membership,
                distance_cache, cluster_weights, accum, score_hints);
            if (trace_kmeans) {
                certified = 0;
                for (index = 0; index < work_sample_count; ++index)
                    certified += score_hints[index] < k;
                fprintf(stderr, "LSXKMSCORE1|M=%u|K=%u|certified=%u|\n",
                    work_sample_count, k, certified);
            }
        } else {
            objective = sixel_kmeans_assign_samples_aabb(
                gpu_completed ? NULL : aabb, centers, k, work_samples,
                work_weights, work_sample_count, membership, distance_cache,
                cluster_weights, accum);
        }
        /* Trace the executed backend, including policy/platform fallback.
         * This is separate from the requested option and remains available
         * in release builds without creating a diagnostic log file. */
        if (trace_kmeans) {
            scored = sixel_timer_now();
            fprintf(stderr, "LSXKMRESTART1|M=%u|K=%u|restart=%u|"
                "seed_ms=%.6f|solve_ms=%.6f|score_ms=%.6f|\n",
                work_sample_count, k, restart_index + 1u,
                (seeded - restart_start) * 1000.0,
                (solved - seeded) * 1000.0, (scored - solved) * 1000.0);
            fprintf(stderr,
                "LSXKMEANS1|requested=%s|effective=%s|iterations=%u|"
                "status=0x%04x|reason=%s|M=%u|K=%u|restart=%u|"
                "prune=%s|gpu_used=%d|speedup=unmeasured|"
                "cpu_workspace=%d|limit=%u|sse=%.17g|\n",
                sixel_get_kmeans_backend() == SIXEL_PALETTE_KMEANS_BACKEND_GPU
                    ? "gpu" : backend == SIXEL_PALETTE_KMEANS_BACKEND_AUTO
                    ? "auto" : "cpu",
                gpu_completed ? sixel_kmeans_gpu_backend_name() : "cpu",
                gpu_completed ? gpu_iterations :
                    (iteration < max_iterations ? iteration + 1u : iteration),
                (unsigned int)gpu_status, gpu_reason, work_sample_count, k,
                restart_index + 1u, gpu_completed ? "none" :
                    sixel_kmeans_build_prune_policy_to_string(prune_policy),
                gpu_completed, bounds.upper_bounds != NULL || aabb != NULL,
                max_iterations,
                objective);
        }
        if (restart_index == 0u || objective < best_objective) {
            best_objective = objective;
            if (best_centers != NULL) {
                memcpy(best_centers,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                memcpy(best_membership, membership,
                    (size_t)work_sample_count * sizeof(*best_membership));
            }
        }
    }
    if (best_centers != NULL) {
        /* Restore ownership with the winning centers: resetting it would
         * lose exact ties and change populations used by the Ward merge. */
        memcpy(membership, best_membership,
            (size_t)work_sample_count * sizeof(*membership));
        memcpy(centers,
               best_centers,
               (size_t)k * 3u * sizeof(double));
    }
    /* A single candidate has already been scored with these centers and
     * owns the corresponding populations and moments. Reassign after
     * restoring a winner, or when using a different search provider. */
    if (best_centers != NULL || (gpu_completed && aabb != NULL))
        (void)sixel_kmeans_assign_samples_aabb(aabb, centers, k, work_samples,
            work_weights, work_sample_count, membership, distance_cache,
            cluster_weights, accum);
    merge_start = iterate_stop;
    merge_stop = iterate_stop;
    if (apply_merge && k > reqcolors) {
        merge_start = sixel_timer_now();
        job_merge = sixel_palette_kmeans_log_start(logger,
                                                   job_seq,
                                                   engine_name,
                                                   "palette/merge",
                                                   "merge");
        /*
         * Share Ward's nominal byte-scaled metric while retaining native
         * fractional populations and signed moments. This affine coordinate
         * change does not bound native samples to 0-255; convert back after
         * reduction without replacing the populations by rounded counts.
         */
        merge_sums = (double *)sixel_allocator_malloc(
            allocator, (size_t)k * 3u * sizeof(double));
        merge_weights = (double *)sixel_allocator_malloc(
            allocator, (size_t)k * sizeof(double));
        if (merge_sums == NULL || merge_weights == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        for (index = 0u; index < k; ++index) {
            cluster_weight = cluster_weights[index];
            if (cluster_weight <= 0.0) {
                merge_weights[index] = input_is_float32 ? 0.0 : 1.0;
                merge_sums[index * 3u + 0u] = 0.0;
                merge_sums[index * 3u + 1u] = 0.0;
                merge_sums[index * 3u + 2u] = 0.0;
                continue;
            }
            /* Soft bins carry fractional populations. Preserve them with
             * float coordinates; retain integer rounding only for byte
             * input, whose existing quantizer contract uses integral counts. */
            merge_weights[index] = cluster_weight;
            if (!input_is_float32) {
                if (cluster_weight > (double)ULONG_MAX) {
                    merge_weights[index] = (double)ULONG_MAX;
                } else {
                    merge_weights[index] = floor(cluster_weight + 0.5);
                    if (merge_weights[index] < 1.0) {
                        merge_weights[index] = 1.0;
                    }
                }
            }
            for (channel = 0u; channel < 3u; ++channel) {
                merge_component = accum[index * 3u + channel] / cluster_weight;
                if (input_is_float32) {
                    merge_component = sixel_palette_kmeans_sum_float_to_byte(
                        merge_component,
                        1.0,
                        channel,
                        float32_channel_scale,
                        float32_channel_offset);
                }
                if (!input_is_float32 && merge_component < 0.0) {
                    merge_component = 0.0;
                }
                if (!input_is_float32 && merge_component > 255.0) {
                    merge_component = 255.0;
                }
                merge_sums[index * 3u + channel]
                    = merge_component * (double)merge_weights[index];
            }
        }
        cluster_total = sixel_palette_merge_weighted(merge_weights,
                                                  merge_sums,
                                                  3u,
                                                  request->gpu_policy,
                                                  (int)k,
                                                  (int)reqcolors,
                                                  resolved_merge,
                                                  use_reversible,
                                                  pixelformat,
                                                  input_is_float32,
                                                  allocator);
        if (cluster_total < 0) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        if (cluster_total < 1) {
            cluster_total = 1;
        }
        if ((unsigned int)cluster_total > reqcolors) {
            cluster_total = (int)reqcolors;
        }
        k = (unsigned int)cluster_total;
        if (k == 0u) {
            k = 1u;
        }
        for (index = 0u; index < k; ++index) {
            cluster_weight = merge_weights[index];
            if (cluster_weight <= 0.0) {
                cluster_weight = 1.0;
            }
            cluster_weights[index] = cluster_weight;
            for (channel = 0u; channel < 3u; ++channel) {
                restored_component = merge_sums[index * 3u + channel];
                if (input_is_float32) {
                    restored_component = sixel_palette_kmeans_sum_byte_to_float(
                        restored_component,
                        cluster_weight,
                        channel,
                        float32_channel_scale,
                        float32_channel_offset);
                }
                accum[index * 3u + channel] = restored_component;
            }
        }
        sixel_allocator_free(allocator, merge_sums);
        merge_sums = NULL;
        sixel_allocator_free(allocator, merge_weights);
        merge_weights = NULL;
        for (center_index = 0u; center_index < k; ++center_index) {
            cluster_weight = cluster_weights[center_index];
            if (cluster_weight <= 0.0) {
                cluster_weight = 1.0;
                cluster_weights[center_index] = cluster_weight;
            }
            channel_sum = accum + (size_t)center_index * 3u;
            for (channel = 0u; channel < 3u; ++channel) {
                centers[center_index * 3u + channel] =
                    (double)channel_sum[channel]
                    / cluster_weight;
            }
        }
        if (refine_iterations > 0u) {
            /* Small jobs cannot amortize sorting and building the tree. */
            if (!aabb_prepared &&
                    (prune_policy == SIXEL_PALETTE_KMEANS_PRUNE_AABB ||
                     (auto_prune && k >= 64u && work_sample_count >= 2048u &&
                      refine_iterations >= 4u))) {
                aabb = sixel_kmeans_aabb_new(work_samples, work_sample_count,
                    k, !input_is_float32, allocator);
                aabb_prepared = 1;
                if (aabb != NULL) {
                    prune_policy = SIXEL_PALETTE_KMEANS_PRUNE_AABB;
                    hamerly_active = 0;
                }
            }
            status = sixel_kmeans_prepare_bounds(&bounds, work_sample_count,
                k, prune_policy, allocator);
            if (status != SIXEL_OK) {
                goto end;
            }
        }
        memset(membership, 0, (size_t)work_sample_count * sizeof(*membership));
        refine_hamerly_initialized = 0u;
        refine_elkan_initialized = 0u;
        for (iteration = 0u; iteration < refine_iterations; ++iteration) {
            /* Return revoked loans before the next solver job. */
            sixel_thread_work_checkpoint();
            ++merge_iterations;
            for (index = 0u; index < k; ++index) {
                cluster_weights[index] = 0.0;
            }
            for (index = 0u; index < k * 3u; ++index) {
                accum[index] = 0.0;
            }
            if (yinyang_active) {
                memcpy(bounds.center_prev,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                if (refine_elkan_initialized == 0u) {
                    objective = sixel_kmeans_assign_samples_full_yinyang(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds,
                        bounds.yinyang_group_count,
                        bounds.yinyang_group_offsets,
                        bounds.yinyang_group_lower_bounds);
                    refine_elkan_initialized = 1u;
                } else {
                    sixel_kmeans_compute_half_center_distance_matrix(
                        centers,
                        k,
                        bounds.half_center_dist,
                        bounds.half_center_matrix);
                    objective = sixel_kmeans_assign_samples_yinyang(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds,
                        bounds.half_center_dist,
                        bounds.half_center_matrix,
                        bounds.yinyang_group_count,
                        bounds.yinyang_group_offsets,
                        bounds.yinyang_center_groups,
                        bounds.yinyang_group_lower_bounds);
                }
            } else if (elkan_active) {
                memcpy(bounds.center_prev,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                if (refine_elkan_initialized == 0u) {
                    objective = sixel_kmeans_assign_samples_full_elkan(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds);
                    refine_elkan_initialized = 1u;
                } else {
                    sixel_kmeans_compute_half_center_distance_matrix(
                        centers,
                        k,
                        bounds.half_center_dist,
                        bounds.half_center_matrix);
                    objective = sixel_kmeans_assign_samples_elkan(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.elkan_lower_bounds,
                        bounds.half_center_dist,
                        bounds.half_center_matrix);
                }
            } else if (hamerly_active) {
                memcpy(bounds.center_prev,
                       centers,
                       (size_t)k * 3u * sizeof(double));
                if (refine_hamerly_initialized == 0u) {
                    objective = sixel_kmeans_assign_samples_full_second(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds);
                    refine_hamerly_initialized = 1u;
                } else {
                    sixel_kmeans_compute_half_center_distances(
                        centers,
                        k,
                        bounds.half_center_dist);
                    objective = sixel_kmeans_assign_samples_hamerly(
                        centers,
                        k,
                        work_samples,
                        work_weights,
                        work_sample_count,
                        membership,
                        distance_cache,
                        cluster_weights,
                        accum,
                        bounds.upper_bounds,
                        bounds.lower_bounds,
                        bounds.half_center_dist);
                }
            } else if (aabb != NULL) {
                objective = sixel_kmeans_assign_samples_aabb(aabb,
                    centers, k, work_samples, work_weights, work_sample_count,
                    membership, distance_cache, cluster_weights, accum);
            } else {
                for (sample_index = 0u; sample_index < work_sample_count;
                        ++sample_index) {
                    sample_weight = 1.0;
                    if (work_weights != NULL) {
                        sample_weight = work_weights[sample_index];
                    }
                    if (sample_weight <= 0.0) {
                        distance_cache[sample_index] = 0.0;
                        membership[sample_index] = 0u;
                        continue;
                    }
                    best_index = iteration == 0u
                        ? 0u : membership[sample_index];
                    best_distance = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff =
                            (double)work_samples[sample_index * 3u + channel]
                            - centers[best_index * 3u + channel];
                        best_distance += diff * diff;
                    }
                    for (center_index = 0u; center_index < k;
                            ++center_index) {
                        distance = 0.0;
                        for (channel = 0u; channel < 3u; ++channel) {
                            diff =
                                (double)work_samples[
                                    sample_index * 3u + channel]
                                - centers[center_index * 3u + channel];
                            distance += diff * diff;
                        }
                        if (distance < best_distance) {
                            best_distance = distance;
                            best_index = center_index;
                        }
                    }
                    membership[sample_index] = best_index;
                    distance_cache[sample_index]
                        = best_distance * sample_weight;
                    cluster_weights[best_index] += sample_weight;
                    channel_sum = accum + (size_t)best_index * 3u;
                    for (channel = 0u; channel < 3u; ++channel) {
                        channel_sum[channel] +=
                            work_samples[sample_index * 3u + channel]
                            * sample_weight;
                    }
                }
            }
            donor_cache.previous = work_sample_count;
            for (center_index = 0u; center_index < k; ++center_index) {
                if (cluster_weights[center_index] > 0.0) {
                    continue;
                }
                farthest_index = sixel_kmeans_find_donor(
                    &donor_cache, distance_cache, work_sample_count);
                old_cluster = membership[farthest_index];
                farthest_base = (size_t)farthest_index * 3u;
                farthest_sample_weight = 1.0;
                if (work_weights != NULL) {
                    farthest_sample_weight = work_weights[farthest_index];
                }
                old_weight = cluster_weights[old_cluster];
                if (old_weight > 0.0) {
                    channel_sum = accum + (size_t)old_cluster * 3u;
                    for (channel = 0u; channel < 3u; ++channel) {
                        removed_component =
                            work_samples[farthest_base + channel]
                            * farthest_sample_weight;
                        channel_sum[channel] -= removed_component;
                        if (!input_is_float32 &&
                                channel_sum[channel] < 0.0) {
                            channel_sum[channel] = 0.0;
                        }
                    }
                    old_weight -= farthest_sample_weight;
                    if (old_weight < 0.0) {
                        old_weight = 0.0;
                    }
                    cluster_weights[old_cluster] = old_weight;
                }
                membership[farthest_index] = center_index;
                cluster_weights[center_index] = farthest_sample_weight;
                channel_sum = accum + (size_t)center_index * 3u;
                for (channel = 0u; channel < 3u; ++channel) {
                    channel_sum[channel] =
                        work_samples[farthest_base + channel]
                        * farthest_sample_weight;
                }
                distance_cache[farthest_index] = 0.0;
                if (hamerly_active || elkan_active || yinyang_active) {
                    bounds.upper_bounds[farthest_index] = 0.0;
                    bounds.lower_bounds[farthest_index] = 0.0;
                }
                if (elkan_active || yinyang_active) {
                    for (source = 0u; source < k; ++source) {
                        bounds.elkan_lower_bounds[
                            (size_t)farthest_index * (size_t)k + source] = 0.0;
                    }
                }
                if (yinyang_active) {
                    for (source = 0u; source < bounds.yinyang_group_count;
                            ++source) {
                        bounds.yinyang_group_lower_bounds[
                            (size_t)farthest_index
                            * (size_t)bounds.yinyang_group_count
                            + source] = 0.0;
                    }
                }
            }
            delta = 0.0;
            for (center_index = 0u; center_index < k; ++center_index) {
                cluster_weight = cluster_weights[center_index];
                if (cluster_weight <= 0.0) {
                    continue;
                }
                channel_sum = accum + (size_t)center_index * 3u;
                for (channel = 0u; channel < 3u; ++channel) {
                    snapped_center[channel] = channel_sum[channel]
                        / cluster_weight;
                }
                /* Refinement after Ward uses the same destination contract
                 * before movement bounds are refreshed for the next pass. */
                if (sixel_palette_snap_destination_active()) {
                    sixel_palette_snap_triple(snapped_center,
                        use_reversible, pixelformat,
                        SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_ITER);
                }
                for (channel = 0u; channel < 3u; ++channel) {
                    update = snapped_center[channel];
                    diff = centers[center_index * 3u + channel] - update;
                    delta += diff * diff;
                    centers[center_index * 3u + channel] = update;
                }
            }
            if (feedback_mode == SIXEL_PALETTE_KMEANS_FEEDBACK_ON
                    && ((iteration + 1u) % feedback_interval) == 0u) {
                status = sixel_kmeans_apply_histogram_feedback(
                    centers,
                    k,
                    work_samples,
                    work_weights,
                    work_sample_count,
                    distance_cache,
                    cluster_weights,
                    input_is_float32,
                    pixelformat,
                    float32_channel_scale,
                    float32_channel_offset,
                    binbits,
                    mapping_mode,
                    feedback_slots,
                    use_reversible,
                    allocator,
                    &delta);
                if (SIXEL_FAILED(status)) {
                    goto end;
                }
            }
            if (yinyang_active) {
                for (center_index = 0u; center_index < k; ++center_index) {
                    center_move_sq = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff =
                            bounds.center_prev[
                                (size_t)center_index * 3u + channel]
                            - centers[(size_t)center_index * 3u + channel];
                        center_move_sq += diff * diff;
                    }
                    bounds.center_shift[center_index] = sqrt(center_move_sq);
                }
                sixel_kmeans_update_yinyang_bounds(work_sample_count,
                                                   k,
                                                   bounds.yinyang_group_count,
                                                   membership,
                                                   bounds.yinyang_center_groups,
                                                   work_weights,
                                                   bounds.upper_bounds,
                                                   bounds.lower_bounds,
                                                   bounds.elkan_lower_bounds,
                    bounds.yinyang_group_lower_bounds,
                                                   bounds.center_shift,
                                                   bounds.yinyang_group_shift);
            } else if (elkan_active) {
                for (center_index = 0u; center_index < k; ++center_index) {
                    center_move_sq = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff =
                            bounds.center_prev[
                                (size_t)center_index * 3u + channel]
                            - centers[(size_t)center_index * 3u + channel];
                        center_move_sq += diff * diff;
                    }
                    bounds.center_shift[center_index] = sqrt(center_move_sq);
                }
                sixel_kmeans_update_elkan_bounds(work_sample_count,
                                                 k,
                                                 membership,
                                                 work_weights,
                                                 bounds.upper_bounds,
                                                 bounds.lower_bounds,
                                                 bounds.elkan_lower_bounds,
                                                 bounds.center_shift);
            } else if (hamerly_active) {
                max_center_shift = 0.0;
                for (center_index = 0u; center_index < k; ++center_index) {
                    center_move_sq = 0.0;
                    for (channel = 0u; channel < 3u; ++channel) {
                        diff =
                            bounds.center_prev[
                                (size_t)center_index * 3u + channel]
                            - centers[(size_t)center_index * 3u + channel];
                        center_move_sq += diff * diff;
                    }
                    bounds.center_shift[center_index] = sqrt(center_move_sq);
                    if (bounds.center_shift[center_index] > max_center_shift) {
                        max_center_shift = bounds.center_shift[center_index];
                    }
                }
                for (sample_index = 0u; sample_index < work_sample_count;
                        ++sample_index) {
                    sample_weight = 1.0;
                    if (work_weights != NULL) {
                        sample_weight = work_weights[sample_index];
                    }
                    if (sample_weight <= 0.0) {
                        bounds.upper_bounds[sample_index] = 0.0;
                        bounds.lower_bounds[sample_index] = 0.0;
                        continue;
                    }
                    best_index = membership[sample_index];
                    if (best_index >= k) {
                        best_index = 0u;
                    }
                    bounds.upper_bounds[sample_index] +=
                        bounds.center_shift[best_index];
                    if (bounds.lower_bounds[sample_index] > max_center_shift) {
                        bounds.lower_bounds[sample_index] -= max_center_shift;
                    } else {
                        bounds.lower_bounds[sample_index] = 0.0;
                    }
                }
            }
            if (delta <= lloyd_threshold) {
                break;
            }
        }
    }

    merge_stop = sixel_timer_now();
    if (job_merge >= 0) {
        (void)snprintf(log_detail,
                       sizeof(log_detail),
                       "clusters=%u refine=%u merge=%d",
                       k,
                       merge_iterations,
                       resolved_merge);
        sixel_palette_kmeans_log_finish(logger,
                                        job_merge,
                                        engine_name,
                                        "palette/merge",
                                        "merge",
                                        log_detail);
    }
    export_start = sixel_timer_now();
    job_export = sixel_palette_kmeans_log_start(logger,
                                                job_seq,
                                                engine_name,
                                                "palette/export",
                                                "export");

    palette = (unsigned char *)sixel_allocator_malloc(
        allocator, (size_t)k * 3u);
    if (palette == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    if (result_float32 != NULL && input_is_float32 && k > 0u) {
        float_palette = (float *)sixel_allocator_malloc(
            allocator, (size_t)k * 3u * sizeof(float));
        if (float_palette == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
    }

    for (center_index = 0u; center_index < k; ++center_index) {
        for (channel = 0u; channel < 3u; ++channel) {
            update = centers[center_index * 3u + channel];
            if (float_palette != NULL) {
                /* Typed centers remain authoritative. The byte view below
                 * is a separate compatibility projection. */
                float_palette[center_index * 3u + channel] = (float)update;
            }
            if (input_is_float32) {
                update = (double)sixel_pixelformat_float_channel_to_byte(
                    pixelformat,
                    (int)channel,
                    (float)update);
            }
            if (update < 0.0) {
                update = 0.0;
            }
            if (update > 255.0) {
                update = 255.0;
            }
            palette[center_index * 3u + channel] =
                (unsigned char)(update + 0.5);
        }
    }

    if (force_palette && k < reqcolors) {
        new_palette = (unsigned char *)sixel_allocator_malloc(
            allocator, (size_t)reqcolors * 3u);
        if (new_palette == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        if (float_palette != NULL) {
            float_palette_new = (float *)sixel_allocator_malloc(
                allocator, (size_t)reqcolors * 3u * sizeof(float));
            if (float_palette_new == NULL) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
            for (index = 0u; index < k * 3u; ++index) {
                float_palette_new[index] = float_palette[index];
            }
        }
        for (index = 0u; index < k * 3u; ++index) {
            new_palette[index] = palette[index];
        }
        order = (unsigned int *)sixel_allocator_malloc(
            allocator, (size_t)k * sizeof(unsigned int));
        if (order == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        for (index = 0u; index < k; ++index) {
            order[index] = index;
        }
        for (index = 0u; index < k; ++index) {
            for (center_index = index + 1u; center_index < k;
                    ++center_index) {
                if (cluster_weights[order[center_index]]
                        > cluster_weights[order[index]]) {
                    swap_temp = order[index];
                    order[index] = order[center_index];
                    order[center_index] = swap_temp;
                }
            }
        }
        fill = k;
        source = 0u;
        while (fill < reqcolors && k > 0u) {
            center_index = order[source];
            for (channel = 0u; channel < 3u; ++channel) {
                new_palette[fill * 3u + channel] =
                    palette[center_index * 3u + channel];
            }
            if (float_palette_new != NULL) {
                float_palette_new[fill * 3u + 0u] =
                    float_palette[center_index * 3u + 0u];
                float_palette_new[fill * 3u + 1u] =
                    float_palette[center_index * 3u + 1u];
                float_palette_new[fill * 3u + 2u] =
                    float_palette[center_index * 3u + 2u];
            }
            ++fill;
            ++source;
            if (source >= k) {
                source = 0u;
            }
        }
        sixel_allocator_free(allocator, palette);
        palette = new_palette;
        new_palette = NULL;
        if (float_palette_new != NULL) {
            sixel_allocator_free(allocator, float_palette);
            float_palette = float_palette_new;
            float_palette_new = NULL;
        }
        k = reqcolors;
    }

    status = SIXEL_OK;
    if (result != NULL) {
        *result = palette;
    } else {
        palette = NULL;
    }
    if (result_float32 != NULL) {
        if (float_palette != NULL) {
            *result_float32 = float_palette;
            float_palette = NULL;
        } else {
            *result_float32 = NULL;
        }
    }
    if (ncolors != NULL) {
        *ncolors = k;
    }

    export_stop = sixel_timer_now();
    (void)snprintf(log_detail,
                   sizeof(log_detail),
                   "colors=%u merge=%d",
                   k,
                   resolved_merge);
    sixel_palette_kmeans_log_finish(logger,
                                    job_export,
                                    engine_name,
                                    "palette/export",
                                    "export",
                                    log_detail);

end:
    sixel_sample_statistics_unref(statistics);
    if (telemetry != NULL) {
        double now;
        double init_span;
        double iterate_span;
        double merge_span;
        double export_span;

        now = sixel_timer_now();
        if (init_stop < wall_start) {
            init_stop = now;
        }
        if (iterate_stop < iterate_start) {
            iterate_stop = init_stop;
        }
        if (merge_stop < merge_start) {
            merge_stop = iterate_stop;
        }
        if (export_stop < export_start) {
            export_stop = now;
        }

        init_span = init_stop - wall_start;
        if (init_span < 0.0) {
            init_span = 0.0;
        }
        iterate_span = iterate_stop - iterate_start;
        if (iterate_span < 0.0) {
            iterate_span = 0.0;
        }
        merge_span = merge_stop - merge_start;
        if (merge_span < 0.0) {
            merge_span = 0.0;
        }
        export_span = export_stop - export_start;
        if (export_span < 0.0) {
            export_span = 0.0;
        }

        telemetry->init_ms = init_span * 1000.0;
        telemetry->iterate_ms = iterate_span * 1000.0;
        telemetry->merge_ms = merge_span * 1000.0;
        telemetry->export_ms = export_span * 1000.0;
        telemetry->iterate_count = lloyd_iterations;
        telemetry->merge_iterate_count = merge_iterations;
        telemetry->merge_mode = apply_merge ? resolved_merge
                                            : SIXEL_FINAL_MERGE_NONE;
    }

    if (status != SIXEL_OK && palette != NULL) {
        sixel_allocator_free(allocator, palette);
    }
    if (new_palette != NULL) {
        sixel_allocator_free(allocator, new_palette);
    }
    if (order != NULL) {
        sixel_allocator_free(allocator, order);
    }
    if (membership != NULL) {
        sixel_allocator_free(allocator, membership);
    }
    if (accum != NULL) {
        sixel_allocator_free(allocator, accum);
    }
    if (merge_weights != NULL) {
        sixel_allocator_free(allocator, merge_weights);
    }
    if (cluster_weights != NULL) {
        sixel_allocator_free(allocator, cluster_weights);
    }
    if (distance_cache != NULL) {
        sixel_allocator_free(allocator, distance_cache);
    }
    if (centers != NULL) {
        sixel_allocator_free(allocator, centers);
    }
    if (best_centers != NULL) {
        sixel_allocator_free(allocator, best_centers);
    }
    if (best_membership != NULL) {
        sixel_allocator_free(allocator, best_membership);
    }
    sixel_allocator_free(allocator, score_hints);
    if (bounds.upper_bounds != NULL) {
        sixel_allocator_free(allocator, bounds.upper_bounds);
    }
    if (bounds.lower_bounds != NULL) {
        sixel_allocator_free(allocator, bounds.lower_bounds);
    }
    if (bounds.elkan_lower_bounds != NULL) {
        sixel_allocator_free(allocator, bounds.elkan_lower_bounds);
    }
    if (bounds.half_center_dist != NULL) {
        sixel_allocator_free(allocator, bounds.half_center_dist);
    }
    if (bounds.half_center_matrix != NULL) {
        sixel_allocator_free(allocator, bounds.half_center_matrix);
    }
    if (bounds.yinyang_group_lower_bounds != NULL) {
        sixel_allocator_free(allocator, bounds.yinyang_group_lower_bounds);
    }
    if (bounds.yinyang_group_shift != NULL) {
        sixel_allocator_free(allocator, bounds.yinyang_group_shift);
    }
    if (bounds.yinyang_group_offsets != NULL) {
        sixel_allocator_free(allocator, bounds.yinyang_group_offsets);
    }
    if (bounds.yinyang_center_groups != NULL) {
        sixel_allocator_free(allocator, bounds.yinyang_center_groups);
    }
    if (bounds.center_shift != NULL) {
        sixel_allocator_free(allocator, bounds.center_shift);
    }
    if (bounds.center_prev != NULL) {
        sixel_allocator_free(allocator, bounds.center_prev);
    }
    if (samples != NULL) {
        sixel_allocator_free(allocator, samples);
    }
    sixel_kmeans_aabb_free(aabb, allocator);
    sixel_sample_stream_dispose(&sample_stream);
    sixel_weighted_point_set_dispose(&point_set);
    if (merge_sums != NULL) {
        sixel_allocator_free(allocator, merge_sums);
    }
    if (float_palette != NULL) {
        sixel_allocator_free(allocator, float_palette);
    }
    if (float_palette_new != NULL) {
        sixel_allocator_free(allocator, float_palette_new);
    }
    sixel_kmeans_override_lock_release(override_lock_acquired);
    return status;
}

/*
 * Public entry point used by palette.c.  The function wraps
 * build_palette_kmeans and writes the resulting palette into the provided
 * sixel_palette_t instance.  The exported interface therefore mirrors the
 * median-cut builder and keeps the orchestrator agnostic of
 * algorithm-specific memory juggling.
 */
typedef struct sixel_palette_kmeans_internal_request {
    sixel_palette_t *palette;
    unsigned char const *data;
    unsigned int length;
    int pixelformat;
    sixel_allocator_t *allocator;
    sixel_timeline_logger_t *logger;
    int *job_seq;
    char const *engine_name;
    int treat_input_as_float32;
    sixel_palette_telemetry_t *telemetry;
} sixel_palette_kmeans_internal_request_t;

static SIXELSTATUS
sixel_palette_build_kmeans_internal(
    sixel_palette_kmeans_internal_request_t const *request)
{
    SIXELSTATUS status;
    SIXELSTATUS build_status;
    sixel_palette_t *palette;
    unsigned char const *data;
    unsigned int length;
    int pixelformat;
    sixel_allocator_t *allocator;
    sixel_timeline_logger_t *logger;
    int *job_seq;
    char const *engine_name;
    int treat_input_as_float32;
    sixel_palette_telemetry_t *telemetry;
    sixel_allocator_t *work_allocator;
    unsigned char *entries;
    float *entries_float32;
    unsigned int ncolors;
    unsigned int origcolors;
    unsigned int input_depth;
    unsigned int entry_depth;
    int depth_result;
    size_t payload_size;
    int reversible_for_quantizer;
    sixel_palette_build_context_t *context;
    sixel_palette_kmeans_build_request_t build_request;

    status = SIXEL_BAD_ARGUMENT;
    build_status = SIXEL_FALSE;
    if (request == NULL) {
        return status;
    }
    palette = request->palette;
    data = request->data;
    length = request->length;
    pixelformat = request->pixelformat;
    allocator = request->allocator;
    logger = request->logger;
    job_seq = request->job_seq;
    engine_name = request->engine_name;
    treat_input_as_float32 = request->treat_input_as_float32;
    telemetry = request->telemetry;
    work_allocator = allocator;
    entries = NULL;
    entries_float32 = NULL;
    ncolors = 0u;
    origcolors = 0u;
    input_depth = 0u;
    entry_depth = 0u;
    depth_result = 0;
    payload_size = 0u;
    memset(&build_request, 0, sizeof(build_request));

    if (palette == NULL) {
        return status;
    }

    if (work_allocator == NULL) {
        work_allocator = SIXEL_PALETTE_STORAGE(palette)->allocator;
    }
    if (work_allocator == NULL) {
        return status;
    }

    depth_result = sixel_helper_compute_depth(pixelformat);
    if (depth_result <= 0) {
        sixel_helper_set_additional_message(
            "sixel_palette_build_kmeans: invalid pixel format depth.");
        return status;
    }
    input_depth = (unsigned int)depth_result;

    /*
     * Palette objects keep their 8bit representation in RGB triplets so the
     * downstream dithering code can continue using historical assumptions.
     * When the source pixels arrive as RGBFLOAT32 we stash the float copy
     * separately, therefore the entry depth always follows RGB888.
     */
    depth_result = sixel_helper_compute_depth(SIXEL_PIXELFORMAT_RGB888);
    if (depth_result <= 0) {
        sixel_helper_set_additional_message(
            "sixel_palette_build_kmeans: rgb888 depth lookup failed.");
        return status;
    }
    entry_depth = (unsigned int)depth_result;

    reversible_for_quantizer = SIXEL_PALETTE_CONTEXT(palette)->use_reversible;
    context = SIXEL_PALETTE_CONTEXT(palette);
    build_request.result = &entries;
    build_request.result_float32 = &entries_float32;
    build_request.data = data;
    build_request.length = length;
    build_request.depth = input_depth;
    build_request.reqcolors = SIXEL_PALETTE_STORAGE(palette)->requested_colors;
    build_request.ncolors = &ncolors;
    build_request.origcolors = &origcolors;
    build_request.quality_mode = SIXEL_PALETTE_CONTEXT(palette)->quality_mode;
    build_request.force_palette = SIXEL_PALETTE_CONTEXT(palette)->force_palette;
    build_request.gpu_policy = context->gpu_policy;
    build_request.use_reversible = reversible_for_quantizer;
    build_request.final_merge_mode = SIXEL_PALETTE_CONTEXT(palette)
        ->final_merge_mode;
    build_request.binning_state =
        context->attempt != NULL
            ? &context->attempt->binning
            : NULL;
    if (context->attempt != NULL) {
        build_request.construction_mask = context->attempt->construction_mask;
        build_request.construction_icc = context->attempt->construction_icc;
    }
    build_request.statistics = sixel_palette_sample_statistics_for(
        context->attempt, data, length, pixelformat);
    build_request.allocator = work_allocator;
    build_request.pixelformat = pixelformat;
    build_request.treat_input_as_float32 = treat_input_as_float32;
    build_request.logger = logger;
    build_request.job_seq = job_seq;
    build_request.engine_name = engine_name;
    build_request.telemetry = telemetry;
    build_status = build_palette_kmeans(&build_request);
    if (SIXEL_FAILED(build_status)) {
        status = build_status;
        goto end;
    }

    if (reversible_for_quantizer) {
        sixel_palette_snap_entries(entries, entries_float32,
                                   ncolors, pixelformat);
    }

    payload_size = (size_t)ncolors * (size_t)entry_depth;
    status = sixel_palette_resize(palette,
                                  ncolors,
                                  (int)entry_depth,
                                  work_allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (payload_size > 0u && SIXEL_PALETTE_STORAGE(palette)->entries != NULL) {
        memcpy(SIXEL_PALETTE_STORAGE(palette)->entries, entries, payload_size);
    }
    SIXEL_PALETTE_STORAGE(palette)->entry_count = ncolors;
    SIXEL_PALETTE_STORAGE(palette)->original_colors = origcolors;
    SIXEL_PALETTE_STORAGE(palette)->depth = (int)entry_depth;

    if (entries_float32 != NULL) {
        status = sixel_palette_set_entries_float32(
            palette,
            entries_float32,
            ncolors,
            (int)(3u * (unsigned int)sizeof(float)),
            work_allocator);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    } else {
        status = sixel_palette_set_entries_float32(palette,
                                                   NULL,
                                                   0u,
                                                   0,
                                                   work_allocator);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    status = SIXEL_OK;

end:
    if (entries != NULL) {
        sixel_allocator_free(work_allocator, entries);
    }
    if (entries_float32 != NULL) {
        sixel_allocator_free(work_allocator, entries_float32);
    }
    return status;
}

SIXELSTATUS
sixel_palette_build_kmeans(sixel_palette_t *palette,
                           unsigned char const *data,
                           unsigned int length,
                           int pixelformat,
                           sixel_allocator_t *allocator,
                           sixel_timeline_logger_t *logger,
                           int *job_seq,
                           char const *engine_name,
                           sixel_palette_telemetry_t *telemetry)
{
    sixel_palette_kmeans_internal_request_t request;

    request.palette = palette;
    request.data = (unsigned char const *)data;
    request.length = length;
    request.pixelformat = pixelformat;
    request.allocator = allocator;
    request.logger = logger;
    request.job_seq = job_seq;
    request.engine_name = engine_name;
    request.treat_input_as_float32 = 0;
    request.telemetry = telemetry;
    return sixel_palette_build_kmeans_internal(&request);
}

SIXELSTATUS
sixel_palette_build_kmeans_float32(sixel_palette_t *palette,
                                   float const *data,
                                   unsigned int length,
                                   int pixelformat,
                                   sixel_allocator_t *allocator,
                                   sixel_timeline_logger_t *logger,
                                   int *job_seq,
                                   char const *engine_name,
                                   sixel_palette_telemetry_t *telemetry)
{
    sixel_palette_kmeans_internal_request_t request;

    request.palette = palette;
    request.data = (unsigned char const *)data;
    request.length = length;
    request.pixelformat = pixelformat;
    request.allocator = allocator;
    request.logger = logger;
    request.job_seq = job_seq;
    request.engine_name = engine_name;
    request.treat_input_as_float32 = 1;
    request.telemetry = telemetry;
    return sixel_palette_build_kmeans_internal(&request);
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
