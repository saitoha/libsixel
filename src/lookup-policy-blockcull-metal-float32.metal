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
    uint group [[simdgroup_index_in_threadgroup]],
    uint simd_width [[threads_per_simdgroup]])
{
    threadgroup uchar candidates[4][256];
    /* Share the box and palette reads across two samples per lane.
     * Short palettes go straight to the point scan. */
    bool cull = params.colors > 32U;
    uint tile = grid_group * 4U + group;
    if (tile >= (cull ? params.tiles : (params.count - 1U) / simd_width + 1U)) {
        return;
    }
    uint2 origin = blockcull_fp32_tile_origin(tile % params.tiles_x,
        tile / params.tiles_x, simd_width);
    uint primary = cull ? blockcull_fp32_tile_index(params, origin, lane)
                        : tile * simd_width + lane;
    uint secondary = cull ? blockcull_fp32_tile_index(params, origin,
        lane + simd_width) : params.count;
    float3 q = blockcull_fp32_sample(pixels, tail, params, primary);
    float3 r = cull ? blockcull_fp32_sample(pixels, tail, params, secondary)
                    : float3(INFINITY);
    uint2 match = lookup_rgbf32_tile_pair(q, 0.0f, r, 0.0f, palette,
                                           params.colors, candidates[group],
                                           lane);
    bool repair = primary < params.count &&
        match.x >= params.colors;
    uint mask = simd_sum(repair ? (1U << lane) : 0U);
    if (primary < params.count) {
        indexes[primary] = uchar(match.x);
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
        match.y >= params.colors;
    mask = simd_sum(repair ? (1U << lane) : 0U);
    if (secondary < params.count) {
        indexes[secondary] = uchar(match.y);
    }
    if (lane == 0) {
        repairs[2U * tile + 1U] = mask;
    }
}
