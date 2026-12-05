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
