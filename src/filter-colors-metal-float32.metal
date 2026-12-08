/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

#ifndef LIBSIXEL_OKLAB_INPUT_ONLY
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
#endif

#if defined(LIBSIXEL_OKLAB_INPUT_ONLY)
struct oklab_input_tables {
    float2 primary[3][256][3];
    packed_float3 neutral[256];
    float2 lms_to_oklab[9];
};

// Preserve the residual around the CPU float32 rounding boundary.
static float2 oklab_input_sum(float2 a, float2 b)
{
    float leading = a.x + b.x;
    float term = leading - a.x;
    float error = ((a.x - (leading - term)) + (b.x - term)) + (a.y + b.y);
    float rounded = leading + error;
    return float2(rounded, (leading - rounded) + error);
}

static float2 oklab_input_product(float2 a, float2 b)
{
    float leading = a.x * b.x;
    float error = (fma(a.x, b.x, -leading) + a.x * b.y) + a.y * b.x;
    float rounded = leading + error;
    return float2(rounded, (leading - rounded) + error);
}

static float2 oklab_input_root(float2 value)
{
    float2 root(powr(value.x, 1.0f / 3.0f), 0.0f);
    float inverse_slope = 1.0f / (3.0f * root.x * root.x);
    // The initial FP32 power is only an estimate. Two residual updates
    // preserve accuracy through the subtractive chroma rows.
    for (uint i = 0; i < 2; ++i) {
        float2 cube = oklab_input_product(oklab_input_product(root, root),
            root);
        float2 error = oklab_input_sum(value, -cube);
        root = oklab_input_sum(root, float2(error.x * inverse_slope, 0.0f));
    }
    return root;
}

static bool oklab_input_near_midpoint(float2 value)
{
    if (value.x == 0.0f) return true;
    float adjacent = nextafter(value.x, copysign(INFINITY, value.y));
    float midpoint = 0.5f * abs(adjacent - value.x);
    // Cover residual matrix and cube-root error, including cancellation.
    return abs(abs(value.y) - midpoint) <= 0x1p-44f;
}

/* Accel: COLORSPACE-OKLAB-FLOAT32 metal-fp32 */
kernel void colors_oklab_float32(
    device const packed_uchar3 *source [[buffer(0)]],
    device packed_float3 *destination [[buffer(1)]],
    device const oklab_input_tables &tables [[buffer(2)]],
    device atomic_uint *repair [[buffer(3)]],
    constant uint2 &params [[buffer(4)]],
    uint id [[thread_position_in_grid]])
{
    if (id >= params.x) return;
    uchar3 rgb = uchar3(source[id]);
    if (rgb.x == rgb.y && rgb.x == rgb.z) {
        destination[id] = tables.neutral[rgb.x];
        return;
    }
    float2 roots[3];
    for (uint i = 0; i < 3; ++i) {
        float2 lms = oklab_input_sum(oklab_input_sum(
            tables.primary[0][rgb.x][i], tables.primary[1][rgb.y][i]),
            tables.primary[2][rgb.z][i]);
        roots[i] = oklab_input_root(lms);
    }
    float3 output;
    bool uncertain = false;
    for (uint i = 0; i < 3; ++i) {
        device const float2 *row = tables.lms_to_oklab + 3 * i;
        float2 channel = oklab_input_sum(oklab_input_sum(
            oklab_input_product(roots[0], row[0]),
            oklab_input_product(roots[1], row[1])),
            oklab_input_product(roots[2], row[2]));
        output[i] = channel.x;
        uncertain |= oklab_input_near_midpoint(channel);
    }
    destination[id] = packed_float3(output);
    if (uncertain) {
        uint slot = atomic_fetch_add_explicit(repair, 1u, memory_order_relaxed);
        if (slot < params.y)
            atomic_store_explicit(repair + 1 + slot, id, memory_order_relaxed);
    }
}
#endif
