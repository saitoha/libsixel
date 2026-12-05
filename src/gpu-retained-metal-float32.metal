/* SPDX-License-Identifier: MIT */
struct rgbf32_delta_params {
    uint pixels, colors, width, stride, origin, enabled;
    uint threshold, tiled, height, compare_query;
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

/* Accel: DITHER-NONE metal-fp32 */
#if defined(RGBF32_DELTA_LOOKUP)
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
#if defined(RGBF32_DELTA_LOOKUP)
    device const uchar *workspace [[buffer(11)]],
#endif
    constant const uint *activity [[buffer(12)]],
    constant const float *levels_low [[buffer(17)]],
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    constant uchar *dither_parameters [[buffer(13)]],
    device const float *noise [[buffer(14)]],
    device const uchar *gradient [[buffer(15)]],
    constant const float *weights [[buffer(16)]],
#endif
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.pixels) return;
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
                    uint row = uint(((ulong(y) + 1) * 64 - 1) /
                        params.height);
                    uint col = uint(((ulong(x) + 1) * 64 - 1) /
                        params.width);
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
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    if (decision == 1 || decision == 3) {
        // Omitted indices are never consumed by retention or SIXEL output.
        indexes[gid] = 0;
        skip[gid] = decision;
        return;
    }
    if (params.compare_query == 0)
        query = rgbf32_retained_query(query, x, y, dither_parameters, noise,
            gradient, weights, error);
#endif
#if defined(RGBF32_DELTA_LOOKUP)
    uint index = lookup_rgbf32_certified(query, palette, params.colors,
        workspace, 2.0f * (error.x + error.y + error.z));
#else
    uint index = rgbf32_none_index(query, palette, params.colors);
#endif
    if (index >= params.colors) {
        // 254 requests lookup and retention. 255 requests retention only.
        decision = 254;
    } else if (have_history && decision == 0) {
        decision = rgbf32_delta_nearest(comparison, old, uchar3(wire[index]),
            levels, comparison_error);
    }
    if (decision >= 254)
        atomic_fetch_or_explicit(uncertain + (gid >> 5),
            1u << (gid & 31), memory_order_relaxed);
    indexes[gid] = uchar(index);
    skip[gid] = decision;
}
