/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct GridlutFloat32Cell {
    uint4 head;
    uchar rest[49];
};

struct GridlutFloat32Params {
    uint count, colors, source_tail, index_tail, bounded_palette;
};

constant float gridlut_float32_uncertainty = 0x1p-16f;
constant float gridlut_float32_halo = 1.0f / 32.0f;
constant uint gridlut_float32_repair_limit = 4096U;

static float gridlut_float32_squared(float3 v)
{
    return (v.x * v.x + v.y * v.y) + v.z * v.z;
}

static void gridlut_float32_build_cell(
    constant packed_float3 *palette, device GridlutFloat32Cell *table,
    uint colors, uint cell, float uncertainty)
{
    if (cell >= 4096U) return;
    uint3 xyz = uint3(cell >> 8U, (cell >> 4U) & 15U, cell & 15U);
    float3 low = float3(xyz) * (1.0f / 16.0f);
    float3 high = low + (1.0f / 16.0f);
    // The end cells also cover small excursions past nominal RGB.
    low = select(low, -gridlut_float32_halo, xyz == 0U);
    high = select(high, 1.0f + gridlut_float32_halo, xyz == 15U);
    float3 center = (low + high) * 0.5f;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Candidate bounds use the signed chroma coordinates of the palette.
    center.yz = (center.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float3 span = high - low + 2.0f * uncertainty;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    span.yz *= SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float best = INFINITY;
    float3 seed = float3(palette[0]);
    for (uint i = 0; i < colors; ++i) {
        float3 color = float3(palette[i]);
        float distance = gridlut_float32_squared(center - color);
        if (distance < best) {
            best = distance;
            seed = color;
        }
    }
    // Large distances may overflow for a query elsewhere in the cell.
    if (!(best <= 0x1p82f)) {
        table[cell].head.x = 0U;
        return;
    }
    uint count = 0U;
    uint packed[4] = {};
    for (uint i = 0; i < colors; ++i) {
        float3 color = float3(palette[i]);
        float distance = gridlut_float32_squared(center - color);
        // The difference of squared distances from the seed is affine.
        // Its maximum change from the center is the cell span times the
        // absolute palette difference. Widen the bound for FP32 rounding.
        float3 delta = abs(color - seed) * span;
        float error = max(distance, best) * 0x1p-15f + 0x1p-112f;
        if (distance - best <= delta.x + delta.y + delta.z + error) {
            if (++count > 64U) {
                table[cell].head.x = 0U;
                return;
            }
            if (count < 16U) {
                packed[count >> 2U] |= i << (8U * (count & 3U));
            } else {
                table[cell].rest[count - 16U] = uchar(i);
            }
        }
    }
    packed[0] |= count;
    table[cell].head = uint4(packed[0], packed[1], packed[2], packed[3]);
}

static float4 gridlut_float32_distances(float3 q, uint4 i,
    constant packed_float3 *palette)
{
    float3 a = q - float3(palette[i.x]);
    float3 b = q - float3(palette[i.y]);
    float3 c = q - float3(palette[i.z]);
    float3 d = q - float3(palette[i.w]);
    float4 r = float4(a.x, b.x, c.x, d.x);
    float4 g = float4(a.y, b.y, c.y, d.y);
    float4 blue = float4(a.z, b.z, c.z, d.z);
    return (r * r + g * g) + blue * blue;
}

static float gridlut_float32_min(float4 a)
{
    return min(min(a.x, a.y), min(a.z, a.w));
}

/* A color is certified only when its distance interval is separated from
 * the runner-up's interval. The squared test bounds the effect of query
 * uncertainty without a square root at each pixel. */
static uint gridlut_float32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const GridlutFloat32Cell *table, bool bounded_palette, float error)
{
    if (colors == 1U) return 0U;
    if (!all(isfinite(q))) return colors;
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    bool bounded = bounded_palette &&
                   error <= gridlut_float32_uncertainty &&
                   all(grid >= -gridlut_float32_halo) &&
                   all(grid <= 1.0f + gridlut_float32_halo);
    uint3 xyz = min(uint3(clamp(grid, 0.0f, 1.0f) * 16.0f), 15U);
    uint address = (xyz.x << 8U) | (xyz.y << 4U) | xyz.z;
    device const GridlutFloat32Cell *entry = table + address;
    uint first = bounded ? entry->head.x : 0U;
    uint count = first & 255U;
    if (count == 1U) return first >> 8U;

    float best = INFINITY, second = INFINITY;
    uint index = 0U;
    if (count >= 2U && count <= 8U) {
        uint4 packed = entry->head;
        uint4 shifts = uint4(0U, 8U, 16U, 24U);
        uint4 lanes = uint4(0U, 1U, 2U, 3U);
        uint4 lo = (uint4(packed.x >> 8U | packed.y << 24U) >> shifts) & 255U;
        uint4 hi = (uint4(packed.y >> 8U | packed.z << 24U) >> shifts) & 255U;
        float4 a = select(float4(INFINITY),
            gridlut_float32_distances(q, lo, palette), lanes < count);
        float4 b = float4(INFINITY);
        if (count > 4U) {
            b = select(b, gridlut_float32_distances(q, hi, palette),
                       lanes + 4U < count);
        }
        best = gridlut_float32_min(min(a, b));
        uint4 winners = min(select(uint4(255U), lo, a == best),
                            select(uint4(255U), hi, b == best));
        index = min(min(winners.x, winners.y), min(winners.z, winners.w));
        a = select(a, float4(INFINITY), lo == index);
        b = select(b, float4(INFINITY), hi == index);
        second = gridlut_float32_min(min(a, b));
    } else {
        device const uchar *list = (device const uchar *)entry + 1U;
        uint limit = count == 0U ? colors : count;
        for (uint i = 0; i < limit; ++i) {
            uint c = count == 0U ? i : list[i];
            float d = gridlut_float32_squared(q - float3(palette[c]));
            /* Point mapping also accepts nonfinite palette entries. */
            if (!bounded_palette && !isfinite(d)) d = INFINITY;
            bool better = d < best;
            second = min(second, better ? best : d);
            best = better ? d : best;
            index = better ? c : index;
        }
    }
    if (!isfinite(second)) return colors;
    float clear = (second - best) - (second * 0x1p-19f + 0x1p-118f);
    if (clear <= 0.0f) return colors;
    if (error == 0.0f) return index;
    float squared_limit = (64.0f * error * error) * second + 0x1p-116f;
    return clear * clear > squared_limit ? index : colors;
}

