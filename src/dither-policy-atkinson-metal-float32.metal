// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct AtkinsonFloat32Params {
    uint width, height, colors, serpentine;
    float inner_low, inner_high;
};

enum AtkinsonFloat32Reason {
    atkinson_float32_recheck = 1,
    atkinson_float32_cpu_carry = 2
};

struct AtkinsonFloat32Cursor {
    uint next, reason, selected;
    float corrected[3];
};

static uint
atkinson_float32_nearest(float3 query, device const packed_float3 *palette,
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
atkinson_float32_small(float3 sample)
{
    uint3 magnitude = as_type<uint3>(sample) & 0x7fffffffu;
    const uint minimum_normal_operand = 0x10000000u; // 2^-95
    return any((magnitude != 0u) & (magnitude < minimum_normal_operand));
}

/* Accel: DITHER-ATKINSON metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_atkinson(
    device packed_float3 *pixels [[buffer(0)]],
    device const packed_float3 *palette [[buffer(1)]],
    device uchar *indexes [[buffer(2)]],
    device AtkinsonFloat32Cursor &cursor [[buffer(3)]],
    constant AtkinsonFloat32Params &params [[buffer(4)]])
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
        uint below = pos + params.width;
        bool forward = column + 1u < params.width;
        bool down = y + 1u < params.height;
        // Both the underflow check and the update use these clipped taps.
        uint targets[6];
        uint count = 0;
        if (forward) {
            targets[count++] = pos + step;
        }
        if (column + 2u < params.width) {
            targets[count++] = pos + 2 * step;
        }
        if (down) {
            if (column > 0) {
                targets[count++] = below - step;
            }
            targets[count++] = below;
            if (forward) {
                targets[count++] = below + step;
            }
        }
        if (y + 2u < params.height) {
            targets[count++] = below + params.width;
        }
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
                index = atkinson_float32_nearest(query, palette, params.colors);
            }
            if (index == params.colors) {
                // Leave this pixel and all downstream feedback untouched.
                cursor.next = next;
                cursor.reason = atkinson_float32_recheck;
                return;
            }
        }
        float3 selected = float3(palette[index]);
        bool small = atkinson_float32_small(query) ||
                     atkinson_float32_small(selected);
        for (uint i = 0; !small && i < count; ++i) {
            small = atkinson_float32_small(float3(pixels[targets[i]]));
        }
        if (small) {
            cursor.next = next;
            cursor.selected = index;
            cursor.corrected[0] = query.x;
            cursor.corrected[1] = query.y;
            cursor.corrected[2] = query.z;
            cursor.reason = atkinson_float32_cpu_carry;
            return;
        }
        // Round the 1/8 residual before adding it to any destination.
        // Each valid tap receives the same share, even at an image edge.
        float3 error = query - selected;
        float3 delta = error * (1.0f / 8.0f);
        indexes[pos] = uchar(index);
        for (uint i = 0; i < count; ++i) {
            pixels[targets[i]] = float3(pixels[targets[i]]) + delta;
        }
    }
    cursor.next = end;
}
