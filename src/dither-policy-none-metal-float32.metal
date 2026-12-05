/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

static ushort
rgbf32_none_index(float3 query, constant const packed_float3 *palette,
    uint count)
{
    float3 gap;
    float minimum, next, distance, margin;
    uint i, index;
    // The sentinel is outside all 256 legal palette registers.
    ushort const uncertain = 256;

    minimum = INFINITY;
    next = INFINITY;
    index = 0;
    for (i = 0; i < count; ++i) {
        gap = query - float3(palette[i]);
        distance = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
        if (!isfinite(distance)) {
            return uncertain;
        }
        if (distance < minimum) {
            next = minimum;
            minimum = distance;
            index = i;
        } else {
            next = min(next, distance);
        }
    }
    /* Each distance uses three subtractions, three products and two
     * additions on nonnegative squares. Sixteen FP32 epsilons at the
     * larger distance cover both distances' rounding and the gap test.
     * The absolute term covers flush-to-zero in the subnormal range.
     * The host resolves overlapping intervals with the scalar FP64
     * lookup, including ties and distances outside the FP32 domain. */
    margin = next * 0x1p-19f + 0x1p-118f;
    return count == 1 || next - minimum > margin
        ? ushort(index) : uncertain;
}

/* Accel: PALETTE-MAP metal-fp32 */
/* Accel: DITHER-NONE metal-fp32 */
/* Accel: LOOKUP-NONE metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_none(
    device const packed_float3 *pixels [[buffer(0)]],
    constant const packed_float3 *palette [[buffer(1)]],
    device ushort *indexes [[buffer(2)]],
    constant uint2 &counts [[buffer(3)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid < counts.x) {
        indexes[gid] = rgbf32_none_index(float3(pixels[gid]),
            palette, counts.y);
    }
}

struct rgbf32_delta_params {
    uint pixels, colors, width, stride, origin, enabled;
    uint threshold, tiled, height;
};

/* A skip byte uses the indexed-frame paint/keep/approximate encoding.
 * The CPU resolves values close to either scalar decision boundary. */
static uchar
rgbf32_none_delta(float3 query, uchar3 history, uchar3 candidate,
    constant const float *levels, float threshold)
{
    float3 old = float3(levels[history.x], levels[history.y],
        levels[history.z]);
    if (all((as_type<uint3>(query) & 0x7fffffffu) ==
            (as_type<uint3>(old) & 0x7fffffffu))) return 1;
    float3 a = query - old;
    float limit = max(abs(a.x), max(abs(a.y), abs(a.z)));
    float threshold_error = max(limit, threshold) * 0x1p-20f + 0x1p-118f;
    if (threshold > 0.0f && abs(limit - threshold) <= threshold_error)
        return 255;
    if (threshold > 0.0f && limit < threshold) return 3;
    if (all(history == candidate)) return 1;
    float3 next = float3(levels[candidate.x], levels[candidate.y],
        levels[candidate.z]);
    float3 b = query - next;
    float da = (a.x * a.x + a.y * a.y) + a.z * a.z;
    float db = (b.x * b.x + b.y * b.y) + b.z * b.z;
    float error = max(da, db) * 0x1p-19f + 0x1p-118f;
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
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.pixels) return;
    float3 query = float3(pixels[gid]);
#if defined(RGBF32_DELTA_LOOKUP)
    uint index = lookup_rgbf32_certified(query, palette, params.colors,
        workspace, 0.0f);
#else
    uint index = rgbf32_none_index(query, palette, params.colors);
#endif
    uchar decision = index >= params.colors ? 255 : 0;
    if (params.enabled && decision == 0) {
        uint x = gid % params.width, y = gid / params.width;
        uint offset = params.origin + y * params.stride + x;
        if (valid[offset]) {
            uint code = params.threshold;
            if (params.tiled) {
                uint cell = (y & 63u) * 64u + (x & 63u);
                code = (thresholds[cell / 4] >> ((cell % 4) * 8)) & 255u;
            }
            uchar3 old = uchar3(history[offset]);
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
                                    float3 diff = query - float3(
                                        levels[old.x], levels[old.y],
                                        levels[old.z]);
                                    float luma = abs(dot(diff,
                                        float3(54.0f, 183.0f, 19.0f)));
                                    float limit = 1024.0f / 255.0f;
                                    /* Reevaluate only the middle-band luma
                                     * boundary with the CPU's FP64 sum. */
                                    uncertain_luma = abs(luma - limit) <=
                                        (dot(abs(diff), float3(54, 183, 19)) +
                                         limit) * 0x1p-20f;
                                    if (luma <= limit) code = 16u;
                                }
                            }
                        }
                    }
                    code = min(code, params.threshold);
                }
            }
            decision = uncertain_luma ? 255 : rgbf32_none_delta(query, old,
                uchar3(wire[index]), levels, levels[code]);
        }
    }
    if (decision == 255)
        atomic_fetch_or_explicit(uncertain + (gid >> 5),
            1u << (gid & 31), memory_order_relaxed);
    indexes[gid] = uchar(index);
    skip[gid] = decision;
}
