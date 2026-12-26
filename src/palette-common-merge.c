/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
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

/*
 * Shared final merge utilities for palette quantizers.  The helpers centralise
 * environment handling and the Ward refinement logic so palette-heckbert.c,
 * palette-kmeans.c, and palette.c can share a consistent implementation
 * without depending on each other's internals.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "allocator.h"
#include "pixelformat.h"
#include "loader-common.h"
#include "options.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "palette-kmeans.h"
#include "pthread-once.h"
#include "status.h"


#if defined(SIXEL_DISABLE_TLS)
# define SIXEL_TLS
# define SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE 0
#else
#if defined(_MSC_VER)
# define SIXEL_TLS __declspec(thread)
# define SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE 1
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L \
    && !defined(__PCC__)
# define SIXEL_TLS _Thread_local
# define SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE 1
#elif (defined(__GNUC__) || defined(__clang__)) && !defined(__PCC__)
# define SIXEL_TLS __thread
# define SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE 1
#else
# define SIXEL_TLS
# define SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE 0
#endif
#endif

static SIXEL_TLS int sixel_kmeans_threshold_override_enabled = 0;
static SIXEL_TLS double sixel_kmeans_threshold_override_value = 0.125;
static SIXEL_TLS int sixel_kmeans_iter_max_override_enabled = 0;
static SIXEL_TLS unsigned int sixel_kmeans_iter_max_override_value = 20u;
static SIXEL_TLS int sixel_final_merge_target_factor_override_enabled = 0;
static SIXEL_TLS double sixel_final_merge_target_factor_override_value = 1.81;
static SIXEL_TLS int sixel_final_merge_lloyd_override_enabled = 0;
static SIXEL_TLS unsigned int sixel_final_merge_lloyd_override_value = 3u;
static SIXEL_TLS int sixel_final_merge_channel_factor_override_enabled = 0;
static SIXEL_TLS double sixel_final_merge_channel_factor_override_value
    = 1.0 / 3.0;

#undef SIXEL_TLS

static float env_final_merge_target_factor = 1.81f;
static unsigned int env_final_merge_additional_lloyd = 3u;
static unsigned int env_kmeans_iter_max = 20u;
static double env_kmeans_threshold = 0.125;
static double env_final_merge_channel_factor_l = 1.0 / 3.0;
static int env_final_merge_additional_lloyd_overridden = 0;
static int env_final_merge_env_loaded = 0;

#if SIXEL_ENABLE_THREADS
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
#  if !defined(UNICODE)
#   define UNICODE
#  endif
#  if !defined(_UNICODE)
#   define _UNICODE
#  endif
#  if !defined(WIN32_LEAN_AND_MEAN)
#   define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
static CRITICAL_SECTION sixel_final_merge_env_mutex;
static INIT_ONCE sixel_final_merge_env_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK
sixel_final_merge_env_lock_init_once(PINIT_ONCE once,
                                     PVOID parameter,
                                     PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;

    InitializeCriticalSection(&sixel_final_merge_env_mutex);
    return TRUE;
}
# else
#  include <pthread.h>
/*
 * Avoid static struct initializers so Cosmopolitan/pcc builds do not trigger
 * -Wmissing-field-initializers on pthread internals.
 */
static pthread_mutex_t sixel_final_merge_env_mutex;
SIXEL_PTHREAD_ONCE_DECLARE(sixel_final_merge_env_mutex_once);
static int sixel_final_merge_env_mutex_ready = 0;

static void
sixel_final_merge_env_lock_init_once(void)
{
    int rc;

    rc = pthread_mutex_init(&sixel_final_merge_env_mutex, NULL);
    if (rc == 0) {
        sixel_final_merge_env_mutex_ready = 1;
    }
}
# endif
#endif

static int
sixel_final_merge_env_lock_acquire(void)
{
#if SIXEL_ENABLE_THREADS
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
    BOOL initialized;

    initialized = InitOnceExecuteOnce(&sixel_final_merge_env_once,
                                      sixel_final_merge_env_lock_init_once,
                                      NULL,
                                      NULL);
    if (!initialized) {
        return 0;
    }
    EnterCriticalSection(&sixel_final_merge_env_mutex);
    return 1;
# else
    int rc;
    int once_status;

    once_status = pthread_once(&sixel_final_merge_env_mutex_once,
                               sixel_final_merge_env_lock_init_once);
    if (once_status != 0 || !sixel_final_merge_env_mutex_ready) {
        return 0;
    }

    rc = pthread_mutex_lock(&sixel_final_merge_env_mutex);
    if (rc != 0) {
        return 0;
    }
    return 1;
# endif
#else
    return 0;
#endif
}

static void
sixel_final_merge_env_lock_release(int acquired)
{
    if (acquired == 0) {
        return;
    }
#if SIXEL_ENABLE_THREADS
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
    LeaveCriticalSection(&sixel_final_merge_env_mutex);
# else
    if (!sixel_final_merge_env_mutex_ready) {
        return;
    }
    (void)pthread_mutex_unlock(&sixel_final_merge_env_mutex);
# endif
#endif
}

int
sixel_palette_option_cache(int *loaded, void *cached, void *value,
                           size_t size, int publish)
{
    int acquired;
    int available;

    acquired = sixel_final_merge_env_lock_acquire();
#if SIXEL_ENABLE_THREADS
    if (!acquired) {
        return 0;
    }
#endif
    /* Parsing happens outside this lock. Publish the value before the ready
     * flag, and copy the winner back to every concurrent first caller.
     * Never inspect shared cache storage if lock initialization fails. */
    if (!*loaded && publish) {
        memcpy(cached, value, size);
        *loaded = 1;
    }
    available = *loaded;
    if (available) {
        memcpy(value, cached, size);
    }
    sixel_final_merge_env_lock_release(acquired);
    return available;
}

/*
 * Reuse the environment lock when TLS is unavailable.  In that configuration
 * override storage degrades to process globals and requires serialization.
 */
static int
sixel_final_merge_override_lock_acquire(void)
{
#if SIXEL_ENABLE_THREADS && !SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE
    return sixel_final_merge_env_lock_acquire();
#else
    return 0;
#endif
}

