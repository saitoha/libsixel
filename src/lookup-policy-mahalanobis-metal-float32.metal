// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct MahalFloat32Cell {
    uint seed_and_words;
    uint words[8];
};

struct MahalFloat32Params {
    uint count, colors, input_tail, output_tail;
};

static float mahal_f32_score(float3 d)
{
    return fma(d.z, d.z, fma(d.y, d.y, d.x * d.x));
}

static void mahal_f32_build_cell(constant packed_float3 *palette,
    uint colors, device MahalFloat32Cell &entry, uint cell, uint edge,
    float rounding, float border)
{
    uint3 code(cell / (edge * edge), (cell / edge) % edge, cell % edge);
    float3 low = float3(code) / float(edge) - rounding;
    float3 high = float3(code + 1u) / float(edge) + rounding;
    low -= select(float3(0.0f), float3(border), code == 0u);
    high += select(float3(0.0f), float3(border), code == edge - 1u);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Convert the cell bounds to the signed palette coordinates.
    low.yz = (low.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
    high.yz = (high.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float3 center = (low + high) * 0.5f;
    uint seed = 0u;
    float best = INFINITY;
    for (uint i = 0u; i < colors; ++i) {
        float score = mahal_f32_score(center - float3(palette[i]));
        if (score < best) {
            best = score;
            seed = i;
        }
    }

    // The distance difference is affine, so its minimum over the cell
    // occurs at the corner toward the other color. Keep FP32 roundoff slack.
    float3 pivot = float3(palette[seed]);
    // Build each word in a scalar and use the same layout for every cell.
    // The high bits of the header delimit the words needed by the query.
    uint words = 0u;
    for (uint base = 0u; base < colors; base += 32u) {
        uint mask = 0u;
        uint end = min(base + 32u, colors);
        for (uint i = base; i < end; ++i) {
            if (i == seed) continue;
            float3 color = float3(palette[i]);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
            color.yz = color.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
            float3 corner = select(low, high, color > pivot);
            float margin = mahal_f32_score(corner - color) -
                           mahal_f32_score(corner - pivot);
            if (margin > 0x1p-17f) continue;
            mask |= 1u << (i - base);
        }
        uint word = base >> 5u;
        entry.words[word] = mask;
        if (mask != 0u) words = word + 1u;
    }
    entry.seed_and_words = seed | (words << 8u);
}

#if defined(MAHAL_FLOAT32_LOOKUP_PROGRAM)
static uint mahal_f32_edge(uint colors)
{
    return colors <= 32u ? 16u : 32u;
}

static uint mahal_f32_cell_count(uint edge)
{
    return edge * edge * edge;
}

/* Accel: LOOKUP-MAHALANOBIS metal-fp32 */
kernel void mahal_f32_build_dither(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device MahalFloat32Cell *table [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    uint colors = counts.y;
    uint edge = mahal_f32_edge(colors);
    if (cell == 0u) {
        bool bounded = true;
        for (uint i = 0u; i < colors; ++i) {
            float3 color = float3(palette[i]);
            bounded &= all(color >= 0.0f) && all(color <= 1.0f);
        }
        table[mahal_f32_cell_count(edge)].seed_and_words = uint(bounded);
    }
    // Include positional rounding and the usual dither excursions.
    mahal_f32_build_cell(palette, colors, table[cell], cell, edge,
                         0x1p-14f, 0.0625f);
}
#else
/* Accel: LOOKUP-MAHALANOBIS metal-fp32 */
kernel void mahal_f32_build(constant packed_float3 *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device MahalFloat32Cell *table [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
    mahal_f32_build_cell(palette, colors, table[cell], cell, 16u, 0.0f, 0.0f);
}
#endif

static float mahal_f32_query_score(float3 d)
{
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    return (d.x * d.x + d.y * d.y) + d.z * d.z;
#elif defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
    return dot(d, d);
#else
    return mahal_f32_score(d);
#endif
}

static void mahal_f32_consider(float3 q, constant packed_float3 *palette,
    uint i, thread float &best, thread float &next, thread uint &winner)
{
    float score = mahal_f32_query_score(q - float3(palette[i]));
    if (score < best || (score == best && i < winner && isfinite(score))) {
        next = best;
        best = score;
        winner = i;
    } else {
        next = min(next, score);
    }
}

static uint mahal_f32_lookup(float3 q, constant packed_float3 *palette,
    uint colors, device const MahalFloat32Cell *table, float error)
{
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
#if defined(MAHAL_FLOAT32_LOOKUP_PROGRAM)
    if (!all(isfinite(q))) return colors;
    uint edge = mahal_f32_edge(colors);
    bool bounded = table[mahal_f32_cell_count(edge)].seed_and_words != 0u;
    bool valid = bounded && all(grid >= -0.0625f) &&
        all(grid <= 1.0625f) && error <= 0x1p-14f;
    if (!valid) {
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
        if (!bounded || any(abs(q) > 0x1p60f)) return colors;
#endif
        uint winner = colors;
        float best = INFINITY, next = INFINITY;
        for (uint i = 0u; i < colors; ++i)
            mahal_f32_consider(q, palette, i, best, next, winner);
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
        if (isfinite(next) && next - best <= next * 0x1p-19f + 0x1p-118f +
                4.0f * sqrt(next) * error) return colors;
#endif
        return winner;
    }
#else
    if (any(q != saturate(q))) return colors;
    const uint edge = 16u;
#endif
    uint3 code = min(uint3(saturate(grid) * float(edge)), edge - 1u);
    device const MahalFloat32Cell &cell =
        table[(code.x * edge + code.y) * edge + code.z];
    uint winner = cell.seed_and_words & 255u;
    uint words = cell.seed_and_words >> 8u;
    if (words == 0u) return winner;
    float best = mahal_f32_query_score(q - float3(palette[winner]));
    float next = INFINITY;
    for (uint word = 0u; word < words; ++word) {
        uint mask = cell.words[word];
        while (mask != 0u) {
            uint index = word * 32u + ctz(mask);
            mahal_f32_consider(q, palette, index, best, next, winner);
            mask &= mask - 1u;
        }
    }
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
    // Exact ties and overlapping FP32 distance bounds use CPU cluster order.
    float margin = next * 0x1p-19f + 0x1p-118f;
    if (error != 0.0f) margin += 4.0f * sqrt(next) * error;
    if (next - best <= margin) return colors;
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
    return mahal_f32_lookup(q, palette, colors,
        (device const MahalFloat32Cell *)workspace, 0.0f);
}
#elif defined(MAHAL_FLOAT32_LOOKUP_PROGRAM)
static uint lookup_rgbf32_certified(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace, float error)
{
    return mahal_f32_lookup(q, palette, colors,
        (device const MahalFloat32Cell *)workspace, error);
}
#else
/* Accel: LOOKUP-MAHALANOBIS metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_mahalanobis(
    device const packed_float3 *input [[buffer(0)]],
    device const packed_float3 *tail [[buffer(1)]],
    device uchar *output [[buffer(2)]],
    device uchar *output_tail [[buffer(3)]],
    constant packed_float3 *palette [[buffer(4)]],
    device const MahalFloat32Cell *table [[buffer(5)]],
    constant MahalFloat32Params &p [[buffer(7)]],
    device atomic_uint *repair_count [[buffer(8)]],
    device uint *repairs [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    float3 q = gid < p.input_tail ? float3(input[gid])
                                  : float3(tail[gid - p.input_tail]);
    uint result = mahal_f32_lookup(q, palette, p.colors, table, 0.0f);
    if (result == p.colors) {
        uint slot = atomic_fetch_add_explicit(repair_count, 1u,
                                               memory_order_relaxed);
        if (slot < 4096u) repairs[slot] = gid;
        result = 0u;
    }
    if (gid < p.output_tail) output[gid] = uchar(result);
    else output_tail[gid - p.output_tail] = uchar(result);
}
#endif
