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