static void
sixel_final_merge_override_lock_release(int acquired)
{
#if SIXEL_ENABLE_THREADS && !SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE
    sixel_final_merge_env_lock_release(acquired);
#else
    (void)acquired;
#endif
}

#undef SIXEL_FINAL_MERGE_OVERRIDE_TLS_AVAILABLE

/*
 * Internal statistics accumulator used while clustering provisional
 * palette entries.  The tuple stores RGB centroids along with the
 * aggregate weight gathered during histogram analysis.
 */
struct sixel_final_merge_cluster {
    double r;
    double g;
    double b;
    double count;
    sixel_palette_rep_stats_t *stats;
};

/* Merge auxiliary statistics in the same tree as the weighted centers. */
static void
sixel_final_merge_rep_stats(sixel_palette_rep_stats_t *lhs,
                            sixel_palette_rep_stats_t const *rhs)
{
    unsigned int plane;

    if (lhs == NULL || rhs == NULL || rhs->colors == 0u) {
        return;
    }
    if (lhs->colors == 0u) {
        *lhs = *rhs;
        return;
    }
    lhs->colors += rhs->colors;
    for (plane = 0u; plane < 4u; ++plane) {
        lhs->sums[plane] += rhs->sums[plane];
        if (rhs->min[plane] < lhs->min[plane]) {
            lhs->min[plane] = rhs->min[plane];
        }
        if (rhs->max[plane] > lhs->max[plane]) {
            lhs->max[plane] = rhs->max[plane];
        }
    }
}

static double
sixel_final_merge_distance_sq(sixel_final_merge_cluster_t const *lhs,
                              sixel_final_merge_cluster_t const *rhs,
                              int pixelformat,
                              int use_lab_weight);
static int sixel_final_merge_is_lab_colorspace(int pixelformat);
static void sixel_final_merge_clusters(sixel_final_merge_cluster_t *clusters,
                                       int nclusters,
                                       int target_k,
                                       int merge_mode,
                                       int use_reversible,
                                       int pixelformat,
                                       int gpu_policy);
static double sixel_final_merge_ward_pair_cost(
    sixel_final_merge_cluster_t const *lhs,
    sixel_final_merge_cluster_t const *rhs,
    int pixelformat);
static void
sixel_final_merge_ward_refresh_row(double const *cost_matrix,
                                   unsigned char const *active_map,
                                   size_t nclusters_u,
                                   int nclusters,
                                   int row,
                                   int *best_index,
                                   double *best_cost);
static int sixel_final_merge_ward_matrix(sixel_final_merge_cluster_t *clusters,
                                         int nclusters,
                                         int target_k,
                                         int pixelformat);
static void sixel_final_merge_ward(sixel_final_merge_cluster_t *clusters,
                                   int nclusters,
                                   int target_k,
                                   int use_reversible,
                                   int pixelformat);

/*
 * Resolve auto merge requests.  The ladder clarifies the mapping:
 *
 *   AUTO -> NONE
 *   NONE -> NONE
 *   WARD -> WARD
 *
 * The default behaviour therefore leaves post-merge reduction disabled unless
 * the caller explicitly opts in.
 */
int
sixel_resolve_final_merge_mode(int final_merge_mode)
{
    int resolved;

    resolved = final_merge_mode;
    if (resolved == SIXEL_FINAL_MERGE_AUTO) {
        resolved = SIXEL_FINAL_MERGE_NONE;
    }

    return resolved;
}

/*
 * Inspect palette environment overrides exactly once so both the median-cut
 * and k-means pipelines see the same runtime configuration.
 */
void
sixel_final_merge_load_env(void)
{
    int lock_acquired;
    unsigned int registered_uint;
    double registered_double;

    lock_acquired = 0;
    registered_uint = 0u;
    registered_double = 0.0;
    lock_acquired = sixel_final_merge_env_lock_acquire();
    if (env_final_merge_env_loaded) {
        sixel_final_merge_env_lock_release(lock_acquired);
        return;
    }
    env_final_merge_env_loaded = 1;

    if (sixel_option_resolve_registered_double_binding(
            SIXEL_OPTION_SCHEMA_MERGE_POLICY,
            NULL,
            SIXEL_SUBOPTION_BINDING_ID_2(
                merge_policy_oversplit,
                merge_policy_oversplit_override),
            &registered_double)) {
        env_final_merge_target_factor = (float)registered_double;
    }

    if (sixel_option_resolve_registered_uint_binding(
            SIXEL_OPTION_SCHEMA_MERGE_POLICY,
            NULL,
            SIXEL_SUBOPTION_BINDING_ID_2(
                merge_policy_lloyd,
                merge_policy_lloyd_override),
            &registered_uint)) {
        env_final_merge_additional_lloyd = registered_uint;
        env_final_merge_additional_lloyd_overridden = 1;
    }

    if (sixel_option_resolve_registered_uint_binding(
            SIXEL_OPTION_SCHEMA_QUANTIZE_MODEL,
            "kmeans",
            SIXEL_SUBOPTION_BINDING_ID_2(
                quantize_model_kmeans_iter_max,
                quantize_model_kmeans_iter_max_override),
            &registered_uint)) {
        env_kmeans_iter_max = registered_uint;
    }

    if (sixel_option_resolve_registered_double_binding(
            SIXEL_OPTION_SCHEMA_QUANTIZE_MODEL,
            "kmeans",
            SIXEL_SUBOPTION_BINDING_ID_2(
                quantize_model_kmeans_threshold,
                quantize_model_kmeans_threshold_override),
            &registered_double)) {
        env_kmeans_threshold = registered_double;
    }
    if (sixel_option_resolve_registered_double_binding(
            SIXEL_OPTION_SCHEMA_MERGE_POLICY,
            NULL,
            SIXEL_SUBOPTION_BINDING_ID_2(
                merge_policy_channel_factor_l,
                merge_policy_channel_factor_l_override),
            &registered_double)) {
        env_final_merge_channel_factor_l = registered_double;
    }
    sixel_final_merge_env_lock_release(lock_acquired);
}

