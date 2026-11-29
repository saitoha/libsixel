/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct BluenoiseParams {
    uint count, colors, width;
    uint phase_x, phase_y, channel_rgb;
    uint gradient_width, gradient_height, gradient_size;
    float strength;
};

/* Match the CPU's two-tap, channel-offset 64x64 mask. The host
 * supplies taps rounded with the CPU normalization expression. */
static float
bluenoise_sample(device const float *tile, uint x, uint y, uint c,
    constant BluenoiseParams &params)
{
    uint offset_x, offset_y, ix, iy, ix1, iy1;

    offset_x = params.channel_rgb * (c + 1u) * 17u;
    offset_y = params.channel_rgb * (c + 1u) * 31u;
    ix = (x + params.phase_x + offset_x) & 63u;
    iy = (y + params.phase_y + offset_y) & 63u;
    ix1 = (ix + 13u) & 63u;
    iy1 = (iy + 29u) & 63u;
    return (tile[iy * 64u + ix] + tile[iy1 * 64u + ix1]) - 1.0f;
}

#if defined(BLUE_FP32_LOOKUP_PROGRAM)
constant uint blue_rgbf32_recheck_limit = 1024u;
#endif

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
    device const uchar *workspace [[buffer(7)]],
    device uint *recheck_state [[buffer(8)]],
    device const packed_float3 *tail [[buffer(9)]],
    constant uint &tail_start [[buffer(10)]],
    device uchar *index_tail [[buffer(11)]],
    constant uint &index_tail_start [[buffer(12)]],
#endif
    uint gid [[thread_position_in_grid]])
{
    uint x, y;
    size_t offset;
    float weight;
    float3 sample, noise, shift, query, uncertainty;
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    uint index;
#else
    uint i, index;
    float3 gap;
    float minimum, best_lower, best_upper, other_lower;
    float distance, margin, lower, upper;
    ushort const uncertain = 256;
#endif

    if (gid >= params.count) {
        return;
    }
    x = gid % params.width;
    y = gid / params.width;
    weight = 1.0f;
    if (x < params.gradient_width && y < params.gradient_height) {
        offset = (size_t)y * params.gradient_width + x;
        if (offset < params.gradient_size)
            weight = weights[gradient[offset]];
    }
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    sample = gid < tail_start ? float3(pixels[gid])
        : float3(tail[gid - tail_start]);
#else
    sample = float3(pixels[gid]);
#endif
    noise = float3(bluenoise_sample(tile, x, y, 0u, params),
                   bluenoise_sample(tile, x, y, 1u, params),
                   bluenoise_sample(tile, x, y, 2u, params));
    noise = (noise * params.strength) * weight;
    shift = noise * (32.0f / 255.0f);
    query = sample + shift;

    /* Bound the query change from multiply/add rounding on CPU and GPU,
     * including contraction of the final add and subnormal operands. */
    uncertainty = (abs(sample) + abs(shift)) * 0x1p-21f + 0x1p-116f;
#if defined(BLUE_FP32_LOOKUP_PROGRAM)
    /* Twice the L1 bound conservatively covers norm and endpoint rounding. */
    float error = 2.0f * (uncertainty.x + uncertainty.y + uncertainty.z);
    index = lookup_rgbf32_certified(query, palette, params.colors,
                                    workspace, error);
    if (index >= params.colors) {
        device atomic_uint *flags = (device atomic_uint *)recheck_state;
        if (params.colors < 256u) {
            /* Reserve 255 for uncertain output. Once the sparse list
             * fills, the host finds those entries in the byte plane. */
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
}
