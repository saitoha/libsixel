/* SPDX-License-Identifier: MIT */
/* Accel: LOOKUP-BLOCKCULL metal-fp32 */
#include <metal_stdlib>
using namespace metal;

#define SIXEL_RGBF32_TILE_LOOKUP 1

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

/* The query inputs are already in palette-space RGB. The dither supplies
 * a bound on the distance between its FP32 query and the CPU's query.
 * Pad the tile box before culling, then certify the surviving winner.
 * An out-of-range result delegates the ambiguous query to the caller. */
static uint2 lookup_rgbf32_tile_pair(
    float3 q, float q_error, float3 r, float r_error,
    constant packed_float3 *palette, uint colors,
    threadgroup uchar *candidates, uint lane)
{
    bool cull = colors > 32U;
    bool q_valid = all(isfinite(q)) && q_error < 0x1p60f;
    bool r_valid = all(isfinite(r)) && r_error < 0x1p60f;
    uint count = colors;
    if (cull) {
        float3 lo = simd_min(min(q_valid ? q - q_error : float3(INFINITY),
                                 r_valid ? r - r_error : float3(INFINITY)));
        float3 hi = simd_max(max(q_valid ? q + q_error : float3(-INFINITY),
                                 r_valid ? r + r_error : float3(-INFINITY)));
        float upper = INFINITY;
        float lower[8];
        /* Pair both box distances so each lane loads its palette entry
         * once. The fixed stripe count keeps the lower bounds in registers. */
#pragma unroll
        for (uint stripe = 0; stripe < 8U; ++stripe) {
            uint base = stripe * 32U;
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
        q_valid = q_valid && isfinite(upper);
        r_valid = r_valid && isfinite(upper);
        /* Widen the bound for rounding in both distance calculations
         * and for squared differences that flush to zero. */
        upper += upper * 0x1p-15f + 0x1p-112f;
        count = 0;
        uint bit = 1U << lane;
#pragma unroll
        for (uint stripe = 0; stripe < 8U; ++stripe) {
            uint base = stripe * 32U;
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
    } else if (q_valid) {
        for (uint c = 0; c < colors; ++c) {
            blockcull_fp32_select(q_result, q - float3(palette[c]), c);
        }
    }
    return uint2(
        blockcull_fp32_needs_recheck(q_result, q_valid, q_error)
            ? colors : uint(q_result.index),
        blockcull_fp32_needs_recheck(r_result, r_valid, r_error)
            ? colors : uint(r_result.index));
}
