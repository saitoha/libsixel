/* SPDX-License-Identifier: MIT */
struct rgbf32_delta_params {
    uint pixels, colors, width, stride, origin, enabled;
    uint threshold, tiled, height, compare_query, allow_omission;
    uint separate_indexes;
};

/* Compare the exact FP32 samples against the integer-code threshold. Two
 * floats encode each threshold; only differences rounded to its high part
 * need the low part. For normalized gamma samples FastTwoSum recovers the
 * subtraction residual. Extended inputs keep the conservative scalar recheck. */
static uchar
rgbf32_delta_early(float3 query, float3 old, float3 query_error,
    float threshold, float threshold_low)
{
    float3 gap = abs(query - old);
    float limit = max(gap.x, max(gap.y, gap.z));
    if (all(query_error == 0.0f)) {
        if (all((as_type<uint3>(query) & 0x7fffffffu) ==
                (as_type<uint3>(old) & 0x7fffffffu))) return 1;
        if (threshold == 0.0f) return 0;
        if (limit < threshold) return 3;
        if (limit > threshold) return 0;
        if (all(query >= 0.0f) && all(query <= 1.0f)) {
            float3 lower = min(query, old);
            float3 upper = max(query, old);
            float3 low = (upper - gap) - lower;
            if (any((gap == threshold) & (low == threshold_low)))
                return 255;
            return all((gap < threshold) |
                ((gap == threshold) & (low <= threshold_low))) ? 3 : 0;
        }
        return 255;
    }
    float absolute_error = max(query_error.x,
        max(query_error.y, query_error.z));
    if (abs(limit - threshold) <= absolute_error +
            max(limit, threshold) * 0x1p-20f + 0x1p-118f)
        return 255;
    return limit < threshold ? 3 : 0;
}

/* The early gate has already excluded this query. Only the candidate and
 * retained wire distances still affect whether the encoder paints. */
static uchar
rgbf32_delta_nearest(float3 query, uchar3 history, uchar3 candidate,
    constant const float *levels, float3 query_error)
{
    if (all(history == candidate)) return 1;
    float3 a = query - float3(levels[history.x], levels[history.y],
        levels[history.z]);
    float3 b = query - float3(levels[candidate.x], levels[candidate.y],
        levels[candidate.z]);
    float da = (a.x * a.x + a.y * a.y) + a.z * a.z;
    float db = (b.x * b.x + b.y * b.y) + b.z * b.z;
    float error = max(da, db) * 0x1p-19f + 0x1p-118f +
        4.0f * dot(abs(a) + abs(b) + query_error, query_error);
    if (!isfinite(da) || !isfinite(db) || abs(da - db) <= error)
        return 255;
    return da < db ? 1 : 0;
}

#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL) && !defined(RGBF32_DELTA_LOOKUP)
/* Exhaustive positional lookup has no table. Certify the winner against
 * the runner-up with the same query-error bound as the point programs. */
static uint
rgbf32_retained_exhaustive(float3 query, constant packed_float3 *palette,
    uint colors, float error)
{
    float best = INFINITY, next = INFINITY;
    uint index = colors;
    for (uint i = 0; i < colors; ++i) {
        float3 gap = query - float3(palette[i]);
        float distance = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
        if (!isfinite(distance)) return colors;
        if (distance < best) {
            next = best;
            best = distance;
            index = i;
        } else {
            next = min(next, distance);
        }
    }
    if (isfinite(next) && next - best <=
            next * 0x1p-19f + 0x1p-118f + 4.0f * sqrt(next) * error)
        return colors;
    return index;
}
#endif

struct rgbf32_delta_sample {
    float3 query, error, comparison, comparison_error;
    uchar3 old;
    uchar decision;
    bool have_history;
};

