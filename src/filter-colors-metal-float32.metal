/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct srgb_params {
    uint count, first, entries;
};

struct srgb_repair_entry {
    uint key;
    float value;
};

static bool rounded_srgb(float base, float correction, float guard,
                         thread float &result)
{
    result = base + correction;
    const uint bits = as_type<uint>(result);
    const float residual = correction - (result - base);
    const float lower = 0.5f * (result - as_type<float>(bits - 1u));
    const float upper = 0.5f * (as_type<float>(bits + 1u) - result);
    return residual - guard > -lower && residual + guard < upper;
}

/* Both the full-frame converter and resident consumers certify the
 * same gamma bits before using them as color keys. */
static uint
srgb_transfer(uint bits, device const float4 *table,
              constant srgb_repair_entry *exact, uint first, uint entries,
              thread bool &uncertain)
{
    uncertain = false;
    const uint magnitude = bits & 0x7fffffffu;
    const float x = as_type<float>(magnitude);
    float y = 0.0f;
    if (magnitude != 0u) {
        if (magnitude <= 0x3b4d2e1bu && magnitude >= 0x33800000u) {
            const float hi = 0x1.9d70a4p3f;  // High part of 12.92.
            const float lo = -0x1.47ae14p-24f;
            const float base = x * hi;
            const float d = fma(x, hi, -base) + x * lo;
            uncertain = !rounded_srgb(base, d, base * 1e-12f, y);
        } else {
            const uint index = (magnitude >> 12u) - first;
            if (index >= entries || magnitude < 0x3b4d2e1cu) {
                uncertain = true;
            } else {
                const float4 c = table[index];
                const float t = float(magnitude & 4095u) / 4096.0f;
                const float d = fma(fma(t, c.w, c.z), t, c.y);
                // Cover Taylor truncation and FP32 coefficient/evaluation
                // error before accepting round-to-nearest. Midpoint and
                // out-of-domain cases are evaluated by the CPU.
                const float guard = c.x * 1e-10f +
                    (abs(c.y) + abs(c.z) + abs(c.w)) * 6e-7f;
                uncertain = !rounded_srgb(c.x, d, guard, y);
            }
        }
    }
    y = as_type<float>(as_type<uint>(y) | (bits & 0x80000000u));
    if (uncertain && magnitude < 0x7f800000u) {
        // The host only publishes CPU-rounded results after completion.
        const uint slot = (bits ^ (bits >> 11u) ^ (bits >> 21u)) & 255u;
        const srgb_repair_entry entry = exact[slot];
        if (entry.key == bits) {
            y = entry.value;
            uncertain = false;
        }
    }
    return as_type<uint>(y);
}

#ifndef LIBSIXEL_SRGB_TRANSFER_ONLY
/* Accel: COLORSPACE-SRGB-FLOAT32 metal-fp32 */
kernel void colors_srgb_float32(device const float *source [[buffer(0)]],
    device float *destination [[buffer(1)]],
    device const float4 *table [[buffer(2)]],
    device uint *repair [[buffer(3)]],
    constant srgb_params &p [[buffer(4)]],
    constant srgb_repair_entry *exact [[buffer(5)]],
    uint id [[thread_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]])
{
    bool uncertain = false;
    if (id < p.count) {
        const uint bits = as_type<uint>(source[id]);
        destination[id] = as_type<float>(srgb_transfer(bits, table, exact,
            p.first, p.entries, uncertain));
    }
    const uint mask = simd_sum(uncertain ? 1u << lane : 0u);
    if (lane == 0u) repair[id >> 5u] = mask;
}
#endif