#if defined(GRIDLUT_FP32_LOOKUP_PROGRAM)
/* Accel: LOOKUP-GRIDLUT metal-fp32 */
kernel void gridlut_float32_build_lookup(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device GridlutFloat32Cell *table [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    gridlut_float32_build_cell(palette, table, counts.y, cell,
                              gridlut_float32_uncertainty);
}

/* Match the consumer's exhaustive distance evaluation. The vectorized
 * diffusion components sum in RGB order, while FS uses Metal dot. */
static float gridlut_float32_feedback_squared(float3 gap)
{
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    return gridlut_float32_squared(gap);
#else
    return dot(gap, gap);
#endif
}

/* The candidate table keeps palette order, including at distance ties. */
static uint lookup_rgbf32(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    q.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    uint count = 0U;
    device const uchar *list = workspace;
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    if (all(grid >= -gridlut_float32_halo) &&
        all(grid <= 1.0f + gridlut_float32_halo)) {
        uint3 xyz = min(uint3(clamp(grid, 0.0f, 1.0f) * 16.0f), 15U);
        uint address = (xyz.x << 8U) | (xyz.y << 4U) | xyz.z;
        device const GridlutFloat32Cell *entry =
            (device const GridlutFloat32Cell *)workspace + address;
        uint first = entry->head.x;
        count = first & 255U;
        if (count == 1U) return first >> 8U;
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
        if (count >= 2U && count <= 8U) {
            uint4 packed = entry->head;
            uint4 shifts = uint4(0U, 8U, 16U, 24U);
            uint4 lanes = uint4(0U, 1U, 2U, 3U);
            uint4 lo = (uint4(packed.x >> 8U | packed.y << 24U) >> shifts)
                & 255U;
            uint4 hi = (uint4(packed.y >> 8U | packed.z << 24U) >> shifts)
                & 255U;
            float4 a = select(float4(INFINITY),
                gridlut_float32_distances(q, lo, palette), lanes < count);
            float4 b = float4(INFINITY);
            if (count > 4U) {
                b = select(b, gridlut_float32_distances(q, hi, palette),
                           lanes + 4U < count);
            }
            float best = gridlut_float32_min(min(a, b));
            uint4 tied = min(select(uint4(255U), lo, a == best),
                             select(uint4(255U), hi, b == best));
            return min(min(tied.x, tied.y), min(tied.z, tied.w));
        }
#else
        if (count >= 2U && count <= 4U) {
            // A short list fits in the first two words of the cell.
            uint packed = first >> 8U;
            if (count == 4U) packed |= entry->head.y << 24U;
            uint index = packed & 255U;
            float3 gap = q - float3(palette[index]);
            float best = gridlut_float32_feedback_squared(gap);
            #pragma unroll
            for (uint i = 1; i < 4; ++i) {
                if (i >= count) break;
                uint candidate = (packed >> (8U * i)) & 255U;
                gap = q - float3(palette[candidate]);
                float d = gridlut_float32_feedback_squared(gap);
                if (d < best) {
                    best = d;
                    index = candidate;
                }
            }
            return index;
        }
#endif
        list = (device const uchar *)entry + 1U;
    }
    float best = INFINITY;
    uint index = colors;
    uint limit = count == 0U ? colors : count;
    for (uint i = 0; i < limit; ++i) {
        uint candidate = count == 0U ? i : list[i];
        float3 gap = q - float3(palette[candidate]);
        float d = gridlut_float32_feedback_squared(gap);
        if (d < best) {
            best = d;
            index = candidate;
        }
    }
    return index;
}

static uint lookup_rgbf32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const uchar *workspace, float error)
{
    return gridlut_float32_certified(q, palette, colors,
        (device const GridlutFloat32Cell *)workspace, true, error);
}
#else
/* Accel: LOOKUP-GRIDLUT metal-fp32 */
kernel void gridlut_float32_build(
    constant packed_float3 *palette [[buffer(0)]],
    device GridlutFloat32Cell *table [[buffer(1)]],
    constant GridlutFloat32Params &p [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
    gridlut_float32_build_cell(palette, table, p.colors, cell, 0.0f);
}

/* Accel: LOOKUP-GRIDLUT metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_gridlut(
    constant packed_float3 *palette [[buffer(0)]],
    device const GridlutFloat32Cell *table [[buffer(1)]],
    constant GridlutFloat32Params &p [[buffer(2)]],
    device const packed_float3 *source [[buffer(3)]],
    device const packed_float3 *source_tail [[buffer(4)]],
    device uchar *indexes [[buffer(5)]],
    device uchar *index_tail [[buffer(6)]],
    device atomic_uint *repair_count [[buffer(7)]],
    device uint *repairs [[buffer(8)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    device uchar *out = gid < p.index_tail ? indexes + gid
        : index_tail + (gid - p.index_tail);
    float3 q = gid < p.source_tail ? float3(source[gid])
        : float3(source_tail[gid - p.source_tail]);
    if (!all(isfinite(q))) {
        *out = 0U;
        return;
    }
    uint index = gridlut_float32_certified(q, palette, p.colors, table,
                                            p.bounded_palette != 0U, 0.0f);
    if (index < p.colors) {
        *out = uchar(index);
        return;
    }
    uint slot = atomic_fetch_add_explicit(repair_count, 1U,
                                          memory_order_relaxed);
    if (slot < gridlut_float32_repair_limit) repairs[slot] = gid;
}
#endif
