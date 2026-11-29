/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct BlockcullFP32Params {
    uint count;
    uint colors;
    uint input_tail;
    uint width;
    uint height;
    uint tiles_x;
    uint tiles;
};

struct BlockcullFP32Best {
    float best;
    float second;
    uchar index;
};

static float3 blockcull_fp32_sample(
    device const packed_float3 *pixels, device const packed_float3 *tail,
    constant BlockcullFP32Params &params, uint i)
{
    if (i >= params.count) {
        return float3(INFINITY);
    }
    return float3(i < params.input_tail ? pixels[i]
                                        : tail[i - params.input_tail]);
}

static uint blockcull_fp32_tile_index(constant BlockcullFP32Params &params,
                                      uint2 origin, uint position)
{
    uint x = origin.x + position % 8U;
    uint y = origin.y + position / 8U;
    return x < params.width && y < params.height
        ? y * params.width + x : params.count;
}

static void blockcull_fp32_select(thread BlockcullFP32Best &result,
                                float3 diff, uint c)
{
    float distance = dot(diff, diff);
    bool better = distance < result.best;
    result.second = min(result.second, better ? result.best : distance);
    result.best = min(result.best, distance);
    result.index = better ? uchar(c) : result.index;
}

static bool blockcull_fp32_needs_recheck(BlockcullFP32Best result, bool valid)
{
    /* Adjacent FP32 results can conceal a tie or a closer FP64 result. */
    if (!valid || !isfinite(result.best)) {
        return true;
    }
    if (!isfinite(result.second)) {
        return result.best >= 0x1p126f;
    }
    return result.second - result.best <=
        result.second * 0x1p-18f + 0x1p-115f;
}

/* Accel: LOOKUP-BLOCKCULL metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_blockcull(
    device const packed_float3 *pixels [[buffer(0)]],
    device const packed_float3 *tail [[buffer(1)]],
    constant packed_float3 *palette [[buffer(2)]],
    device uchar *indexes [[buffer(3)]],
    device uint *repairs [[buffer(4)]],
    constant BlockcullFP32Params &params [[buffer(5)]],
    uint grid_group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]],
    uint group [[simdgroup_index_in_threadgroup]])
{
    threadgroup uchar candidates[4][256];
    /* Share the box and palette reads over an 8x8 tile, two samples per
     * lane. Short palettes go straight to the point scan. */
    bool cull = params.colors > 32U;
    uint tile = grid_group * 4U + group;
    if (cull && tile >= params.tiles) {
        return;
    }
    uint2 origin = uint2(tile % params.tiles_x, tile / params.tiles_x) * 8U;
    uint primary = cull ? blockcull_fp32_tile_index(params, origin, lane)
                        : tile * 32U + lane;
    uint secondary = cull
        ? blockcull_fp32_tile_index(params, origin, lane + 32U) : params.count;
    float3 q = blockcull_fp32_sample(pixels, tail, params, primary);
    float3 r = cull ? blockcull_fp32_sample(pixels, tail, params, secondary)
                    : float3(INFINITY);
    bool q_valid = all(isfinite(q));
    bool r_valid = all(isfinite(r));
    uint count = params.colors;
    if (cull) {
        float3 lo = simd_min(min(q_valid ? q : float3(INFINITY),
                                 r_valid ? r : float3(INFINITY)));
        float3 hi = simd_max(max(q_valid ? q : float3(-INFINITY),
                                 r_valid ? r : float3(-INFINITY)));
        float upper = INFINITY;
        for (uint c = lane; c < params.colors; c += 32U) {
            float3 p = float3(palette[c]);
            float3 far = max(abs(p - lo), abs(p - hi));
            upper = min(upper, dot(far, far));
        }
        upper = simd_min(upper);
        q_valid = q_valid && isfinite(upper);
        r_valid = r_valid && isfinite(upper);
        /* Widen the bound for rounding in both distance calculations
         * and for squared differences that flush to zero. */
        upper += upper * 0x1p-15f + 0x1p-112f;
        count = 0;
        uint bit = 1U << lane;
        for (uint c = lane; c - lane < params.colors; c += 32U) {
            float3 p = float3(palette[min(c, params.colors - 1U)]);
            float3 gap = max(max(lo - p, p - hi), 0.0f);
            bool keep = c < params.colors && dot(gap, gap) <= upper;
            uint mask = simd_sum(keep ? bit : 0U);
            if (keep) {
                candidates[group][count + popcount(mask & (bit - 1U))] =
                    uchar(c);
            }
            count += popcount(mask);
        }
        simdgroup_barrier(mem_flags::mem_threadgroup);
    }
    BlockcullFP32Best q_result = { INFINITY, INFINITY, 0 };
    BlockcullFP32Best r_result = { INFINITY, INFINITY, 0 };
    if (q_valid || r_valid) {
        for (uint i = 0; i < count; ++i) {
            uint c = cull ? candidates[group][i] : i;
            float3 p = float3(palette[c]);
            blockcull_fp32_select(q_result, q - p, c);
            if (cull) {
                blockcull_fp32_select(r_result, r - p, c);
            }
        }
    }
    bool repair = primary < params.count &&
        blockcull_fp32_needs_recheck(q_result, q_valid);
    uint mask = simd_sum(repair ? (1U << lane) : 0U);
    if (primary < params.count) {
        indexes[primary] = q_result.index;
    }
    if (!cull) {
        if (lane == 0 && primary < params.count) {
            repairs[tile] = mask;
        }
        return;
    }
    if (lane == 0) {
        repairs[2U * tile] = mask;
    }
    repair = secondary < params.count &&
        blockcull_fp32_needs_recheck(r_result, r_valid);
    mask = simd_sum(repair ? (1U << lane) : 0U);
    if (secondary < params.count) {
        indexes[secondary] = r_result.index;
    }
    if (lane == 0) {
        repairs[2U * tile + 1U] = mask;
    }
}