void
sixel_set_final_merge_channel_factor_override(int enabled,
                                              double factor)
{
    sixel_final_merge_channel_factor_override_enabled = enabled != 0;
    sixel_final_merge_channel_factor_override_value = factor;
    if (!enabled) {
        return;
    }
    sixel_trace_topic_message(
        "palette_contract",
        "LSXMRG1|channel_l=%.17g",
        factor);
}

/*
 * Provide accessor functions for k-means tuning knobs.  The helpers guarantee
 * that environment overrides are processed exactly once before the values are
 * observed by palette-kmeans.c.
 */
unsigned int
sixel_palette_kmeans_iter_max(void)
{
    unsigned int override_iter_max;
    int override_enabled;
    int lock_acquired;

    override_iter_max = 0u;
    override_enabled = 0;
    lock_acquired = sixel_final_merge_override_lock_acquire();
    override_enabled = sixel_kmeans_iter_max_override_enabled;
    override_iter_max = sixel_kmeans_iter_max_override_value;
    sixel_final_merge_override_lock_release(lock_acquired);

    if (override_enabled) {
        if (override_iter_max < 1u) {
            return 1u;
        }
        if (override_iter_max > 100u) {
            return 100u;
        }
        return override_iter_max;
    }

    sixel_final_merge_load_env();

    return env_kmeans_iter_max;
}

void
sixel_set_kmeans_iter_max_override(int enabled,
                                   unsigned int iter_max)
{
    int lock_acquired;

    lock_acquired = sixel_final_merge_override_lock_acquire();
    sixel_kmeans_iter_max_override_enabled = enabled ? 1 : 0;
    sixel_kmeans_iter_max_override_value = iter_max;
    sixel_final_merge_override_lock_release(lock_acquired);
}

void
sixel_set_kmeans_threshold_override(int enabled,
                                   double threshold)
{
    int lock_acquired;

    lock_acquired = sixel_final_merge_override_lock_acquire();
    sixel_kmeans_threshold_override_enabled = enabled ? 1 : 0;
    sixel_kmeans_threshold_override_value = threshold;
    sixel_final_merge_override_lock_release(lock_acquired);
}

double
sixel_palette_kmeans_threshold(void)
{
    double override_threshold;
    int override_enabled;
    int lock_acquired;

    override_threshold = 0.0;
    override_enabled = 0;
    lock_acquired = sixel_final_merge_override_lock_acquire();
    override_enabled = sixel_kmeans_threshold_override_enabled;
    override_threshold = sixel_kmeans_threshold_override_value;
    sixel_final_merge_override_lock_release(lock_acquired);

    if (override_enabled) {
        return override_threshold;
    }

    sixel_final_merge_load_env();

    return env_kmeans_threshold;
}

void
sixel_set_final_merge_target_factor_override(int enabled,
                                             double factor)
{
    int lock_acquired;

    lock_acquired = sixel_final_merge_override_lock_acquire();
    sixel_final_merge_target_factor_override_enabled = enabled ? 1 : 0;
    sixel_final_merge_target_factor_override_value = factor;
    sixel_final_merge_override_lock_release(lock_acquired);
    if (enabled) {
        sixel_trace_topic_message(
            "palette_contract",
            "LSXMRG1|oversplit=%.17g",
            factor);
    }
}

void
sixel_set_final_merge_lloyd_iterations_override(int enabled,
                                                unsigned int iterations)
{
    int lock_acquired;

    lock_acquired = sixel_final_merge_override_lock_acquire();
    sixel_final_merge_lloyd_override_enabled = enabled ? 1 : 0;
    sixel_final_merge_lloyd_override_value = iterations;
    sixel_final_merge_override_lock_release(lock_acquired);
    if (enabled) {
        sixel_trace_topic_message(
            "palette_contract",
            "LSXMRG1|lloyd=%u",
            iterations);
    }
}

unsigned int
sixel_final_merge_lloyd_iterations(int merge_mode)
{
    unsigned int override_iterations;
    int override_enabled;
    int lock_acquired;

    (void)merge_mode;

    override_iterations = 0u;
    override_enabled = 0;
    lock_acquired = sixel_final_merge_override_lock_acquire();
    override_enabled = sixel_final_merge_lloyd_override_enabled;
    override_iterations = sixel_final_merge_lloyd_override_value;
    sixel_final_merge_override_lock_release(lock_acquired);

    if (override_enabled) {
        if (override_iterations > 30u) {
            return 30u;
        }
        return override_iterations;
    }

    sixel_final_merge_load_env();
    if (env_final_merge_additional_lloyd_overridden) {
        return env_final_merge_additional_lloyd;
    }

    return 3u;
}

static double
sixel_final_merge_ward_lightness_weight(void)
{
    sixel_final_merge_load_env();
    return sixel_final_merge_channel_factor_override_enabled
        ? sixel_final_merge_channel_factor_override_value
        : env_final_merge_channel_factor_l;
}

static double
sixel_final_merge_distance_sq(sixel_final_merge_cluster_t const *lhs,
                              sixel_final_merge_cluster_t const *rhs,
                              int pixelformat,
                              int use_lab_weight)
{
    double dr;
    double dg;
    double db;
    double channel_factor;
    double chroma_weight;
    double distance;
    int lab_family;

    dr = 0.0;
    dg = 0.0;
    db = 0.0;
    channel_factor = 0.0;
    chroma_weight = 0.0;
    distance = 0.0;
    lab_family = 0;
    if (lhs == NULL || rhs == NULL) {
        return 0.0;
    }
    dr = lhs->r - rhs->r;
    dg = lhs->g - rhs->g;
    db = lhs->b - rhs->b;
    if (use_lab_weight) {
        lab_family = sixel_final_merge_is_lab_colorspace(pixelformat);
    }
    if (use_lab_weight && lab_family) {
        channel_factor = sixel_final_merge_ward_lightness_weight();
        chroma_weight = 1.0 - channel_factor;
        distance = channel_factor * dr * dr
                   + chroma_weight * 0.5 * dg * dg
                   + chroma_weight * 0.5 * db * db;
    } else {
        distance = dr * dr + dg * dg + db * db;
    }

    return distance;
}

