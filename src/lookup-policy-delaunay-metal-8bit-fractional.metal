// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

static uint delaunay_rgb8_edge(uint colors)
{
#if defined(SIXEL_DELAUNAY_NATIVE_VOXELS)
    return colors <= 32u ? 16u : 32u;
#else
    (void)colors;
    return 32u;
#endif
}

static uint delaunay_rgb8_pack(constant uchar *palette, uint index)
{
    return uint(palette[3u * index]) |
           (uint(palette[3u * index + 1u]) << 8u) |
           (uint(palette[3u * index + 2u]) << 16u) | (index << 24u);
}

static float3 delaunay_rgb8_unpack(uint packed)
{
    return float3(packed & 255u, (packed >> 8u) & 255u,
                  (packed >> 16u) & 255u);
}

static void delaunay_rgb8_build_voxel(constant uchar *palette, uint colors,
    device uint4 *headers, uint cell)
{
    uint edge = delaunay_rgb8_edge(colors);
    uint3 code(cell / (edge * edge), cell / edge % edge, cell % edge);
    float step = 256.0f / float(edge);
    float3 lo = float3(code) * step;
    float3 hi = min(lo + step, float3(255.0f));
    float3 center = (lo + hi) * 0.5f;
    uint seed = 0u, alternate = 0u;
    float best = INFINITY, second = INFINITY;
    for (uint i = 0u; i < colors; ++i) {
        float3 gap = center - delaunay_rgb8_unpack(
            delaunay_rgb8_pack(palette, i));
        float distance = dot(gap, gap);
        if (distance < best) {
            second = best;
            alternate = seed;
            best = distance;
            seed = i;
        } else if (distance < second) {
            second = distance;
            alternate = i;
        }
    }

    // Clip the seed's bisectors over the continuous voxel. A generous
    // squared code-value margin covers dot product rounding, including
    // near ties in the fractional consumer's original distance formula.
    uint seed_color = delaunay_rgb8_pack(palette, seed);
    float3 site = delaunay_rgb8_unpack(seed_color);
    float3 other = delaunay_rgb8_unpack(delaunay_rgb8_pack(palette, alternate));
    uint count = 0u, masks[8] = {}, compact[8] = {};
    for (uint i = 0u; i < colors; ++i) {
        if (i == seed) continue;
        uint packed = delaunay_rgb8_pack(palette, i);
        float3 delta = delaunay_rgb8_unpack(packed) - site;
        float3 corner = select(lo, hi, delta > 0.0f);
        float margin = dot(delta, delta) - 2.0f * dot(delta, corner - site);
        if (margin > 1.0f) continue;
        delta = delaunay_rgb8_unpack(packed) - other;
        corner = select(lo, hi, delta > 0.0f);
        margin = dot(delta, delta) - 2.0f * dot(delta, corner - other);
        if (margin > 1.0f) continue;
        masks[i >> 5u] |= 1u << (i & 31u);
        if (count < 8u) compact[count] = packed;
        ++count;
    }
    // Most queries consume the naturally aligned header alone. Keep
    // the larger neighbor rows in a separate array for crowded voxels.
    headers[cell] = uint4(count, seed_color, compact[0], compact[1]);
    if (count > 2u) {
        device uint *row = (device uint *)(headers + edge * edge * edge)
            + cell * 8u;
        for (uint i = 0u; i < min(count, 8u); ++i)
            row[i] = count <= 8u ? compact[i] : masks[i];
    }
}

#if defined(SIXEL_DELAUNAY_NATIVE_VOXELS)
/* Accel: LOOKUP-DELAUNAY metal */
kernel void sixel_gpu_delaunay_voxels(
    constant uchar *palette [[buffer(2)]],
    constant Params &params [[buffer(6)]],
    device uint4 *table [[buffer(15)]],
    uint cell [[thread_position_in_grid]])
{
    uint edge = delaunay_rgb8_edge(params.ncolors);
    if (cell < edge * edge * edge)
        delaunay_rgb8_build_voxel(palette, params.ncolors, table, cell);
}
#else
/* Accel: LOOKUP-DELAUNAY metal */
kernel void delaunay_rgb8_build_voxels(
    constant uchar *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device uint4 *table [[buffer(3)]],
    uint cell [[thread_position_in_grid]])
{
    delaunay_rgb8_build_voxel(palette, colors, table, cell);
}
#endif

static void delaunay_rgb8_compare(float3 query, uint packed,
    thread uint &best, thread float &minimum)
{
    float3 gap = query - delaunay_rgb8_unpack(packed);
    float distance = dot(gap, gap);
    uint index = packed >> 24u;
    if (distance < minimum || (distance == minimum && index < best)) {
        minimum = distance;
        best = index;
    }
}

static uint delaunay_rgb8_find(constant uchar *palette,
    device const uint4 *table, float3 query, uint colors)
{
    uint edge = delaunay_rgb8_edge(colors);
    uint3 code = uint3(clamp(query, 0.0f, 255.0f)) >>
        (edge == 16u ? 4u : 3u);
    uint cell = (code.x * edge + code.y) * edge + code.z;
    uint4 header = table[cell];
    uint count = header.x;
    uint best = header.y >> 24u;
    if (count == 0u) return best;
    float3 gap = query - delaunay_rgb8_unpack(header.y);
    float minimum = dot(gap, gap);
    if (count <= 2u) {
        delaunay_rgb8_compare(query, header.z, best, minimum);
        if (count == 2u)
            delaunay_rgb8_compare(query, header.w, best, minimum);
        return best;
    }
    device const uint *row = (device const uint *)(table + edge * edge * edge)
        + cell * 8u;
    if (count <= 8u) {
        for (uint i = 0u; i < count; ++i)
            delaunay_rgb8_compare(query, row[i], best, minimum);
    } else {
        for (uint word = 0u; word < (colors + 31u) / 32u; ++word) {
            uint mask = row[word];
            while (mask != 0u) {
                uint i = word * 32u + ctz(mask);
                delaunay_rgb8_compare(query, delaunay_rgb8_pack(palette, i),
                                      best, minimum);
                mask &= mask - 1u;
            }
        }
    }
    return best;
}

#if defined(SIXEL_DELAUNAY_NATIVE_VOXELS)
static uint delaunay_palette_lookup(constant uchar *palette,
    device const uint *table, uchar3 query, uint colors)
{
    return delaunay_rgb8_find(palette,
        (device const uint4 *)table, float3(query), colors);
}
#else
static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    (void)configuration;
    return delaunay_rgb8_find(palette,
        (device const uint4 *)workspace, query, ncolors);
}

static uint lookup_rgb8(uchar3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration, device const uchar *workspace)
{
    return lookup_rgb8_fractional(float3(query), palette, ncolors,
                                  configuration, workspace);
}
#endif
