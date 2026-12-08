/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct sample_float32_grid {
    uint width, first_word, step, columns, count;
};

/* Accel: SAMPLE-GRID-GATHER metal-fp32 */
kernel void sample_grid_float32(device const uint *pixels [[buffer(0)]],
    device packed_uint3 *samples [[buffer(1)]],
    constant sample_float32_grid &p [[buffer(2)]],
    uint i [[thread_position_in_grid]])
{
    if (i >= p.count) return;
    uint row = i / p.columns;
    uint col = i % p.columns;
    uint word = p.first_word + (row * p.width + col) * p.step * 3;
    // A gather preserves every channel bit, including NaNs and signed zero.
    samples[i] = packed_uint3(pixels[word], pixels[word + 1], pixels[word + 2]);
}

struct SampleSolidFloat32Params {
    uint width, height, x, y, points, rows;
    float tolerance;
};

static bool
sample_solid_float32_line(device const packed_float3 *pixels, int x, int y,
    constant SampleSolidFloat32Params &p, int dx, int dy, float3 center)
{
    if (x - 2 * dx < 0 || x + 2 * dx >= int(p.width) ||
            y - 2 * dy < 0 || y + 2 * dy >= int(p.height))
        return false;
    for (int i = -2; i <= 2; ++i) {
        float3 value = float3(pixels[(y + i * dy) * p.width + x + i * dx]);
        if (!all(abs(value - center) <= p.tolerance))
            return false;
    }
    return true;
}

/* Each 4-bit RGB cell records a count and three 64-bit fixed-point sums.
 * Add the low word first and propagate its carry. SIMD reduces contention
 * on flat areas. The sum and final anchor order are deterministic. */
/* Accel: SAMPLE-VARY-POINTS metal-fp32 */
kernel void sample_solid_float32(
    device const packed_float3 *pixels [[buffer(0)]],
    device atomic_uint *cells [[buffer(1)]],
    constant SampleSolidFloat32Params &p [[buffer(2)]],
    uint2 gid [[thread_position_in_grid]])
{
    uint key = 0xffffffffu;
    uint3 value = 0u;
    if (gid.x < p.points && gid.y < p.rows) {
        int x = int(p.x + 3 * gid.x), y = int(p.y + 3 * gid.y);
        float3 v = float3(pixels[y * p.width + x]);
        if (all(v >= 0.0f) && all(v <= 1.0f) &&
                (sample_solid_float32_line(pixels, x, y, p, 1, 0, v) ||
                 sample_solid_float32_line(pixels, x, y, p, 0, 1, v))) {
            value = uint3(v * 16777216.0f);
            uint3 bucket = min(value >> 20u, 15u);
            key = (bucket.x << 8u) | (bucket.y << 4u) | bucket.z;
        }
    }
    while (simd_any(key != 0xffffffffu)) {
        uint cell = simd_min(key);
        bool mine = key == cell;
        uint count = simd_sum(mine ? 1u : 0u);
        uint3 sum = uint3(simd_sum(mine ? value.x : 0u),
                          simd_sum(mine ? value.y : 0u),
                          simd_sum(mine ? value.z : 0u));
        if (simd_is_first()) {
            device atomic_uint *out = cells + 7u * cell;
            atomic_fetch_add_explicit(out, count, memory_order_relaxed);
            for (uint c = 0; c < 3u; ++c) {
                uint low = atomic_fetch_add_explicit(out + 1u + c, sum[c],
                    memory_order_relaxed);
                if (low + sum[c] < low)
                    atomic_fetch_add_explicit(out + 4u + c, 1u,
                        memory_order_relaxed);
            }
        }
        if (mine)
            key = 0xffffffffu;
    }
}