static int
sixel_final_merge_is_lab_colorspace(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_OKLABFLOAT32:
    case SIXEL_PIXELFORMAT_CIELABFLOAT32:
    case SIXEL_PIXELFORMAT_DIN99DFLOAT32:
        return 1;
    default:
        return 0;
    }
}

/* Only an explicit destination snap may move merge representatives. The
 * pair cache is built/refreshed after this operation in both Ward engines. */
static void
sixel_final_merge_snap_cluster(sixel_final_merge_cluster_t *cluster,
    int pixelformat, enum sixel_palette_snap_stage stage)
{
    double components[3];

    if (!sixel_palette_snap_destination_active() || cluster->count <= 0.0) {
        return;
    }
    components[0] = cluster->r;
    components[1] = cluster->g;
    components[2] = cluster->b;
    sixel_palette_snap_scaled_triple(components, pixelformat, stage);
    cluster->r = components[0];
    cluster->g = components[1];
    cluster->b = components[2];
}

static void
sixel_final_merge_ward_join(sixel_final_merge_cluster_t *clusters,
    int best_i, int best_j, int pixelformat)
{
    double wi, wj, merged_weight;
    sixel_final_merge_cluster_t merged;

    wi = clusters[best_i].count;
    wj = clusters[best_j].count;
    merged_weight = wi + wj;
    if (merged_weight <= 0.0) {
        merged_weight = 1.0;
    }
    merged.count = merged_weight;
    merged.r = (clusters[best_i].r * wi + clusters[best_j].r * wj)
        / merged_weight;
    merged.g = (clusters[best_i].g * wi + clusters[best_j].g * wj)
        / merged_weight;
    merged.b = (clusters[best_i].b * wi + clusters[best_j].b * wj)
        / merged_weight;
    sixel_final_merge_snap_cluster(&merged, pixelformat,
        SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_ITER);
    merged.stats = clusters[best_i].stats;
    sixel_final_merge_rep_stats(merged.stats, clusters[best_j].stats);
    clusters[best_i] = merged;
    clusters[best_j].count = 0.0;
    clusters[best_j].r = 0.0;
    clusters[best_j].g = 0.0;
    clusters[best_j].b = 0.0;
}

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
/* Only pair selection uses FP32. Validate the entire tree before replaying
 * it in FP64 with the same statistics as the CPU solver. */
static int
sixel_final_merge_ward_gpu(sixel_final_merge_cluster_t *clusters,
    int count, int target, int pixelformat, int gpu_policy)
{
    float inputs[4u * SIXEL_WARD_MAX_CLUSTERS];
    sixel_ward_pair_t pairs[SIXEL_WARD_MAX_CLUSTERS];
    unsigned char active[SIXEL_WARD_MAX_CLUSTERS];
    sixel_final_merge_cluster_t const *cluster;
    double weight, min_weight, lower, upper, lightness, chroma;
    int i, merges, occupied, ok, fp32;
    uint16_t kept, removed;
#if defined(HAVE_METAL)
    static char const backend[] = "metal";
#else
    static char const backend[] = "vulkan";
#endif

    /* Both device solvers operate on float4 centroids and populations.
     * Keep native inputs opt-in until the automatic floor is calibrated. */
    fp32 = SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat) &&
        (gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         gpu_policy == SIXEL_GPU_POLICY_OFFLOAD);
    if (gpu_policy == SIXEL_GPU_POLICY_OFF ||
            (!fp32 && pixelformat != SIXEL_PIXELFORMAT_RGB888) ||
            sixel_palette_snap_destination_active() ||
            target < 1 || count <= target ||
            (unsigned int)count > SIXEL_WARD_MAX_CLUSTERS)
        return 0;
    /* A cold pipeline or a small matrix does not amortize this submission. */
    if (gpu_policy == SIXEL_GPU_POLICY_AUTO) {
        if (count < 384)
            return 0;
#if defined(HAVE_METAL)
        if (!sixel_ward_metal_is_ready())
#else
        if (!sixel_ward_vulkan_is_ready((unsigned int)count))
#endif
            return 0;
    }
    occupied = 0;
    weight = 0.0;
    min_weight = DBL_MAX;
    lower = fp32 ? -1024.0 : 0.0;
    upper = fp32 ? 1024.0 : 255.0;
    lightness = 1.0;
    chroma = 1.0;
    if (fp32 && sixel_final_merge_is_lab_colorspace(pixelformat)) {
        /* A linear scale commutes with centroid updates and gives the
         * Euclidean shader the CPU's weighted Lab-family distance. */
        lightness = sixel_final_merge_ward_lightness_weight();
        chroma = sqrt((1.0 - lightness) * 0.5);
        lightness = sqrt(lightness);
    }
    memset(inputs, 0, 4u * (size_t)count * sizeof(*inputs));
    for (i = 0; i < count; ++i) {
        cluster = clusters + i;
        active[i] = cluster->count > 0.0;
        if (!active[i])
            continue;
        /* The byte solver requires integral populations. The native path
         * keeps fractional populations and limits their dynamic range so
         * a small positive cluster is not lost in FP32 accumulation. */
        weight += cluster->count;
        if (!isfinite(weight) || weight > 16777216.0 ||
                (fp32 ? cluster->count < 0x1p-16 :
                    floor(cluster->count) != cluster->count) ||
                !(cluster->r >= lower && cluster->r <= upper) ||
                !(cluster->g >= lower && cluster->g <= upper) ||
                !(cluster->b >= lower && cluster->b <= upper))
            return 0;
        if (cluster->count < min_weight)
            min_weight = cluster->count;
        inputs[4 * i] = (float)(cluster->r * lightness);
        inputs[4 * i + 1] = (float)(cluster->g * chroma);
        inputs[4 * i + 2] = (float)(cluster->b * chroma);
        inputs[4 * i + 3] = (float)cluster->count;
        ++occupied;
    }
    merges = occupied - target;
    if (merges <= 0 || (gpu_policy == SIXEL_GPU_POLICY_AUTO && merges < 64) ||
            (fp32 && weight / min_weight > 16777216.0))
        return 0;
