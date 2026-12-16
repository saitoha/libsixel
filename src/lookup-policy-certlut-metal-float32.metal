/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

struct CertlutFloat32Cell {
    uint4 head;
    uchar rest[49];
};

struct CertlutFloat32Params {
    uint count, colors, source_tail, index_tail, bounded_palette, bits;
};

#if defined(CERTLUT_FP32_LOOKUP_PROGRAM)
constant float certlut_float32_uncertainty = 0x1p-16f;
constant float certlut_float32_halo = 0x1p-5f;
#endif

constant uint certlut_float32_coarse_cells = 4096U;
constant uint certlut_float32_repair_limit = 4096U;

static float certlut_float32_squared(float3 v)
{
    return (v.x * v.x + v.y * v.y) + v.z * v.z;
}

static void certlut_float32_build_cell(
    constant packed_float3 *palette, device CertlutFloat32Cell &out,
    device const uchar *parent, uint colors, uint bits, uint cell)
{
    if (cell >= (1U << (3U * bits))) return;
    uint face = 1U << bits;
    uint mask = face - 1U;
    uint3 xyz = uint3(cell >> (2U * bits), (cell >> bits) & mask,
                     cell & mask);
    float step = 1.0f / float(face);
    float3 low = float3(xyz) * step;
    float3 high = low + step;
#if defined(CERTLUT_FP32_LOOKUP_PROGRAM)
    // Include the CPU query even when it rounds across a cell edge.
    low -= certlut_float32_uncertainty +
        select(float3(0.0f), float3(certlut_float32_halo), xyz == 0U);
    high += certlut_float32_uncertainty +
        select(float3(0.0f), float3(certlut_float32_halo), xyz == mask);
#endif
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Evaluate the certification corners in signed palette coordinates.
    low.yz = (low.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
    high.yz = (high.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float3 center = (low + high) * 0.5f;
    float best = INFINITY;
    float3 seed = float3(palette[0]);
    for (uint i = 0; i < colors; ++i) {
        uint index = parent == nullptr ? i : parent[i];
        float3 color = float3(palette[index]);
        float distance = certlut_float32_squared(center - color);
        if (distance < best) {
            best = distance;
            seed = color;
        }
    }
    // Large distances may overflow for a query elsewhere in the cell.
    if (!(best <= 0x1p82f)) {
        out.head.x = 0U;
        return;
    }
    uint count = 0U;
    uint packed[4] = {};
    for (uint i = 0; i < colors; ++i) {
        uint index = parent == nullptr ? i : parent[i];
        float3 color = float3(palette[index]);
        // The affine difference reaches its minimum at this corner.
        float3 corner = select(high, low, seed >= color);
        float winner = certlut_float32_squared(corner - seed);
        float distance = certlut_float32_squared(corner - color);
        // Cover FP32 rounding here and FP64 ties anywhere in the cell.
        // The absolute floor covers small corner distances whose common
        // components can grow by a cell width before the query is tested.
        float error = max(distance, winner) * 0x1p-15f + 0x1p-48f;
#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
        // Preserve FP32 ties even when both distances grow toward the
        // opposite corner. The halo makes each axis at most two cells wide.
        error += step * step * 0x1p-13f;
#endif
        if (!(distance - winner > error)) {
            if (++count > 64U) {
                out.head.x = 0U;
                return;
            }
            if (count < 16U) {
                packed[count >> 2U] |= index << (8U * (count & 3U));
            } else {
                out.rest[count - 16U] = uchar(index);
            }
        }
    }
    packed[0] |= count;
    out.head = uint4(packed[0], packed[1], packed[2], packed[3]);
}

static float4 certlut_float32_distances(float3 q, uint4 i,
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

static float certlut_float32_min(float4 a)
{
    return min(min(a.x, a.y), min(a.z, a.w));
}

/* Return a register only when FP32 error cannot close the distance gap. */
static uint certlut_float32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const CertlutFloat32Cell *table, bool bounded_palette, uint bits,
    float error)
{
    if (colors == 1U) return 0U;
    if (!all(isfinite(q))) return colors;
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
#if defined(CERTLUT_FP32_LOOKUP_PROGRAM)
    bool bounded = error <= certlut_float32_uncertainty &&
                   all(grid >= -certlut_float32_halo) &&
                   all(grid <= 1.0f + certlut_float32_halo);
#else
    bool bounded = bounded_palette && all(q >= 0.0f) && all(q <= 1.0f);
#endif
    uint face = 1U << bits;
    uint3 xyz = min(uint3(clamp(grid, 0.0f, 1.0f) * float(face)), face - 1U);
#if defined(CERTLUT_FP32_LOOKUP_PROGRAM)
    uint address = (xyz.x << (2U * bits)) | (xyz.y << bits) | xyz.z;
#else
    uint3 coarse = xyz >> (bits - 4U);
    uint address = (coarse.x << 8U) | (coarse.y << 4U) | coarse.z;
#endif
    device const CertlutFloat32Cell *entry = table + address;
    uint first = bounded ? entry->head.x : 0U;
    uint count = first & 255U;
#if !defined(CERTLUT_FP32_LOOKUP_PROGRAM)
    if (bounded && bits == 5U && (count == 0U || count > 4U)) {
        address = (xyz.x << 10U) | (xyz.y << 5U) | xyz.z;
        entry = table + certlut_float32_coarse_cells + address;
        first = entry->head.x;
        count = first & 255U;
    }
#endif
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
            certlut_float32_distances(q, lo, palette), lanes < count);
        float4 b = float4(INFINITY);
        if (count > 4U) {
            b = select(b, certlut_float32_distances(q, hi, palette),
                       lanes + 4U < count);
        }
        best = certlut_float32_min(min(a, b));
        uint4 winners = min(select(uint4(255U), lo, a == best),
                            select(uint4(255U), hi, b == best));
        index = min(min(winners.x, winners.y), min(winners.z, winners.w));
        a = select(a, float4(INFINITY), lo == index);
        b = select(b, float4(INFINITY), hi == index);
        second = certlut_float32_min(min(a, b));
    } else if (count != 0U) {
        // Search longer rows in four independent lanes and retain the
        // runner-up in each lane for the final rounding test.
        device const uchar *list = (device const uchar *)entry + 1U;
        uint4 lanes = uint4(0U, 1U, 2U, 3U);
        uint4 indexes = uint4(255U);
        float4 first = float4(INFINITY), next = float4(INFINITY);
        for (uint i = 0U; i < count; i += 4U) {
            uint4 at = min(lanes + i, count - 1U);
            uint4 ids = uint4(list[at.x], list[at.y], list[at.z], list[at.w]);
            float4 d = select(float4(INFINITY),
                certlut_float32_distances(q, ids, palette), lanes + i < count);
            bool4 better = d < first;
            next = min(next, select(d, first, better));
            first = select(first, d, better);
            indexes = select(indexes, ids, better);
        }
        best = certlut_float32_min(first);
        uint4 winners = select(uint4(255U), indexes, first == best);
        index = min(min(winners.x, winners.y), min(winners.z, winners.w));
        second = certlut_float32_min(min(next,
            select(first, float4(INFINITY), indexes == index)));
    } else {
        for (uint c = 0; c < colors; ++c) {
            float d = certlut_float32_squared(q - float3(palette[c]));
            /* Distances to finite but wide entries can still overflow. */
            if (!bounded_palette && !isfinite(d)) d = INFINITY;
            bool better = d < best;
            second = min(second, better ? best : d);
            best = better ? d : best;
            index = better ? c : index;
        }
    }
    if (!isfinite(second)) return colors;
    float clear = (second - best) - (second * 0x1p-19f + 0x1p-118f);
    if (!(clear > 0.0f)) return colors;
#if defined(CERTLUT_FP32_LOOKUP_PROGRAM)
    // Bound the change in the distance difference after shifting the query.
    if (!(clear * clear > (64.0f * error * error) * second + 0x1p-116f))
        return colors;
#endif
    return index;
}

