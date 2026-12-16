// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP)
constant float delaunay_dither_border = 0.0625f;
#else
// A full-strength positional offset is 32/255 of the gamma range.
constant float delaunay_dither_border = 0.126f;
#endif

static uint delaunay_dither_edge(uint colors)
{
    return colors <= 32u ? 16u : 32u;
}

static bool delaunay_dither_all_candidates(
    constant packed_float3 *palette, uint colors, float3 lo, float3 hi)
{
    float3 lower = float3(palette[0]);
    float3 upper = lower;
    for (uint i = 1u; i < colors; ++i) {
        float3 site = float3(palette[i]);
        lower = min(lower, site);
        upper = max(upper, site);
        // A span this wide already exceeds the margin budget when squared.
        if (any(upper - lower > 0x1p-8f)) return false;
    }
    // For either reference site, span bounds |delta| and reach bounds
    // |corner - site|. Leave headroom for FP32 rounding in both tests.
    float3 span = upper - lower;
    float3 reach = max(abs(lo - upper), abs(hi - lower));
    return dot(span, span + 2.0f * reach) <= 0x1.fp-18f;
}

/* Accel: LOOKUP-DELAUNAY metal-fp32 */
kernel void delaunay_f32_build_voxels(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device uint2 *voxels [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    uint colors = counts.y;
    uint edge = delaunay_dither_edge(colors);
    uint cells = edge * edge * edge;
    if (cell >= cells) return;
    uint3 code(cell / (edge * edge), cell / edge % edge, cell % edge);
    float3 lo = float3(code) / float(edge) - 0x1p-14f;
    float3 hi = float3(code + 1u) / float(edge) + 0x1p-14f;
    lo -= select(float3(0.0f), float3(delaunay_dither_border), code == 0u);
    hi += select(float3(0.0f), float3(delaunay_dither_border),
                 code == edge - 1u);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Clip each bisector in the signed coordinates used for scoring.
    lo.yz = (lo.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
    hi.yz = (hi.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    if (cell == 0u) {
        bool bounded = true;
        for (uint i = 0u; i < colors; ++i) {
            float3 site = float3(palette[i]);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
            site.yz = site.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
            bounded &= all(site >= 0.0f) && all(site <= 1.0f);
        }
        voxels[cells] = uint2(uint(bounded), 0u);
    }

    // Skip construction only when both relaxed bisectors retain every site.
    // This keeps the bulk builder bounded for near-duplicate palettes.
    if (colors > 33u && delaunay_dither_all_candidates(palette, colors,
                                                     lo, hi)) {
        voxels[cell] = uint2(colors << 8u, 0u);
        return;
    }

    float3 center = (lo + hi) * 0.5f;
    uint seed = 0u, alternate = 0u;
    float best = INFINITY, second = INFINITY;
    for (uint i = 0u; i < colors; ++i) {
        float3 diff = center - float3(palette[i]);
        float score = dot(diff, diff);
        if (score < best) {
            alternate = seed;
            second = best;
            seed = i;
            best = score;
        } else if (score < second) {
            alternate = i;
            second = score;
        }
    }

    // Clip the seed's bisectors against this voxel rather than walking a
    // palette-wide graph at every corrected pixel. A site excluded by its
    // bisector loses to the seed everywhere in the voxel. Sites that
    // dominate the entire voxel also remain candidates.
    float3 origin = float3(palette[seed]);
    float3 other = float3(palette[alternate]);
    uint masks[8] = {};
    uint2 packed(0u);
    uint count = 0u;
    for (uint i = 0u; i < colors; ++i) {
        if (i == seed) continue;
        float3 delta = float3(palette[i]) - origin;
        float3 corner = select(lo, hi, delta > 0.0f);
        float margin = dot(delta, delta) -
                       2.0f * dot(delta, corner - origin);
        if (margin > 0x1p-17f) continue;
        // A second reference site excludes candidates that lose at
        // every point to that site even if their seed bisector crosses.
        delta = float3(palette[i]) - other;
        corner = select(lo, hi, delta > 0.0f);
        margin = dot(delta, delta) - 2.0f * dot(delta, corner - other);
        if (margin > 0x1p-17f) continue;
        masks[i >> 5u] |= 1u << (i & 31u);
        if (count < 8u)
            packed[count >> 2u] |= i << ((count & 3u) * 8u);
        ++count;
    }
    // Keep the common four-neighbor case in a naturally aligned header.
    // Crowded voxels keep the second group or their full neighbor bitset
    // in a separate array (the final header stores the range flag).
    voxels[cell] = uint2(seed | (count << 8u), packed.x);
    if (count > 4u) {
        device uint *row = (device uint *)(voxels + cells + 1u) + cell * 8u;
        if (count <= 8u) {
            row[0] = packed.y;
        } else {
            for (uint i = 0u; i < 8u; ++i) row[i] = masks[i];
        }
    }
}

static float delaunay_dither_score(float3 d)
{
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    return (d.x * d.x + d.y * d.y) + d.z * d.z;
#elif defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
    return dot(d, d);
#else
    return fma(d.z, d.z, fma(d.y, d.y, d.x * d.x));
#endif
}

static void delaunay_dither_compare(float3 q, constant packed_float3 *palette,
    uint id, thread uint &best_id, thread float &best, thread float &next)
{
    float distance = delaunay_dither_score(q - float3(palette[id]));
    if (distance < best || (distance == best && id < best_id &&
                            isfinite(distance))) {
        next = best;
        best = distance;
        best_id = id;
    } else {
        next = min(next, distance);
    }
}

static uint delaunay_dither_find(float3 q, constant packed_float3 *palette,
    uint colors, device const uint2 *voxels, float error)
{
    uint edge = delaunay_dither_edge(colors);
    uint cells = edge * edge * edge;
    bool bounded = voxels[cells].x != 0u;
    bool scan = true;
    uint winner = colors;
    float best = INFINITY, next = INFINITY;
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    if (bounded && all(grid >= -delaunay_dither_border) &&
            all(grid <= 1.0f + delaunay_dither_border) && error <= 0x1p-14f) {
        uint3 code = min(uint3(saturate(grid) * float(edge)), edge - 1u);
        uint cell = (code.x * edge + code.y) * edge + code.z;
        uint2 voxel = voxels[cell];
        uint header = voxel.x;
        device const uint *row =
            (device const uint *)(voxels + cells + 1u) + cell * 8u;
        winner = header & 255u;
        uint count = header >> 8u;
        if (count == 0u) return winner;
        scan = count == colors;
        if (!scan)
            best = delaunay_dither_score(q - float3(palette[winner]));
        if (!scan && count <= 8u) {
            uint ids = voxel.y;
            for (uint i = 0u; i < min(count, 4u); ++i) {
                delaunay_dither_compare(q, palette, ids & 255u,
                                        winner, best, next);
                ids >>= 8u;
            }
            if (count > 4u) {
                ids = row[0];
                for (uint i = 4u; i < count; ++i) {
                    delaunay_dither_compare(q, palette, ids & 255u,
                                            winner, best, next);
                    ids >>= 8u;
                }
            }
        } else if (!scan) {
            for (uint word = 0u; word < (colors + 31u) / 32u; ++word) {
                uint mask = row[word];
                while (mask != 0u) {
                    uint id = word * 32u + ctz(mask);
                    delaunay_dither_compare(q, palette, id, winner, best, next);
                    mask &= mask - 1u;
                }
            }
        }
    }
    if (scan) {
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
        if (!bounded || !all(isfinite(q)) || any(abs(q) > 0x1p60f))
            return colors;
#endif
        for (uint id = 0u; id < colors; ++id)
            delaunay_dither_compare(q, palette, id, winner, best, next);
    }
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
    // The positional host evaluates overlapping distances in double with
    // the same channel and register order as CPU Delaunay.
    float margin = next * 0x1p-20f + 0x1p-118f;
    if (error != 0.0f) margin += 4.0f * sqrt(next) * error;
    if (isfinite(next) && next - best <= margin) return colors;
#endif
    return winner;
}

#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
static uint lookup_rgbf32(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    q.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    return delaunay_dither_find(q, palette, colors,
        (device const uint2 *)workspace, 0.0f);
}
#else
static uint lookup_rgbf32_certified(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace, float error)
{
    return delaunay_dither_find(q, palette, colors,
        (device const uint2 *)workspace, error);
}
#endif
