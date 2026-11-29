// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

static float
ordered_fp32_norm(float3 d)
{
    return (d.x * d.x + d.y * d.y) + d.z * d.z;
}

/* Drop only the low eight bits of the nonnegative radius. They hold the
 * register ID for sorting. This weakens the bound by rounding it down. */
/* Accel: LOOKUP-ORDERED metal-fp32 */
kernel void
ordered_fp32_build_rows(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device uint *rows [[buffer(2)]],
    device float *coords [[buffer(3)]],
    uint row [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]])
{
    threadgroup uint keys[256];
    uint key = 0xffffffffu;
    if (lane < counts.y) {
        float3 diff = float3(palette[row]) - float3(palette[lane]);
        float d = ordered_fp32_norm(diff);
        key = (as_type<uint>(d) & ~255u) | lane;
    }
    keys[lane] = key;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (uint width = 2u; width < 2u * counts.y; width <<= 1) {
        for (uint step = width >> 1; step; step >>= 1) {
            uint other = lane ^ step;
            if (other > lane) {
                uint a = keys[lane], b = keys[other];
                bool ascending = (lane & width) == 0u;
                keys[lane] = ascending ? min(a, b) : max(a, b);
                keys[other] = ascending ? max(a, b) : min(a, b);
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
        }
    }

    key = keys[lane];
    rows[row * 256u + lane] = key;
    float3 color = lane < counts.y ? float3(palette[key & 255u]) : float3(0.0f);
    uint base = row * 768u + (lane / 4u) * 12u + lane % 4u;
    coords[base] = color.x;
    coords[base + 4u] = color.y;
    coords[base + 8u] = color.z;
}

/* Accel: LOOKUP-ORDERED metal-fp32 */
kernel void
ordered_fp32_build_seeds(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device uchar *seeds [[buffer(4)]],
    uint cell [[thread_position_in_grid]])
{
    if (cell >= 32768u) return;
    float3 q = (float3(cell >> 10, (cell >> 5) & 31u, cell & 31u)
                + 0.5f) / 32.0f;
    float best = INFINITY;
    uint seed = 0;
    for (uint i = 0; i < counts.y; ++i) {
        float distance = ordered_fp32_norm(q - float3(palette[i]));
        if (distance < best) {
            best = distance;
            seed = i;
        }
    }
    seeds[cell] = uchar(seed);
}

/* Accel: LOOKUP-ORDERED metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_ordered(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device const uint4 *rows [[buffer(2)]],
    device const float4 *coords [[buffer(3)]],
    device const uchar *seeds [[buffer(4)]],
    device const packed_float3 *pixels [[buffer(5)]],
    device ushort *indexes [[buffer(6)]],
    uint pos [[thread_position_in_grid]])
{
    if (pos >= counts.x) return;

    const ushort uncertain = 256u;
    float3 q = float3(pixels[pos]);
    if (!all(isfinite(q))) {
        indexes[pos] = uncertain;
        return;
    }
    uint3 cell = min(uint3(clamp(q, 0.0f, 1.0f) * 32.0f), 31u);
    uint seed = seeds[(cell.x << 10) | (cell.y << 5) | cell.z];
    float best = ordered_fp32_norm(q - float3(palette[seed]));
    if (!isfinite(best)) {
        indexes[pos] = uncertain;
        return;
    }

    // A competitor within the seed distance lies inside twice that
    // distance from the seed. Round the squared cutoff outward to cover
    // the FP32 errors in both norms. The stored radius is rounded down.
    float limit = best * (4.0f + 0x1p-15f) + 0x1p-112f;
    if (!isfinite(limit)) {
        indexes[pos] = uncertain;
        return;
    }
    float next = INFINITY;
    uint index = seed;
    for (uint i = 0; i < (counts.y + 3u) / 4u; ++i) {
        uint4 keys = rows[seed * 64u + i];
        if (as_type<float>(keys.x & ~255u) > limit) break;

        uint base = seed * 192u + i * 3u;
        float4 r = q.x - coords[base];
        float4 g = q.y - coords[base + 1u];
        float4 b = q.z - coords[base + 2u];
        float4 d = (r * r + g * g) + b * b;
        uint4 ids = keys & 255u;
        d = select(d, float4(INFINITY), (ids == seed) | (keys == 0xffffffffu));
        for (uint lane = 0; lane < 4u; ++lane) {
            float v = d[lane];
            if (v < best) {
                next = best;
                best = v;
                index = ids[lane];
            } else if (v < next) {
                next = v;
            }
        }
    }

    // Retain the first register across exact ties by repairing overlapping
    // FP32 intervals in double on the host, before publishing the indexes.
    float margin = next * 0x1p-19f + 0x1p-118f;
    indexes[pos] = isinf(next) || next - best > margin
        ? ushort(index) : uncertain;
}