#if defined(HAVE_METAL)
    ok = sixel_ward_metal_pairs(inputs, (unsigned int)count,
        (unsigned int)merges, pairs);
#else
    ok = sixel_ward_vulkan_pairs(inputs, (unsigned int)count,
        (unsigned int)merges, pairs);
#endif
    if (!ok)
        return 0;
    for (i = 0; i < merges; ++i) {
        kept = pairs[i].kept;
        removed = pairs[i].removed;
        if (kept >= removed || removed >= (unsigned int)count ||
                !active[kept] || !active[removed])
            return 0;
        active[removed] = 0;
    }
    for (i = 0; i < merges; ++i) {
        sixel_final_merge_ward_join(clusters, pairs[i].kept,
            pairs[i].removed, pixelformat);
    }
    sixel_trace_topic_message("palette_contract",
        "LSXWARD1|backend=%s|clusters=%d|target=%d|merges=%d|precision=%s",
        backend, count, target, merges, fp32 ? "fp32" : "8bit");
    return 1;
}
#endif

static void
sixel_final_merge_clusters(sixel_final_merge_cluster_t *clusters,
                           int nclusters,
                           int target_k,
                           int merge_mode,
                           int use_reversible,
                           int pixelformat,
                           int gpu_policy)
{
    int index;

#if !defined(HAVE_METAL) && !defined(HAVE_VULKAN)
    (void)gpu_policy;
#endif

    if (clusters == NULL || nclusters <= 0) {
        return;
    }
    if (use_reversible) {
        for (index = 0; index < nclusters; ++index) {
            sixel_final_merge_snap_cluster(clusters + index, pixelformat,
                SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_PRE);
        }
    }
    switch (merge_mode) {
    case SIXEL_FINAL_MERGE_DISPATCH_WARD:
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
        if (sixel_final_merge_ward_gpu(clusters, nclusters, target_k,
                pixelformat, gpu_policy))
            break;
#endif
        sixel_final_merge_ward(
            clusters, nclusters, target_k, use_reversible, pixelformat);
        break;
    case SIXEL_FINAL_MERGE_DISPATCH_NONE:
    default:
        break;
    }
}

static void
sixel_final_merge_ward(sixel_final_merge_cluster_t *clusters,
                       int nclusters,
                       int target_k,
                       int use_reversible,
                       int pixelformat)
{
    int desired;
    int i;
    int j;
    int k;
    int best_i;
    int best_j;
    int active;
    double wi;
    double wj;
    double merged_weight;
    double cost;
    double distance_sq;

    (void)use_reversible;
    desired = target_k;
    i = 0;
    j = 0;
    k = 0;
    best_i = -1;
    best_j = -1;
    active = 0;
    wi = 0.0;
    wj = 0.0;
    merged_weight = 0.0;
    cost = 0.0;
    distance_sq = 0.0;
    if (clusters == NULL || nclusters <= 0) {
        return;
    }
    if (sixel_final_merge_ward_matrix(
            clusters, nclusters, target_k, pixelformat)) {
        return;
    }
    if (desired < 1) {
        desired = 1;
    }
    for (i = 0; i < nclusters; ++i) {
        if (clusters[i].count > 0.0) {
            ++active;
        }
    }
    if (active <= desired) {
        /* Positive clusters need not occupy a contiguous prefix. The
         * caller compacts them after either Ward implementation returns. */
        return;
    }
    while (active > desired) {
        best_i = -1;
        best_j = -1;
        cost = DBL_MAX;
        for (i = 0; i < nclusters; ++i) {
            wi = clusters[i].count;
            if (wi <= 0.0) {
                continue;
            }
            for (j = i + 1; j < nclusters; ++j) {
                wj = clusters[j].count;
                if (wj <= 0.0) {
                    continue;
                }
                distance_sq = sixel_final_merge_distance_sq(
                    &clusters[i], &clusters[j], pixelformat, 1);
                merged_weight = wi + wj;
                if (merged_weight <= 0.0) {
                    continue;
                }
                distance_sq *= wi * wj / merged_weight;
                if (distance_sq < cost) {
                    cost = distance_sq;
                    best_i = i;
                    best_j = j;
                }
            }
        }
        if (best_i < 0 || best_j < 0) {
            break;
        }
        sixel_final_merge_ward_join(clusters, best_i, best_j, pixelformat);
        --active;
    }
    for (k = 0; k < nclusters; ++k) {
        if (clusters[k].count <= 0.0) {
            clusters[k].r = 0.0;
            clusters[k].g = 0.0;
            clusters[k].b = 0.0;
        }
    }

    (void)use_reversible;
    (void)pixelformat;
}

/*
 * Compute Ward merge cost for one cluster pair.  DBL_MAX marks pairs that are
 * not mergeable and keeps selection logic simple in both fast and fallback
 * paths.
 */
static double
sixel_final_merge_ward_pair_cost(sixel_final_merge_cluster_t const *lhs,
                                 sixel_final_merge_cluster_t const *rhs,
                                 int pixelformat)
{
    double wi;
    double wj;
    double merged_weight;
    double distance_sq;

    wi = 0.0;
    wj = 0.0;
    merged_weight = 0.0;
    distance_sq = 0.0;
    if (lhs == NULL || rhs == NULL) {
        return DBL_MAX;
    }
    wi = lhs->count;
    wj = rhs->count;
    if (wi <= 0.0 || wj <= 0.0) {
        return DBL_MAX;
    }
    merged_weight = wi + wj;
    if (merged_weight <= 0.0) {
        return DBL_MAX;
    }
    distance_sq = sixel_final_merge_distance_sq(lhs, rhs, pixelformat, 1);
    distance_sq *= wi * wj / merged_weight;

    return distance_sq;
}

/*
 * Refresh the minimum-cost partner for one row in the Ward distance matrix.
 * Callers can reuse the cached row minima to avoid scanning all pairs each
 * merge step.
 */
