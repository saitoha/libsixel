// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct StuckiFloat32Params {
    uint width, height, colors, serpentine;
    float inner_low, inner_high;
};

enum StuckiFloat32Reason {
    stucki_float32_recheck = 1,
    stucki_float32_cpu_carry = 2
};

struct StuckiFloat32Cursor {
    uint next, reason, selected;
    float corrected[3];
};

static uint
stucki_float32_nearest(float3 query, device const packed_float3 *palette,
                   uint colors)
{
    uint index = 0;
    float best = INFINITY;
    float second = INFINITY;
    for (uint i = 0; i < colors; ++i) {
        float3 gap = query - float3(palette[i]);
        float distance = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
        if (!isfinite(distance)) {
            return colors;
        }
        if (distance < best) {
            second = best;
            best = distance;
            index = i;
        } else {
            second = min(second, distance);
        }
    }
    // Bound the subtraction, square and sum error in both distances.
    // Include an absolute allowance for underflow in the squared terms.
    float margin = second * 0x1p-19f + 0x1p-118f;
    return colors == 1 || second - best > margin ? index : colors;
}

/* Metal can flush denormals. If all nonzero operands are at least 2^-95,
 * the subtraction, weighted taps and any cancellation in the destination
 * stay normal. Preserve the operands in memory for the CPU otherwise. */
static bool
stucki_float32_small(float3 sample)
{
    uint3 magnitude = as_type<uint3>(sample) & 0x7fffffffu;
    const uint minimum_normal_operand = 0x10000000u; // 2^-95
    return any((magnitude != 0u) & (magnitude < minimum_normal_operand));
}

struct StuckiFloat32Tap {
    int dx;
    uint dy;
    float weight;
};

// Each ratio is rounded to FP32 before it multiplies the residual.
constant StuckiFloat32Tap stucki_float32_taps[] = {
    {  1, 0, 0x1.861862p-3f },
    {  2, 0, 0x1.861862p-4f },
    { -2, 1, 0x1.861862p-5f },
    { -1, 1, 0x1.861862p-4f },
    {  0, 1, 0x1.861862p-3f },
    {  1, 1, 0x1.861862p-4f },
    {  2, 1, 0x1.861862p-5f },
    { -2, 2, 0x1.861862p-6f },
    { -1, 2, 0x1.861862p-5f },
    {  0, 2, 0x1.861862p-4f },
    {  1, 2, 0x1.861862p-5f },
    {  2, 2, 0x1.861862p-6f }
};

/* Accel: DITHER-STUCKI metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_stucki(
    device packed_float3 *pixels [[buffer(0)]],
    device const packed_float3 *palette [[buffer(1)]],
    device uchar *indexes [[buffer(2)]],
    device StuckiFloat32Cursor &cursor [[buffer(3)]],
    constant StuckiFloat32Params &params [[buffer(4)]])
{
    // Keep the CPU visitation order, including the mirrored taps on odd
    // rows. Bound each dispatch to let long scans yield between commands.
    const uint pixels_count = params.width * params.height;
    const uint end = cursor.next + min(8192u, pixels_count - cursor.next);
    for (uint next = cursor.next; next < end; ++next) {
        uint y = next / params.width;
        uint column = next % params.width;
        bool reverse = params.serpentine != 0 && (y & 1u) != 0;
        uint x = reverse ? params.width - 1u - column : column;
        int step = reverse ? -1 : 1;
        uint pos = y * params.width + x;
        float3 query = float3(pixels[pos]);
        uint index;
        if (cursor.reason != 0) {
            query = float3(cursor.corrected[0], cursor.corrected[1],
                           cursor.corrected[2]);
            index = cursor.selected;
            cursor.reason = 0;
        } else {
            index = params.colors;
            if (all(isfinite(query)) && all(query >= params.inner_low) &&
                    all(query <= params.inner_high)) {
                index = stucki_float32_nearest(query, palette, params.colors);
            }
            if (index == params.colors) {
                // Leave this pixel and all downstream feedback untouched.
                cursor.next = next;
                cursor.reason = stucki_float32_recheck;
                return;
            }
        }
        float3 selected = float3(palette[index]);
        bool small = stucki_float32_small(query) ||
                     stucki_float32_small(selected);
        // Collect only in-frame neighbors, in CPU order, before modifying
        // any of them. Mirroring the column also mirrors the horizontal taps.
        uint targets[12];
        uint taps[12];
        uint count = 0;
        for (uint i = 0; !small && i < 12u; ++i) {
            int dx = stucki_float32_taps[i].dx;
            uint row = y + stucki_float32_taps[i].dy;
            if (row < params.height && column + dx < params.width) {
                uint target = row * params.width + x + step * dx;
                small = stucki_float32_small(float3(pixels[target]));
                targets[count] = target;
                taps[count++] = i;
            }
        }
        if (small) {
            cursor.next = next;
            cursor.selected = index;
            cursor.corrected[0] = query.x;
            cursor.corrected[1] = query.y;
            cursor.corrected[2] = query.z;
            cursor.reason = stucki_float32_cpu_carry;
            return;
        }
        // Round the weighted residual before adding it to its destination.
        float3 error = query - selected;
        indexes[pos] = uchar(index);
        for (uint i = 0; i < count; ++i) {
            float3 delta = error * stucki_float32_taps[taps[i]].weight;
            pixels[targets[i]] = float3(pixels[targets[i]]) + delta;
        }
    }
    cursor.next = end;
}