static rgbf32_delta_sample rgbf32_delta_prepare(uint gid,
    device const packed_float3 *pixels,
    constant rgbf32_delta_params &params,
    device const packed_uchar3 *history, device const uchar *valid,
    constant const float *levels, constant const float *levels_low,
    constant const uint *thresholds, constant const uint *activity
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    , constant uchar *dither_parameters, device const float *noise,
    device const uchar *gradient, constant const float *weights
#endif
    )
{
    if (gid >= params.pixels)
        return {float3(INFINITY), float3(0), float3(0), float3(0),
                uchar3(0), 0, false};
    uint x = gid % params.width, y = gid / params.width;
    float3 query = float3(pixels[gid]);
    float3 error = float3(0.0f);
    float3 comparison = query;
    float3 comparison_error = float3(0.0f);
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    if (params.compare_query != 0) {
        query = rgbf32_retained_query(query, x, y, dither_parameters, noise,
            gradient, weights, error);
        comparison = query;
        comparison_error = error;
    }
#endif
    uchar decision = 0;
    uchar3 old = uchar3(0);
    uint offset = params.origin + y * params.stride + x;
    bool have_history = params.enabled && valid[offset];
    if (have_history) {
        uint code = params.threshold;
        if (params.tiled) {
            uint cell = (y & 63u) * 64u + (x & 63u);
            code = (thresholds[cell / 4] >> ((cell % 4) * 8)) & 255u;
        }
        old = uchar3(history[offset]);
        bool uncertain_luma = false;
        if (params.tiled >= 2) {
            if (code == 255u) {
                code = params.threshold;
            } else {
                uint flags = code & 192u;
                code &= 63u;
                if (flags) {
                    // A display-sized axis fits the scaled cell coordinate
                    // in uint. Keep the wide calculation for larger canvases.
                    uint row = params.height <= 0x03ffffffu
                        ? ((y + 1u) * 64u - 1u) / params.height
                        : uint(((ulong(y) + 1) * 64 - 1) / params.height);
                    uint col = params.width <= 0x03ffffffu
                        ? ((x + 1u) * 64u - 1u) / params.width
                        : uint(((ulong(x) + 1) * 64 - 1) / params.width);
                    uint cell = row * 64u + col;
                    if (activity[cell / 32] & (1u << (cell & 31u))) {
                        if (flags & 128u) code = 8u;
                        if (flags & 64u) {
                            if (params.tiled == 2) {
                                code = 16u;
                            } else {
                                float3 diff = comparison - float3(
                                    levels[old.x], levels[old.y],
                                    levels[old.z]);
                                float luma = abs(dot(diff,
                                    float3(54.0f, 183.0f, 19.0f)));
                                float limit = 1024.0f / 255.0f;
                                /* Reevaluate only the middle-band luma
                                 * boundary with the CPU's FP64 sum. */
                                uncertain_luma = abs(luma - limit) <=
                                    (dot(abs(diff), float3(54, 183, 19)) +
                                     limit) * 0x1p-20f +
                                    dot(comparison_error,
                                        float3(54, 183, 19));
                                if (luma <= limit) code = 16u;
                            }
                        }
                    }
                }
                code = min(code, params.threshold);
            }
        }
        float3 retained = float3(levels[old.x], levels[old.y],
            levels[old.z]);
        decision = uncertain_luma ? 255 : rgbf32_delta_early(comparison,
            retained, comparison_error, levels[code], levels_low[code]);
    }
    if (params.allow_omission && (decision == 1 || decision == 3))
        query = float3(INFINITY);
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL) && \
        !defined(RGBF32_DELTA_PREINDEXED)
    else if (params.compare_query == 0)
        query = rgbf32_retained_query(query, x, y, dither_parameters, noise,
            gradient, weights, error);
#endif
    return {query, error, comparison, comparison_error, old, decision,
            have_history};
}

static void rgbf32_delta_publish(uint gid, uint index,
    thread const rgbf32_delta_sample &sample,
    constant rgbf32_delta_params &params,
    device uchar *indexes, device uchar *skip,
    device atomic_uint *uncertain, constant const packed_uchar3 *wire,
    constant const float *levels)
{
    uchar decision = sample.decision;
    if (params.allow_omission && (decision == 1 || decision == 3)) {
        // Omitted indices are never consumed by retention or SIXEL output.
        indexes[gid] = 0;
        skip[gid] = decision;
        return;
    }
    if (index >= params.colors) {
        // 254 requests lookup and retention. 255 requests retention only.
        decision = 254;
    } else if (sample.have_history && decision == 0) {
        decision = rgbf32_delta_nearest(sample.comparison, sample.old,
            uchar3(wire[index]), levels, sample.comparison_error);
    }
    if (decision >= 254)
        atomic_fetch_or_explicit(uncertain + (gid >> 5),
            1u << (gid & 31), memory_order_relaxed);
#if !defined(RGBF32_DELTA_PREINDEXED)
    indexes[gid] = uchar(index);
#endif
    skip[gid] = decision;
}

#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
#define RETAINED_DITHER_ARGS , dither_parameters, noise, gradient, weights
#else
#define RETAINED_DITHER_ARGS
#endif
#define RETAINED_SAMPLE(i) rgbf32_delta_prepare(i, pixels, params, history, \
    valid, levels, levels_low, thresholds, activity RETAINED_DITHER_ARGS)

static float rgbf32_delta_query_bound(float3 error)
{
    return 2.0f * (error.x + error.y + error.z);
}