static void
sixel_final_merge_ward_refresh_row(double const *cost_matrix,
                                   unsigned char const *active_map,
                                   size_t nclusters_u,
                                   int nclusters,
                                   int row,
                                   int *best_index,
                                   double *best_cost)
{
    int col;
    size_t row_base;
    double cost;
    double min_cost;
    int min_index;

    col = 0;
    row_base = 0u;
    cost = 0.0;
    min_cost = DBL_MAX;
    min_index = -1;
    if (cost_matrix == NULL || active_map == NULL || best_index == NULL
            || best_cost == NULL || nclusters <= 0 || row < 0
            || row >= nclusters || active_map[(size_t)row] == 0u) {
        if (best_index != NULL) {
            *best_index = -1;
        }
        if (best_cost != NULL) {
            *best_cost = DBL_MAX;
        }
        return;
    }
    row_base = (size_t)row * nclusters_u;
    for (col = 0; col < nclusters; ++col) {
        if (col == row || active_map[(size_t)col] == 0u) {
            continue;
        }
        cost = cost_matrix[row_base + (size_t)col];
        if (cost < min_cost) {
            min_cost = cost;
            min_index = col;
        }
    }
    *best_index = min_index;
    *best_cost = min_cost;
}

/*
 * Fast Ward path:
 *
 *   - cache pairwise merge costs in a dense matrix;
 *   - after each merge, update only pairs touching the merged cluster.
 *
 * This removes repeated full distance recomputation while preserving merge
 * order.  When allocation fails, caller falls back to the legacy scan.
 */
static int
sixel_final_merge_ward_matrix(sixel_final_merge_cluster_t *clusters,
                              int nclusters,
                              int target_k,
                              int pixelformat)
{
    int desired;
    int active;
    int i;
    int j;
    int k;
    int best_i;
    int best_j;
    int row_peer;
    double best_cost;
    double cost;
    double new_cost;
    size_t nclusters_u;
    size_t matrix_cells;
    size_t row_base;
    unsigned char *active_map;
    double *cost_matrix;
    int *row_best_index;
    double *row_best_cost;

    desired = target_k;
    active = 0;
    i = 0;
    j = 0;
    k = 0;
    best_i = -1;
    best_j = -1;
    row_peer = -1;
    best_cost = DBL_MAX;
    cost = 0.0;
    new_cost = 0.0;
    nclusters_u = 0u;
    matrix_cells = 0u;
    row_base = 0u;
    active_map = NULL;
    cost_matrix = NULL;
    row_best_index = NULL;
    row_best_cost = NULL;
    if (clusters == NULL || nclusters <= 0) {
        return 1;
    }
    if (desired < 1) {
        desired = 1;
    }
    nclusters_u = (size_t)nclusters;
    if (nclusters_u > SIZE_MAX / nclusters_u) {
        return 0;
    }
    matrix_cells = nclusters_u * nclusters_u;
    if (matrix_cells > SIZE_MAX / sizeof(double)) {
        return 0;
    }
    if (nclusters_u > SIZE_MAX / sizeof(int)) {
        return 0;
    }
    if (nclusters_u > SIZE_MAX / sizeof(double)) {
        return 0;
    }

    active_map = (unsigned char *)malloc(nclusters_u * sizeof(unsigned char));
    if (active_map == NULL) {
        return 0;
    }
    cost_matrix = (double *)malloc(matrix_cells * sizeof(double));
    if (cost_matrix == NULL) {
        free(active_map);
        return 0;
    }
    row_best_index = (int *)malloc(nclusters_u * sizeof(int));
    if (row_best_index == NULL) {
        free(cost_matrix);
        free(active_map);
        return 0;
    }
    row_best_cost = (double *)malloc(nclusters_u * sizeof(double));
    if (row_best_cost == NULL) {
        free(row_best_index);
        free(cost_matrix);
        free(active_map);
        return 0;
    }

    for (i = 0; i < nclusters; ++i) {
        active_map[(size_t)i] = (clusters[i].count > 0.0) ? 1u : 0u;
        if (active_map[(size_t)i] != 0u) {
            ++active;
        }
        row_base = (size_t)i * nclusters_u;
        for (j = 0; j < nclusters; ++j) {
            cost_matrix[row_base + (size_t)j] = DBL_MAX;
        }
        row_best_index[(size_t)i] = -1;
        row_best_cost[(size_t)i] = DBL_MAX;
    }

    if (active <= desired) {
        for (i = 0; i < nclusters; ++i) {
            if (clusters[i].count <= 0.0) {
                clusters[i].r = 0.0;
                clusters[i].g = 0.0;
                clusters[i].b = 0.0;
            }
        }
        free(row_best_cost);
        free(row_best_index);
        free(cost_matrix);
        free(active_map);
        return 1;
    }

    for (i = 0; i < nclusters; ++i) {
        if (active_map[(size_t)i] == 0u) {
            continue;
        }
        row_base = (size_t)i * nclusters_u;
        for (j = i + 1; j < nclusters; ++j) {
            if (active_map[(size_t)j] == 0u) {
                continue;
            }
            cost = sixel_final_merge_ward_pair_cost(
                &clusters[i], &clusters[j], pixelformat);
            cost_matrix[row_base + (size_t)j] = cost;
            cost_matrix[(size_t)j * nclusters_u + (size_t)i] = cost;
        }
    }
    for (i = 0; i < nclusters; ++i) {
        if (active_map[(size_t)i] == 0u) {
            continue;
        }
        sixel_final_merge_ward_refresh_row(cost_matrix,
                                           active_map,
                                           nclusters_u,
                                           nclusters,
                                           i,
                                           &row_best_index[(size_t)i],
                                           &row_best_cost[(size_t)i]);
    }

    while (active > desired) {
        best_i = -1;
        best_j = -1;
        best_cost = DBL_MAX;
        for (i = 0; i < nclusters; ++i) {
            if (active_map[(size_t)i] == 0u) {
                continue;
            }
            row_peer = row_best_index[(size_t)i];
            if (row_peer < 0 || row_peer >= nclusters
                    || row_peer == i
                    || active_map[(size_t)row_peer] == 0u) {
                sixel_final_merge_ward_refresh_row(
                    cost_matrix,
                    active_map,
                    nclusters_u,
                    nclusters,
                    i,
                    &row_best_index[(size_t)i],
                    &row_best_cost[(size_t)i]);
                row_peer = row_best_index[(size_t)i];
            }
            if (row_peer >= 0 && row_best_cost[(size_t)i] < best_cost) {
                best_cost = row_best_cost[(size_t)i];
                best_i = i;
                best_j = row_peer;
            }
        }
        if (best_i < 0 || best_j < 0) {
            break;
        }
        if (best_j < best_i) {
            k = best_i;
            best_i = best_j;
            best_j = k;
        }

        sixel_final_merge_ward_join(clusters, best_i, best_j, pixelformat);
        active_map[(size_t)best_j] = 0u;
        row_best_index[(size_t)best_j] = -1;
        row_best_cost[(size_t)best_j] = DBL_MAX;
        --active;

        row_base = (size_t)best_j * nclusters_u;
        for (k = 0; k < nclusters; ++k) {
            cost_matrix[row_base + (size_t)k] = DBL_MAX;
            cost_matrix[(size_t)k * nclusters_u + (size_t)best_j] = DBL_MAX;
        }
        row_base = (size_t)best_i * nclusters_u;
        for (k = 0; k < nclusters; ++k) {
            if (k == best_i || active_map[(size_t)k] == 0u) {
                cost_matrix[row_base + (size_t)k] = DBL_MAX;
                cost_matrix[(size_t)k * nclusters_u + (size_t)best_i]
                    = DBL_MAX;
                continue;
            }
            cost = sixel_final_merge_ward_pair_cost(
                &clusters[best_i], &clusters[k], pixelformat);
            cost_matrix[row_base + (size_t)k] = cost;
            cost_matrix[(size_t)k * nclusters_u + (size_t)best_i] = cost;
        }
        sixel_final_merge_ward_refresh_row(cost_matrix,
                                           active_map,
                                           nclusters_u,
                                           nclusters,
                                           best_i,
                                           &row_best_index[(size_t)best_i],
                                           &row_best_cost[(size_t)best_i]);
        for (k = 0; k < nclusters; ++k) {
            if (k == best_i || active_map[(size_t)k] == 0u) {
                continue;
            }
            row_peer = row_best_index[(size_t)k];
            if (row_peer == best_i || row_peer == best_j || row_peer < 0
                    || row_peer >= nclusters
                    || active_map[(size_t)row_peer] == 0u) {
                sixel_final_merge_ward_refresh_row(
                    cost_matrix,
                    active_map,
                    nclusters_u,
                    nclusters,
                    k,
                    &row_best_index[(size_t)k],
                    &row_best_cost[(size_t)k]);
                continue;
            }
            new_cost = cost_matrix[(size_t)k * nclusters_u + (size_t)best_i];
            if (new_cost < row_best_cost[(size_t)k]) {
                row_best_cost[(size_t)k] = new_cost;
                row_best_index[(size_t)k] = best_i;
            }
        }
    }

    for (i = 0; i < nclusters; ++i) {
        if (clusters[i].count <= 0.0) {
            clusters[i].r = 0.0;
            clusters[i].g = 0.0;
            clusters[i].b = 0.0;
        }
    }
    free(row_best_cost);
    free(row_best_index);
    free(cost_matrix);
    free(active_map);

    return 1;
}

