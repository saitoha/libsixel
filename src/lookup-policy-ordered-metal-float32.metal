// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

constant uint ordered_fp32_coord_offset = 256u * 256u * sizeof(uint);
constant uint ordered_fp32_seed_offset = ordered_fp32_coord_offset +
    256u * 256u * 3u * sizeof(float);

static float
ordered_fp32_norm(float3 d)
{
    return (d.x * d.x + d.y * d.y) + d.z * d.z;
}

/* The workspace holds 256 fixed-stride rows, their transposed RGB
 * coordinates and the seed grid. The contract exposes only its size. */
static uchar
ordered_fp32_seed(uint cell, constant packed_float3 *palette, uint colors)
{
    float3 q = (float3(cell >> 10, (cell >> 5) & 31u, cell & 31u)
                + 0.5f) / 32.0f;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Transform only the seed grid. Distances use signed palette coordinates.
    q.yz = (q.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float best = INFINITY;
    uint seed = 0;
    for (uint i = 0; i < colors; ++i) {
        float distance = ordered_fp32_norm(q - float3(palette[i]));
        if (distance < best) {
            best = distance;
            seed = i;
        }
    }
    return uchar(seed);
}

/* Accel: LOOKUP-ORDERED metal-fp32 */
kernel void
ordered_fp32_build(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device uchar *workspace [[buffer(2)]],
    uint row [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    threadgroup uint keys[256];
    if (row >= counts.y) {
        uint cell = (row - counts.y) * 256u + lane;
        workspace[ordered_fp32_seed_offset + cell] =
            ordered_fp32_seed(cell, palette, counts.y);
        return;
    }
    device uint *rows = (device uint *)workspace;
    device float *coords =
        (device float *)(workspace + ordered_fp32_coord_offset);

    // Drop the low eight radius bits to make room for the register ID.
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

static uint
ordered_fp32_search(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace, bool certify, float error)
{
    device const uint4 *rows = (device const uint4 *)workspace;
    device const float4 *coords =
        (device const float4 *)(workspace + ordered_fp32_coord_offset);
    device const uchar *seeds = workspace + ordered_fp32_seed_offset;
    if (!all(isfinite(q))) return colors;
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    uint3 cell = min(uint3(clamp(grid, 0.0f, 1.0f) * 32.0f), 31u);
    uint seed = seeds[(cell.x << 10) | (cell.y << 5) | cell.z];
    float best = ordered_fp32_norm(q - float3(palette[seed]));
    if (!isfinite(best)) return colors;

    // A competitor within the seed distance lies inside twice that
    // distance from the seed. Round the squared cutoff outward to cover
    // the FP32 errors in both norms. The stored radius is rounded down.
    float limit = best * (4.0f + 0x1p-15f) + 0x1p-112f;
    // The exact query can move by error in either direction. Include
    // competitors up to twice the displaced seed distance by the triangle
    // inequality. The base cutoff already covers norm rounding.
    if (error != 0.0f)
        limit += (8.0f * sqrt(best) + 4.0f * error) * error;
    if (certify && !isfinite(limit)) return colors;
    float next = INFINITY;
    uint index = seed;
    for (uint i = 0; i < (colors + 3u) / 4u; ++i) {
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
            if (v < best || (v == best && ids[lane] < index)) {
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
    if (certify && isfinite(next)) {
        float margin = next * 0x1p-19f + 0x1p-118f;
        // The best and runner-up distances can both move. Their shared
        // quadratic query term cancels when comparing the two.
        if (error != 0.0f) margin += 4.0f * sqrt(next) * error;
        if (next - best <= margin) return colors;
    }
    return index;
}

/* Feedback consumers require the FP32 result before the next phase. */
static uint
lookup_rgbf32(float3 q, constant packed_float3 *palette, uint colors,
             device const uchar *workspace)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    q.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    return ordered_fp32_search(q, palette, colors, workspace, false, 0.0f);
}

static uint
lookup_rgbf32_certified(float3 q, constant packed_float3 *palette, uint colors,
                       device const uchar *workspace, float error)
{
    return ordered_fp32_search(q, palette, colors, workspace, true, error);
}

/* Accel: LOOKUP-ORDERED metal-fp32 */
kernel void
sixel_gpu_palette_rgbf32_ordered(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device const uchar *workspace [[buffer(2)]],
    device const packed_float3 *pixels [[buffer(5)]],
    device ushort *indexes [[buffer(6)]],
    uint pos [[thread_position_in_grid]])
{
    if (pos >= counts.x) return;
    indexes[pos] = ushort(ordered_fp32_search(float3(pixels[pos]),
        palette, counts.y, workspace, true, 0.0f));
}
