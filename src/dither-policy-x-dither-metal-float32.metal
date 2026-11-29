/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct PositionalParams {
    uint count, colors, width;
    float strength;
};

#if defined(X_FP32_LOOKUP_PROGRAM)
constant uint x_rgbf32_recheck_limit = 1024u;
#endif

/* Accel: DITHER-X-DITHER metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_x_dither(
    device const packed_float3 *pixels [[buffer(0)]],
    constant const packed_float3 *palette [[buffer(1)]],
#if defined(X_FP32_LOOKUP_PROGRAM)
    device uchar *packed_indexes [[buffer(2)]],
#else
    device ushort *indexes [[buffer(2)]],
#endif
    constant PositionalParams &params [[buffer(3)]],
#if defined(X_FP32_LOOKUP_PROGRAM)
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
    uint3 phase;
    float3 sample, noise, shift, query, uncertainty;
#if defined(X_FP32_LOOKUP_PROGRAM)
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
    /* Use the low nine coordinate bits for the 512-period XOR mask. */
    x = (gid % params.width) & 511u;
    y = (gid / params.width) & 511u;
    phase = ((x + uint3(0u, 29u, 58u)) ^ (149u * y)) * 1234u;
#if defined(X_FP32_LOOKUP_PROGRAM)
    sample = gid < tail_start ? float3(pixels[gid])
        : float3(tail[gid - tail_start]);
#else
    sample = float3(pixels[gid]);
#endif
    noise = (float3(phase & 511u) / 256.0f - 1.0f) * params.strength;
    shift = noise * (32.0f / 255.0f);
    query = sample + shift;

    /* Bound the query change from multiply/add rounding on CPU and GPU,
     * including contraction of the final add and subnormal operands. */
    uncertainty = (abs(sample) + abs(shift)) * 0x1p-21f + 0x1p-116f;
#if defined(X_FP32_LOOKUP_PROGRAM)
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
                    x_rgbf32_recheck_limit) {
                uint slot = atomic_fetch_add_explicit(flags, 1u,
                                                     memory_order_relaxed);
                if (slot < x_rgbf32_recheck_limit)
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