#if defined(CERTLUT_FP32_LOOKUP_PROGRAM)
#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
/* Match the exhaustive phase kernel's distance and first-register tie
 * order so residuals can stay on the device across all four phases. */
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
    if (all(grid >= -certlut_float32_halo) &&
        all(grid <= 1.0f + certlut_float32_halo)) {
        uint bits = colors <= 32U ? 4U : 5U;
        uint face = 1U << bits;
        uint3 xyz = min(uint3(max(grid, 0.0f) * float(face)), face - 1U);
        uint address = (xyz.x << (2U * bits)) | (xyz.y << bits) | xyz.z;
        device const CertlutFloat32Cell *entry =
            (device const CertlutFloat32Cell *)workspace + address;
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
            float4 first = select(float4(INFINITY),
                certlut_float32_distances(q, lo, palette), lanes < count);
            float4 second = float4(INFINITY);
            if (count > 4U) {
                second = select(second,
                    certlut_float32_distances(q, hi, palette),
                    lanes + 4U < count);
            }
            float best = certlut_float32_min(min(first, second));
            uint4 tied = min(select(uint4(255U), lo, first == best),
                             select(uint4(255U), hi, second == best));
            return min(min(tied.x, tied.y), min(tied.z, tied.w));
        }
#else
        if (count >= 2U && count <= 4U) {
            uint packed = (first >> 8U) | (entry->head.y << 24U);
            uint4 indexes = (uint4(packed) >> uint4(0U, 8U, 16U, 24U))
                & 255U;
            float3 a = q - float3(palette[indexes.x]);
            float3 b = q - float3(palette[indexes.y]);
            float3 c = q - float3(palette[indexes.z]);
            float3 d = q - float3(palette[indexes.w]);
            float4 distances = select(float4(INFINITY),
                float4(dot(a, a), dot(b, b), dot(c, c), dot(d, d)),
                uint4(0U, 1U, 2U, 3U) < count);
            float best = certlut_float32_min(distances);
            uint4 tied = select(uint4(255U), indexes, distances == best);
            return min(min(tied.x, tied.y), min(tied.z, tied.w));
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
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
        float distance = certlut_float32_squared(gap);
#else
        float distance = dot(gap, gap);
#endif
        if (distance < best) {
            best = distance;
            index = candidate;
        }
    }
    return index;
}
#endif