/* Accel: DITHER-NONE metal-fp32 */
#if defined(RGBF32_DELTA_PREINDEXED)
kernel void sixel_gpu_palette_rgbf32_fhedt_delta(
#elif defined(RGBF32_DELTA_LOOKUP)
kernel void sixel_gpu_palette_rgbf32_lookup_delta(
#else
kernel void sixel_gpu_palette_rgbf32_none_delta(
#endif
    device const packed_float3 *pixels [[buffer(0)]],
    constant const packed_float3 *palette [[buffer(1)]],
    device uchar *indexes [[buffer(2)]],
    constant rgbf32_delta_params &params [[buffer(3)]],
    device uchar *skip [[buffer(4)]],
    device const packed_uchar3 *history [[buffer(5)]],
    device const uchar *valid [[buffer(6)]],
    constant const packed_uchar3 *wire [[buffer(7)]],
    constant const float *levels [[buffer(8)]],
    device atomic_uint *uncertain [[buffer(9)]],
    constant const uint *thresholds [[buffer(10)]],
#if defined(RGBF32_DELTA_LOOKUP) && !defined(SIXEL_RGBF32_TILE_LOOKUP)
    device const uchar *workspace [[buffer(11)]],
#endif
    constant const uint *activity [[buffer(12)]],
    constant const float *levels_low [[buffer(17)]],
#if defined(RGBF32_DELTA_PREINDEXED)
    device const uchar *solved [[buffer(18)]],
#endif
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    constant uchar *dither_parameters [[buffer(13)]],
    device const float *noise [[buffer(14)]],
    device const uchar *gradient [[buffer(15)]],
    constant const float *weights [[buffer(16)]],
#endif
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    uint2 position [[thread_position_in_grid]],
    uint2 grid_group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]],
    uint group [[simdgroup_index_in_threadgroup]],
    uint groups [[simdgroups_per_threadgroup]])
#else
    uint gid [[thread_position_in_grid]])
#endif
{
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    threadgroup uchar candidates[4][256];
    uint gid = position.x;
    uint second = params.pixels;
    if (params.colors > 32u) {
        uint2 origin = uint2((grid_group.x * groups + group) * 8u,
                            grid_group.y * 8u);
        if (origin.x >= params.width) return;
        uint2 xy = origin + uint2(lane & 7u, lane / 8u);
        gid = xy.x < params.width && xy.y < params.height
            ? xy.y * params.width + xy.x : params.pixels;
        xy.y += 4u;
        if (xy.x < params.width && xy.y < params.height)
            second = xy.y * params.width + xy.x;
    }
    rgbf32_delta_sample a = RETAINED_SAMPLE(gid);
    rgbf32_delta_sample b = RETAINED_SAMPLE(second);
    // Padded and early-keep lanes still participate in the tile reduction.
    uint2 index = lookup_rgbf32_tile_pair(a.query,
        rgbf32_delta_query_bound(a.error), b.query,
        rgbf32_delta_query_bound(b.error), palette, params.colors,
        candidates[group], lane);
    if (gid < params.pixels)
        rgbf32_delta_publish(gid, index.x, a, params, indexes, skip,
            uncertain, wire, levels);
    if (second < params.pixels)
        rgbf32_delta_publish(second, index.y, b, params, indexes, skip,
            uncertain, wire, levels);
#else
    if (gid >= params.pixels) return;
#if defined(RGBF32_DELTA_PREINDEXED)
    uint index = solved[gid];
    if (params.separate_indexes) indexes[gid] = uchar(index);
    if (!params.enabled && index < params.colors) {
        skip[gid] = 0;
        return;
    }
#endif
    rgbf32_delta_sample sample = RETAINED_SAMPLE(gid);
    if (params.allow_omission &&
            (sample.decision == 1 || sample.decision == 3)) {
        indexes[gid] = 0;
        skip[gid] = sample.decision;
        return;
    }
#if defined(RGBF32_DELTA_PREINDEXED)
    // The phase recorder already selected the final register.
#elif defined(RGBF32_DELTA_LOOKUP)
    uint index = lookup_rgbf32_certified(sample.query, palette, params.colors,
        workspace, rgbf32_delta_query_bound(sample.error));
#elif defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    uint index = rgbf32_retained_exhaustive(sample.query, palette,
        params.colors, rgbf32_delta_query_bound(sample.error));
#else
    uint index = rgbf32_none_index(sample.query, palette, params.colors);
#endif
    rgbf32_delta_publish(gid, index, sample, params, indexes, skip,
        uncertain, wire, levels);
#endif
}
