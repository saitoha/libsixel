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
    device atomic_uint *repairs [[buffer(4)]],
    constant BlockcullFP32Params &params [[buffer(5)]],
    uint grid_group [[threadgroup_position_in_grid]],
    uint local [[thread_index_in_threadgroup]],
    uint lane [[thread_index_in_simdgroup]],
    uint group [[simdgroup_index_in_threadgroup]])
{
    threadgroup uchar candidates[BLOCKCULL_FP32_DIFFUSION_GROUPS][256];
    /* Share the box and palette reads across two samples per lane.
     * Short palettes go straight to the point scan. */
    bool cull = params.colors > 32U;
    uint tile = grid_group * 4u + local / BLOCKCULL_FP32_TILE_THREADS;
    uint position = local % BLOCKCULL_FP32_TILE_THREADS;
    if (tile >= (cull ? params.tiles :
            (params.count - 1u) / BLOCKCULL_FP32_TILE_THREADS + 1u)) {
        return;
    }
    uint2 origin = blockcull_fp32_tile_origin(tile % params.tiles_x,
                                              tile / params.tiles_x);
    uint primary = cull ? blockcull_fp32_tile_index(params, origin, position)
                        : tile * BLOCKCULL_FP32_TILE_THREADS + position;
    uint secondary = cull ? blockcull_fp32_tile_index(params, origin,
        position + BLOCKCULL_FP32_TILE_THREADS) : params.count;
    float3 q = blockcull_fp32_sample(pixels, tail, params, primary);
    float3 r = cull ? blockcull_fp32_sample(pixels, tail, params, secondary)
                    : float3(INFINITY);
    uint2 match = lookup_rgbf32_tile_pair(q, 0.0f, r, 0.0f, palette,
                                           params.colors, candidates[group],
                                           lane);
    bool repair = primary < params.count && match.x >= params.colors;
    uint mask = simd_sum(repair ? (1u << position) : 0u);
    if (primary < params.count) {
        indexes[primary] = uchar(match.x);
    }
    /* Narrower groups supply disjoint bits of the same repair word. */
    if (lane == 0u && mask != 0u) {
        atomic_fetch_or_explicit(repairs + (cull ? 2u * tile : tile),
                                 mask, memory_order_relaxed);
    }
    if (!cull) return;
    repair = secondary < params.count && match.y >= params.colors;
    mask = simd_sum(repair ? (1u << position) : 0u);
    if (secondary < params.count) {
        indexes[secondary] = uchar(match.y);
    }
    if (lane == 0u && mask != 0u) {
        atomic_fetch_or_explicit(repairs + 2u * tile + 1u, mask,
                                 memory_order_relaxed);
    }
}