/* Determine how many clusters to create before the final merge step. */
unsigned int
sixel_final_merge_target(unsigned int reqcolors, int final_merge_mode)
{
    double factor;
    double override_factor;
    unsigned int scaled;
    int resolved;
    int override_enabled;
    int lock_acquired;

    sixel_final_merge_load_env();
    resolved = sixel_resolve_final_merge_mode(final_merge_mode);
    if (resolved != SIXEL_FINAL_MERGE_WARD) {
        return reqcolors;
    }
    factor = env_final_merge_target_factor;
    override_factor = 0.0;
    override_enabled = 0;
    lock_acquired = sixel_final_merge_override_lock_acquire();
    override_enabled = sixel_final_merge_target_factor_override_enabled;
    override_factor = sixel_final_merge_target_factor_override_value;
    sixel_final_merge_override_lock_release(lock_acquired);

    if (override_enabled) {
        factor = override_factor;
        if (factor < 1.0) {
            factor = 1.0;
        }
        if (factor > 3.0) {
            factor = 3.0;
        }
    }
    scaled = (unsigned int)((double)reqcolors * factor);
    if (scaled <= reqcolors) {
        scaled = reqcolors;
    }
    if (scaled < 1u) {
        scaled = 1u;
    }

    return scaled;
}

/* Merge weighted centers without changing their nominal metric scale. */
static int
sixel_palette_merge_impl(unsigned long *weights,
                          double *populations,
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
                          sixel_allocator_t *allocator)
{
    sixel_final_merge_cluster_t *clusters;
    double component;
    double component_b;
    double component_g;
    double component_r;
    double scaled;
    double used_weight;
    double weight;
    int index;
    int limit;
    int plane;
    int resolved_mode;
    sixel_final_merge_dispatch_t dispatch_mode;
    int result;
    /*
     * The caller supplies population counts alongside channel sums expressed
     * in nominal 0-255 coordinates, kept in double precision. Extended
     * builds may exceed those nominal bounds: they must retain signed sums
     * and fractional means. Wire quantization belongs to a separate cache,
     * not this weighted-mean operation or an implicit snap policy.
     */
    if ((weights == NULL && populations == NULL) || sums == NULL) {
        return cluster_count;
    }
    if (cluster_count <= 0) {
        return 0;
    }
    clusters = (sixel_final_merge_cluster_t *)sixel_allocator_malloc(
        allocator,
        (size_t)cluster_count * sizeof(sixel_final_merge_cluster_t));
    if (clusters == NULL) {
        /* An extended caller must not truncate unmerged clusters and claim
         * success. Legacy builders retain their existing fallback contract. */
        if (preserve_extended) {
            sixel_helper_set_additional_message(
                "final palette merge: cannot allocate cluster workspace.");
            return -1;
        }
        return cluster_count;
    }
    for (index = 0; index < cluster_count; ++index) {
        weight = populations != NULL
            ? populations[index] : (double)weights[index];
        clusters[index].count = weight;
        clusters[index].stats = stats != NULL ? stats + index : NULL;
        if (weight <= 0.0) {
            clusters[index].r = 0.0;
            clusters[index].g = 0.0;
            clusters[index].b = 0.0;
            continue;
        }
        component_r = 0.0;
        component_g = 0.0;
        component_b = 0.0;
        if (depth > 0u) {
            component_r = sums[(size_t)index * (size_t)depth] / weight;
        }
        if (depth > 1u) {
            component_g = sums[(size_t)index * (size_t)depth + 1u] / weight;
        } else {
            component_g = component_r;
        }
        if (depth > 2u) {
            component_b = sums[(size_t)index * (size_t)depth + 2u] / weight;
        } else if (depth > 1u) {
            component_b = component_g;
        } else {
            component_b = component_r;
        }
        clusters[index].r = component_r;
        clusters[index].g = component_g;
        clusters[index].b = component_b;
    }
    resolved_mode = sixel_resolve_final_merge_mode(final_merge_mode);
    dispatch_mode = SIXEL_FINAL_MERGE_DISPATCH_NONE;
    if (resolved_mode == SIXEL_FINAL_MERGE_WARD) {
        dispatch_mode = SIXEL_FINAL_MERGE_DISPATCH_WARD;
    }
    sixel_final_merge_clusters(clusters,
                               cluster_count,
                               target,
                               dispatch_mode,
                               use_reversible,
                               pixelformat,
                               depth == 3u && (!preserve_extended ||
                                   SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat))
                                   ? gpu_policy : SIXEL_GPU_POLICY_OFF);
    result = 0;
    limit = target;
    if (limit > cluster_count) {
        limit = cluster_count;
    }
    for (index = 0; index < cluster_count && result < limit; ++index) {
        if (clusters[index].count <= 0.0) {
            continue;
        }
        if (stats != NULL) {
            stats[result] = *clusters[index].stats;
        }
        weight = clusters[index].count;
        if (populations != NULL) {
            populations[result] = weight;
            used_weight = weight;
        } else {
            if (weight < 1.0) {
                weight = 1.0;
            }
            weights[result] = (unsigned long)(weight + 0.5);
            if (weights[result] == 0uL) {
                weights[result] = 1uL;
            }
            used_weight = (double)weights[result];
        }
        component_r = clusters[index].r;
        component_g = clusters[index].g;
        component_b = clusters[index].b;
        for (plane = 0; plane < (int)depth; ++plane) {
            component = component_b;
            if (plane == 0) {
                component = component_r;
            } else if (plane == 1) {
                component = component_g;
            }
            if (!preserve_extended && component < 0.0) {
                component = 0.0;
            }
            if (!preserve_extended && component > 255.0) {
                component = 255.0;
            }
            scaled = component * used_weight;
            if (!preserve_extended && scaled < 0.0) {
                scaled = 0.0;
            }
            sums[(size_t)result * (size_t)depth + (size_t)plane] = scaled;
        }
        ++result;
    }
    if (result == 0 && cluster_count > 0 && populations == NULL) {
        weight = clusters[0].count;
        if (populations != NULL) {
            populations[0] = weight;
            used_weight = weight;
        } else {
            if (weight < 1.0) {
                weight = 1.0;
            }
            weights[0] = (unsigned long)(weight + 0.5);
            if (weights[0] == 0uL) {
                weights[0] = 1uL;
            }
            used_weight = (double)weights[0];
        }
        component_r = clusters[0].r;
        component_g = clusters[0].g;
        component_b = clusters[0].b;
        for (plane = 0; plane < (int)depth; ++plane) {
            component = component_b;
            if (plane == 0) {
                component = component_r;
            } else if (plane == 1) {
                component = component_g;
            }
            if (!preserve_extended && component < 0.0) {
                component = 0.0;
            }
            if (!preserve_extended && component > 255.0) {
                component = 255.0;
            }
            scaled = component * used_weight;
            if (!preserve_extended && scaled < 0.0) {
                scaled = 0.0;
            }
            sums[(size_t)0 * (size_t)depth + (size_t)plane] = scaled;
        }
        result = 1;
    }
    for (index = result; index < cluster_count; ++index) {
        if (populations != NULL) {
            populations[index] = 0.0;
        } else {
            weights[index] = 0uL;
        }
        for (plane = 0; plane < (int)depth; ++plane) {
            sums[(size_t)index * (size_t)depth + (size_t)plane] = 0.0;
        }
    }
    sixel_allocator_free(allocator, clusters);

    return result;
}

