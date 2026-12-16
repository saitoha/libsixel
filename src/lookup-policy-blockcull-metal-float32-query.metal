/* SPDX-License-Identifier: MIT */
/* Accel: LOOKUP-BLOCKCULL metal-fp32 */
#include <metal_stdlib>
using namespace metal;

#define SIXEL_RGBF32_TILE_LOOKUP 1

/* Host dispatch has 32 logical positions per tile: two pixels per thread.
 * Subgroups share bounds over their part of the tile at the actual width. */
enum {
    BLOCKCULL_FP32_TILE_THREADS = 32u,
    BLOCKCULL_FP32_DIFFUSION_GROUPS = 128u / 8u,
    BLOCKCULL_FP32_POSITIONAL_GROUPS = 256u / 8u
};

static uint2 blockcull_fp32_tile_origin(uint column, uint row)
{
    return uint2(column * 8u, row * 8u);
}

static uint2 blockcull_fp32_position(uint2 group, uint local, uint threads)
{
    uint tile = group.x * (threads / BLOCKCULL_FP32_TILE_THREADS)
        + local / BLOCKCULL_FP32_TILE_THREADS;
    uint position = local % BLOCKCULL_FP32_TILE_THREADS;
    return blockcull_fp32_tile_origin(tile, group.y)
        + uint2(position % 8u, position / 8u);
}

struct BlockcullFP32Best {
    float best;
    float second;
    uchar index;
};

static void blockcull_fp32_select(thread BlockcullFP32Best &result,
                                float3 diff, uint c)
{
    float distance = dot(diff, diff);
    bool better = distance < result.best;
    result.second = min(result.second, better ? result.best : distance);
    result.best = better ? distance : result.best;
    result.index = better ? uchar(c) : result.index;
}

static bool blockcull_fp32_needs_recheck(BlockcullFP32Best result,
                                          bool valid, float error)
{
    /* Adjacent FP32 results can conceal a tie or a closer FP64 result. */
    if (!valid || !isfinite(result.best) || !(error < 0x1p60f)) {
        return true;
    }
    if (!isfinite(result.second)) {
        return result.best >= 0x1p126f;
    }
    /* Reject overlaps with the rounding interval and the query error.
     * Compare squared positive gaps to avoid a square root per pixel. */
    float gap = result.second - result.best -
        (result.second * 0x1p-18f + 0x1p-115f + 4.0f * error * error);
    return gap <= 0.0f || (error > 0.0f &&
        gap * gap <= (16.0f * error * error) * result.second);
}

/* All lanes participate, including lanes with no image data. An empty
 * list signals unusable bounds so in-phase consumers can scan the palette. */
template <uint Width>
static uint blockcull_fp32_collect_stripes(float3 lo, float3 hi,
    constant packed_float3 *palette, uint colors,
    threadgroup uchar *candidates, uint lane)
{
    float upper = INFINITY;
    float lower[256U / Width];
    /* Pair both box distances so each lane loads its palette entry once.
     * Specialize for the SIMD width to keep the bounds in registers. */
#pragma unroll
    for (uint stripe = 0; stripe < 256U / Width; ++stripe) {
        uint base = stripe * Width;
        if (base < colors) {
            uint c = min(base + lane, colors - 1U);
            float3 p = float3(palette[c]);
            float3 below = p - lo;
            float3 above = hi - p;
            float3 far = max(below, above);
            float3 near = max(max(-below, -above), 0.0f);
            upper = min(upper, dot(far, far));
            lower[stripe] = dot(near, near);
        }
    }
    upper = simd_min(upper);
    if (!isfinite(upper)) return 0;
    /* Widen the bound for rounding in both distance calculations
     * and for squared differences that flush to zero. */
    upper += upper * 0x1p-15f + 0x1p-112f;
    uint count = 0;
    uint bit = 1U << lane;
#pragma unroll
    for (uint stripe = 0; stripe < 256U / Width; ++stripe) {
        uint base = stripe * Width;
        if (base < colors) {
            uint c = base + lane;
            bool keep = c < colors && lower[stripe] <= upper;
            uint mask = simd_sum(keep ? bit : 0U);
            if (keep) {
                candidates[count + popcount(mask & (bit - 1U))] = uchar(c);
            }
            count += popcount(mask);
        }
    }
    simdgroup_barrier(mem_flags::mem_threadgroup);
    return count;
}

static uint blockcull_fp32_collect(float3 q, float q_error, bool q_valid,
    float3 r, float r_error, bool r_valid,
    constant packed_float3 *palette, uint colors,
    threadgroup uchar *candidates, uint lane)
{
    float3 lo = simd_min(min(q_valid ? q - q_error : float3(INFINITY),
                             r_valid ? r - r_error : float3(INFINITY)));
    float3 hi = simd_max(max(q_valid ? q + q_error : float3(-INFINITY),
                             r_valid ? r + r_error : float3(-INFINITY)));
    /* Every lane reaches this call, including padded image lanes. */
    uint width = simd_sum(1U);
    if (width == 32U)
        return blockcull_fp32_collect_stripes<32U>(lo, hi, palette, colors,
                                                   candidates, lane);
    if (width == 16U)
        return blockcull_fp32_collect_stripes<16U>(lo, hi, palette, colors,
                                                   candidates, lane);
    if (width == 8U)
        return blockcull_fp32_collect_stripes<8U>(lo, hi, palette, colors,
                                                  candidates, lane);
    return 0U;
}

