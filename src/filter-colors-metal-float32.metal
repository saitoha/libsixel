/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

#if !defined(LIBSIXEL_OKLAB_INPUT_ONLY) && \
    !defined(LIBSIXEL_NAMED_WORKSPACE_ONLY)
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
    uint thread_index [[thread_index_in_threadgroup]],
    uint group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]],
    uint simd_group [[simdgroup_index_in_threadgroup]],
    uint simd_groups [[simdgroups_per_threadgroup]])
{
    threadgroup uint partial[32];
    bool uncertain = false;
    if (id < p.count) {
        const uint bits = as_type<uint>(source[id]);
        destination[id] = as_type<float>(srgb_transfer(bits, table, exact,
            p.first, p.entries, uncertain));
    }
    // The CPU reads one mask per 32-thread workgroup. Some Intel pipelines
    // report a width of 32 to the host but run several SIMD groups.
    const uint mask = simd_or(uncertain ? 1u << thread_index : 0u);
    if (simd_groups == 1u) {
        if (lane == 0u) repair[group] = mask;
        return;
    }
    if (lane == 0u) partial[simd_group] = mask;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (thread_index == 0u) {
        uint combined = 0u;
        for (uint i = 0u; i < simd_groups; ++i) combined |= partial[i];
        repair[group] = combined;
    }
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
    float leading = precise::fma(a.x, 1.0f, b.x);
    float term = leading - a.x;
    float error = ((a.x - (leading - term)) + (b.x - term)) + (a.y + b.y);
    float rounded = leading + error;
    return float2(rounded, (leading - rounded) + error);
}

static float2 oklab_input_product(float2 a, float2 b)
{
    // Anchor the rounded product before recovering its fused residual.
    // Intel's Metal compiler can contract ordinary arithmetic here.
#pragma clang fp contract(off)
#pragma METAL fp contract(off)
    float leading = precise::fma(a.x, b.x, 0.0f);
    float error = (precise::fma(a.x, b.x, -leading) + a.x * b.y) + a.y * b.x;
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

#if defined(LIBSIXEL_NAMED_WORKSPACE_ONLY)
static float native_log_one_plus(float x)
{
    float sum = 1.0f + x;
    return sum == 1.0f ? x : log(sum) * (x / (sum - 1.0f));
}

static float native_exp_minus_one(float x)
{
    if (abs(x) < 0.03125f)
        return x * (1.0f + x * (0.5f + x * (1.0f / 6.0f + x / 24.0f)));
    return exp(x) - 1.0f;
}

// The native coordinate IDs and Lab scaling match sixel_color_geometry.
static float3 native_linear_to_work(float3 rgb, uint space)
{
    if (space == 1u) return rgb;  // Linear sRGB.
    float x = dot(rgb, float3(0.4124564f, 0.3575761f, 0.1804375f));
    float y = dot(rgb, float3(0.2126729f, 0.7151522f, 0.0721750f));
    float z = dot(rgb, float3(0.0193339f, 0.1191920f, 0.9503041f));
    bool din = space == 5u;
    float3 xyz(din ? (1.12f * x - 0.12f * z) /
        (1.12f * 0.95047f - 0.12f * 1.08883f) : x / 0.95047f,
        y, z / 1.08883f);
    float3 f = select((24389.0f / 27.0f * xyz + 16.0f) / 116.0f,
        powr(max(xyz, 0.0f), 1.0f / 3.0f), xyz > 216.0f / 24389.0f);
    float l = 116.0f * f.y - 16.0f;
    float2 ab(500.0f * (f.x - f.y), 200.0f * (f.y - f.z));
    if (!din) return float3(l / 100.0f, ab / 128.0f);

    // Forward DIN99d: rotate by 50 degrees, compress chroma, rotate again.
    const float c = 0.6427876097f, s = 0.7660444431f;
    float2 ef(dot(ab, float2(c, s)), 1.14f * dot(ab, float2(-s, c)));
    float g = length(ef);
    float gain = g > 0.0f ? 0.225f * native_log_one_plus(0.06f * g) / g : 0.0f;
    return float3(3.2522f * native_log_one_plus(0.0036f * l),
        gain * float2(dot(ef, float2(c, -s)), dot(ef, float2(s, c))));
}

static float3 native_work_to_linear(float3 q, uint space)
{
    if (space == 1u) return q;
    bool din = space == 5u;
    float l = q.x * 100.0f;
    float2 ab = q.yz * 128.0f;
    if (din) {
        const float c = 0.6427876097f, s = 0.7660444431f;
        float chroma = length(q.yz);
        float gain = chroma > 0.0f ? native_exp_minus_one(chroma / 0.225f) /
            (0.06f * chroma) : 0.0f;
        float e = gain * dot(q.yz, float2(c, s));
        float f = gain * dot(q.yz, float2(-s, c)) / 1.14f;
        ab = float2(e * c - f * s, e * s + f * c);
        l = native_exp_minus_one(q.x / 3.2522f) / 0.0036f;
    }
    float fy = (l + 16.0f) / 116.0f;
    float3 f(fy + ab.x / 500.0f, fy, fy - ab.y / 200.0f);
    float3 xyz = select((116.0f * f - 16.0f) * (27.0f / 24389.0f),
        f * f * f, f > 6.0f / 29.0f);
    xyz *= float3(din ? (1.12f * 0.95047f - 0.12f * 1.08883f)
                     : 0.95047f, 1.0f, 1.08883f);
    if (din) xyz.x = (xyz.x + 0.12f * xyz.z) / 1.12f;
    return float3(
        dot(xyz, float3(3.2404542f, -1.5371385f, -0.4985314f)),
        dot(xyz, float3(-0.9692660f, 1.8760108f, 0.0415560f)),
        dot(xyz, float3(0.0556434f, -0.2040259f, 1.0572252f)));
}

#if defined(LIBSIXEL_NAMED_WORKSPACE_INPUT)
/* Accel: COLORSPACE-NAMED-FLOAT32 metal-fp32 */

kernel void colors_named_float32(
    device const packed_uchar3 *source [[buffer(0)]],
    device packed_float3 *destination [[buffer(1)]],
    constant const float *linear [[buffer(2)]],
    constant uint2 &params [[buffer(4)]],
    uint id [[thread_position_in_grid]])
{
    if (id >= params.x) return;
    uchar3 rgb = uchar3(source[id]);
    destination[id] = packed_float3(native_linear_to_work(
        float3(linear[rgb.x], linear[rgb.y], linear[rgb.z]), params.y));
}
#endif
#endif
