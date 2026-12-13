/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct BluenoiseParams {
    uint count, colors, width, height;
    uint phase_x, phase_y, channel_rgb;
    uint gradient_width, gradient_height, gradient_size;
    float strength;
    uint row_grid, sparse_rechecks;
};

/* Match the CPU's two-tap, channel-offset 64x64 mask. The host
 * supplies taps rounded with the CPU normalization expression. */
static float
bluenoise_sample(device const float *tile, uint x, uint y, uint c,
    constant BluenoiseParams &params)
{
    uint offset_x, offset_y, ix, iy;

    offset_x = params.channel_rgb * (c + 1u) * 17u;
    offset_y = params.channel_rgb * (c + 1u) * 31u;
    ix = (x + params.phase_x + offset_x) & 63u;
    iy = (y + params.phase_y + offset_y) & 63u;
    return tile[iy * 64u + ix];
}

#if defined(BLUE_FP32_LOOKUP_PROGRAM)
constant uint blue_rgbf32_recheck_limit = 1024u;
#endif

/* Form exactly the dither's palette-space query and bound the CPU/GPU
 * rounding difference before passing it to the selected lookup. */
static float3 blue_rgbf32_query(float3 sample, uint x, uint y,
    constant BluenoiseParams &params,
    device const float *tile, device const uchar *gradient,
    constant const float *weights,
    thread float3 &uncertainty)
{
    size_t offset;
    float weight;
    float3 noise, shift, query;

    weight = 1.0f;
    if (x < params.gradient_width && y < params.gradient_height) {
        offset = (size_t)y * params.gradient_width + x;
        if (offset < params.gradient_size)
            weight = weights[gradient[offset]];
    }
    noise = float3(bluenoise_sample(tile, x, y, 0u, params));
    if (params.channel_rgb != 0u) {
        noise.y = bluenoise_sample(tile, x, y, 1u, params);
        noise.z = bluenoise_sample(tile, x, y, 2u, params);
    }
    noise = (noise * params.strength) * weight;
    shift = noise * (32.0f / 255.0f);
    query = sample + shift;

    /* Bound the query change from multiply/add rounding on CPU and GPU,
     * including contraction of the final add and subnormal operands. */
    uncertainty = (abs(sample) + abs(shift)) * 0x1p-21f + 0x1p-116f;
    return query;
}

#if defined(BLUE_FP32_LOOKUP_PROGRAM)
static void blue_rgbf32_write_index(uint gid, uint index, uint colors,
    device uchar *packed_indexes, device uchar *index_tail,
    uint index_tail_start, device uint *recheck_state, bool sparse)
{
    if (index >= colors) {
        device atomic_uint *flags = (device atomic_uint *)recheck_state;
        if (sparse) {
            /* Use 255 for an ambiguous output. If the sparse list fills,
             * the host also checks valid 255s when the palette has 256. */
            if (atomic_load_explicit(flags, memory_order_relaxed) <=
                    blue_rgbf32_recheck_limit) {
                uint slot = atomic_fetch_add_explicit(flags, 1u,
                                                     memory_order_relaxed);
                if (slot < blue_rgbf32_recheck_limit)
                    recheck_state[1u + slot] = gid;
            }
            index = 255u;
        } else {
            atomic_fetch_or_explicit(&flags[gid / 32u], 1u << (gid % 32u),
                                     memory_order_relaxed);
        }
    }
    if (gid < index_tail_start) {
        packed_indexes[gid] = uchar(index);
    } else {
        index_tail[gid - index_tail_start] = uchar(index);
    }
}
#endif