static uint lookup_rgbf32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const uchar *workspace, float error)
{
    return certlut_float32_certified(q, palette, colors,
        (device const CertlutFloat32Cell *)workspace, false,
        colors <= 32U ? 4U : 5U, error);
}

/* Accel: LOOKUP-CERTLUT metal-fp32 */
kernel void certlut_float32_build_lookup(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device CertlutFloat32Cell *table [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    // Build directly at the query resolution so neighboring cells can run
    // in parallel, including the fine cells of larger palettes.
    uint bits = counts.y <= 32U ? 4U : 5U;
    certlut_float32_build_cell(palette, table[cell], nullptr, counts.y,
                              bits, cell);
}
#else
/* Accel: LOOKUP-CERTLUT metal-fp32 */
kernel void certlut_float32_build(
    constant packed_float3 *palette [[buffer(0)]],
    device CertlutFloat32Cell *table [[buffer(1)]],
    constant CertlutFloat32Params &p [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
    if (cell >= certlut_float32_coarse_cells) return;
    certlut_float32_build_cell(palette, table[cell], nullptr, p.colors,
                              4U, cell);
}

/* A fine cell is contained in its parent. A competitor dropped by the
 * parent can never win in the child, so refine only long parent rows. */
/* Accel: LOOKUP-CERTLUT metal-fp32 */
kernel void certlut_float32_refine(
    constant packed_float3 *palette [[buffer(0)]],
    device CertlutFloat32Cell *table [[buffer(1)]],
    constant CertlutFloat32Params &p [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
    if (cell >= 32768U) return;
    uint3 xyz = uint3(cell >> 10U, (cell >> 5U) & 31U, cell & 31U) >> 1U;
    uint address = (xyz.x << 8U) | (xyz.y << 4U) | xyz.z;
    device const CertlutFloat32Cell *entry = table + address;
    uint count = entry->head.x & 255U;
    if (count != 0U && count <= 4U) return;
    device const uchar *list = count == 0U ? nullptr :
        (device const uchar *)entry + 1U;
    certlut_float32_build_cell(palette,
        table[certlut_float32_coarse_cells + cell], list,
        count == 0U ? p.colors : count, 5U, cell);
}

/* Accel: LOOKUP-CERTLUT metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_certlut(
    constant packed_float3 *palette [[buffer(0)]],
    device const CertlutFloat32Cell *table [[buffer(1)]],
    constant CertlutFloat32Params &p [[buffer(2)]],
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
    uint index = certlut_float32_certified(q, palette, p.colors, table,
                                            p.bounded_palette != 0U, p.bits,
                                            0.0f);
    if (index < p.colors) {
        *out = uchar(index);
        return;
    }
    uint slot = atomic_fetch_add_explicit(repair_count, 1U,
                                          memory_order_relaxed);
    if (slot < certlut_float32_repair_limit) repairs[slot] = gid;
}
#endif