/* The query inputs are already in palette-space RGB. The dither supplies
 * a bound on the distance between its FP32 query and the CPU's query.
 * Pad the tile box before culling, then certify the surviving winner.
 * An out-of-range result delegates an ambiguous certified query to the
 * caller. Native OKLab keeps the first FP32 minimum on the device. */
static uint2 lookup_rgbf32_tile_pair(
    float3 q, float q_error, float3 r, float r_error,
    constant packed_float3 *palette, uint colors,
    threadgroup uchar *candidates, uint lane, bool certify = true)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    q.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
    r.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    bool cull = colors > 32U;
    bool q_valid = all(isfinite(q)) && q_error < 0x1p60f;
    bool r_valid = all(isfinite(r)) && r_error < 0x1p60f;
    uint count = colors;
    if (cull) {
        count = blockcull_fp32_collect(q, q_error, q_valid, r, r_error,
                                      r_valid, palette, colors, candidates,
                                      lane);
        if (certify) {
            q_valid = q_valid && count != 0U;
            r_valid = r_valid && count != 0U;
        } else if (count == 0U) {
            cull = false;
        }
    }
    if (cull && count == 1U) {
        /* The expanded box certifies a single survivor for both queries. */
        uint winner = uint(candidates[0]);
        return uint2(q_valid ? winner : colors, r_valid ? winner : colors);
    }
    BlockcullFP32Best q_result = { INFINITY, INFINITY, 0 };
    BlockcullFP32Best r_result = { INFINITY, INFINITY, 0 };
    if (cull) {
        if (q_valid || r_valid) {
            for (uint i = 0; i < count; ++i) {
                uint c = candidates[i];
                float3 p = float3(palette[c]);
                blockcull_fp32_select(q_result, q - p, c);
                blockcull_fp32_select(r_result, r - p, c);
            }
        }
    } else if (q_valid || (!certify && r_valid)) {
        for (uint c = 0; c < colors; ++c) {
            float3 p = float3(palette[c]);
            blockcull_fp32_select(q_result, q - p, c);
            if (!certify && r_valid) blockcull_fp32_select(r_result, r - p, c);
        }
    }
    if (!certify) {
        return uint2(
            q_valid && isfinite(q_result.best) ? q_result.index : colors,
            r_valid && isfinite(r_result.best) ? r_result.index : colors);
    }
    return uint2(
        blockcull_fp32_needs_recheck(q_result, q_valid, q_error)
            ? colors : uint(q_result.index),
        blockcull_fp32_needs_recheck(r_result, r_valid, r_error)
            ? colors : uint(r_result.index));
}

/* Feedback consumes the FP32 first minimum in the same dispatch. The
 * outward-rounded box keeps the winner of the exhaustive FP32 scan.
 * Match the consumer's distance expression at rounded ties so it feeds
 * back the same residual as its exhaustive solver. */
static float blockcull_fp32_feedback_distance(float3 gap,
    bool separate_products)
{
    return separate_products
        ? (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z
        : dot(gap, gap);
}

static uint lookup_rgbf32_tile_nearest(float3 query,
    constant packed_float3 *palette, uint colors,
    threadgroup uchar *candidates, uint lane, bool separate_products = false)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    query.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    bool valid = all(isfinite(query));
    uint count = colors > 32U
        ? blockcull_fp32_collect(query, 0.0f, valid, float3(0.0f), 0.0f, false,
                                palette, colors, candidates, lane)
        : 0U;
    if (!valid) return colors;

    uint index = colors;
    float best = INFINITY;
    if (count != 0U) {
        for (uint i = 0; i < count; ++i) {
            uint c = candidates[i];
            float distance = blockcull_fp32_feedback_distance(
                query - float3(palette[c]), separate_products);
            if (distance < best) {
                best = distance;
                index = c;
            }
        }
    } else {
        /* Independent minima hide the small palette scan's recurrence.
         * Compare indexes explicitly when merging equal lane minima. */
        float4 minima = float4(INFINITY);
        uint4 indexes = uint4(colors);
        for (uint c = 0; c + 3U < colors; c += 4U) {
            uint4 ids = c + uint4(0, 1, 2, 3);
            float4 scores;
#pragma unroll
            for (uint j = 0; j < 4U; ++j) {
                scores[j] = blockcull_fp32_feedback_distance(
                    query - float3(palette[ids[j]]), separate_products);
            }
            bool4 better = scores < minima;
            minima = select(minima, scores, better);
            indexes = select(indexes, ids, better);
        }
        best = min(min(minima.x, minima.y), min(minima.z, minima.w));
        indexes = select(uint4(colors), indexes, minima == best);
        index = min(min(indexes.x, indexes.y), min(indexes.z, indexes.w));
        for (uint c = colors & ~3U; c < colors; ++c) {
            float distance = blockcull_fp32_feedback_distance(
                query - float3(palette[c]), separate_products);
            if (distance < best) {
                best = distance;
                index = c;
            }
        }
    }
    return index;
}