#if !defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
/* Accel: DITHER-BLUENOISE metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_bluenoise(
    device const packed_float3 *pixels [[buffer(0)]],
    constant const packed_float3 *palette [[buffer(1)]],
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    device uchar *packed_indexes [[buffer(2)]],
#else
    device ushort *indexes [[buffer(2)]],
#endif
    constant BluenoiseParams &params [[buffer(3)]],
    device const float *tile [[buffer(4)]],
    device const uchar *gradient [[buffer(5)]],
    constant const float *weights [[buffer(6)]],
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
#if !defined(SIXEL_RGBF32_TILE_LOOKUP)
    device const uchar *workspace [[buffer(7)]],
#endif
    device uint *recheck_state [[buffer(8)]],
    device const packed_float3 *tail [[buffer(9)]],
    constant uint &tail_start [[buffer(10)]],
    device uchar *index_tail [[buffer(11)]],
    constant uint &index_tail_start [[buffer(12)]],
#endif
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    uint2 position [[thread_position_in_grid]],
    uint2 grid_group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]],
    uint group [[simdgroup_index_in_threadgroup]],
    uint groups [[simdgroups_per_threadgroup]],
    uint simd_width [[threads_per_simdgroup]])
#else
    uint2 position [[thread_position_in_grid]])
#endif
{
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    threadgroup uchar candidates[8][256];
    uint gid = position.x;
    bool cull = params.colors > 32u;
    uint primary = gid;
    uint secondary = params.count;
    uint2 xy = uint2(0u);
    uint2 second_xy = uint2(0u);
    if (cull) {
        uint2 origin = blockcull_fp32_tile_origin(
            grid_group.x * groups + group, grid_group.y, simd_width);
        if (origin.x >= params.width) {
            return;
        }
        xy = origin + uint2(lane % 8u, lane / 8u);
        second_xy = xy + uint2(0u, simd_width / 8u);
        primary = xy.x < params.width && xy.y < params.height
            ? xy.y * params.width + xy.x : params.count;
        secondary = second_xy.x < params.width && second_xy.y < params.height
            ? second_xy.y * params.width + second_xy.x : params.count;
    } else {
        if (gid >= params.count) {
            return;
        }
        xy = uint2(gid % params.width, gid / params.width);
    }

    float3 q = float3(INFINITY);
    float3 r = float3(INFINITY);
    float3 q_uncertainty = float3(0.0f);
    float3 r_uncertainty = float3(0.0f);
    if (primary < params.count) {
        float3 rgb = primary < tail_start ? float3(pixels[primary])
            : float3(tail[primary - tail_start]);
        q = blue_rgbf32_query(rgb, xy.x, xy.y, params, tile, gradient,
            weights, q_uncertainty);
    }
    if (secondary < params.count) {
        float3 rgb = secondary < tail_start ? float3(pixels[secondary])
            : float3(tail[secondary - tail_start]);
        r = blue_rgbf32_query(rgb, second_xy.x, second_xy.y, params, tile,
            gradient, weights, r_uncertainty);
    }

    /* Twice the L1 bound covers norm and tile endpoint rounding. */
    float q_error = 2.0f *
        (q_uncertainty.x + q_uncertainty.y + q_uncertainty.z);
    float r_error = 2.0f *
        (r_uncertainty.x + r_uncertainty.y + r_uncertainty.z);
    uint2 match = lookup_rgbf32_tile_pair(q, q_error, r, r_error, palette,
                                         params.colors, candidates[group],
                                         lane);
    if (primary < params.count) {
        blue_rgbf32_write_index(primary, match.x, params.colors, packed_indexes,
            index_tail, index_tail_start, recheck_state, true);
    }
    if (secondary < params.count) {
        blue_rgbf32_write_index(secondary, match.y, params.colors,
            packed_indexes, index_tail, index_tail_start, recheck_state, true);
    }
#else
    uint gid;
    uint2 xy;
    float3 sample, query, uncertainty;
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    uint index;
#else
    uint i, index;
    float3 gap;
    float minimum, best_lower, best_upper, other_lower;
    float distance, margin, lower, upper;
    ushort const uncertain = 256;
#endif

    if (params.row_grid != 0u) {
        if (position.x >= params.width) return;
        gid = position.y * params.width + position.x;
        xy = position;
    } else {
        gid = position.x;
        if (gid >= params.count) return;
        xy = uint2(gid % params.width, gid / params.width);
    }
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    sample = gid < tail_start ? float3(pixels[gid])
        : float3(tail[gid - tail_start]);
#else
    sample = float3(pixels[gid]);
#endif
    query = blue_rgbf32_query(sample, xy.x, xy.y,
        params, tile, gradient, weights, uncertainty);
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    /* Twice the L1 bound conservatively covers norm and endpoint rounding. */
    float error = 2.0f * (uncertainty.x + uncertainty.y + uncertainty.z);
    index = lookup_rgbf32_certified(query, palette, params.colors,
                                    workspace, error);
    blue_rgbf32_write_index(gid, index, params.colors, packed_indexes,
        index_tail, index_tail_start, recheck_state,
        params.sparse_rechecks != 0u);
#else
    minimum = INFINITY;
    best_lower = INFINITY;
    best_upper = INFINITY;
    other_lower = INFINITY;
    index = 0;
    for (i = 0; i < params.colors; ++i) {
        gap = query - float3(palette[i]);
        distance = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
        /* Propagate the query bound through the squared norm and leave
         * slack for each subtraction, product, sum and interval endpoint. */
        margin = distance * 0x1p-20f + 0x1p-118f +
            2.0f * dot(2.0f * abs(gap) + uncertainty, uncertainty);
        lower = max(0.0f, distance - margin);
        upper = distance + margin;
        if (!isfinite(upper)) {
            indexes[gid] = uncertain;
            return;
        }
        if (distance < minimum) {
            other_lower = min(other_lower, best_lower);
            minimum = distance;
            best_lower = lower;
            best_upper = upper;
            index = i;
        } else {
            other_lower = min(other_lower, lower);
        }
    }
    indexes[gid] = best_upper < other_lower ? ushort(index) : uncertain;
#endif
#endif
}

#endif

#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
static float3 rgbf32_retained_query(float3 sample, uint x, uint y,
    constant uchar *parameters, device const float *noise,
    device const uchar *gradient, constant const float *weights,
    thread float3 &error)
{
    return blue_rgbf32_query(sample, x, y,
        *(constant BluenoiseParams *)parameters, noise, gradient, weights,
        error);
}
#endif