/* The integer adapter serves histogram builders and retains byte-path
 * compatibility. Both adapters use the same pair selection and reduction. */
int
sixel_palette_apply_merge(unsigned long *weights,
                          double *sums,
                          unsigned int depth,
                          int cluster_count,
                          int target,
                          int final_merge_mode,
                          int use_reversible,
                          int pixelformat,
                          int preserve_extended,
                          sixel_allocator_t *allocator)
{
    return sixel_palette_merge_impl(weights, NULL, sums, depth,
        SIXEL_GPU_POLICY_OFF, cluster_count, target, final_merge_mode,
        use_reversible, pixelformat, preserve_extended, NULL, allocator);
}

int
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
                                    sixel_allocator_t *allocator)
{
    return sixel_palette_merge_impl(weights, NULL, sums, depth,
        gpu_policy, cluster_count, target, final_merge_mode, use_reversible,
        pixelformat, preserve_extended, stats, allocator);
}

/* Fractional populations are measures, not rounded pixel counts. In
 * particular, a positive population below one must not become one on export
 * or when forming the next Ward centroid. Zero remains an inactive slot. */
int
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
                             sixel_allocator_t *allocator)
{
    return sixel_palette_merge_impl(NULL, populations, sums, depth,
        gpu_policy, cluster_count, target, final_merge_mode, use_reversible,
        pixelformat, preserve_extended, NULL, allocator);
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
