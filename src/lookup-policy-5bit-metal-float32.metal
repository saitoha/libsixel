/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

constant uint dense5_parent_side = 8U;
constant uint dense5_overflow = 0U;
constant uint dense5_repair_limit = 4096U;

struct Dense5Parent {
    uint count;
    uchar index[256];
};

struct Dense5Cell {
    uint4 first, rest;
};

struct Dense5Params {
    uint count, colors, input_tail, bounded_palette;
    uint output_tail, grid_side;
};

static uint3 dense5_coordinates(uint cell, uint side)
{
    return uint3(cell / (side * side), (cell / side) % side, cell % side);
}

static uint dense5_address(float3 q, uint side)
{
    uint3 cell = min(uint3(q * float(side)), side - 1U);
    return (cell.x * side + cell.y) * side + cell.z;
}

static float dense5_squared(float3 gap)
{
    return (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
}

#if !defined(SIXEL_RGBF32_POSITIONAL_LOOKUP)
/* The squared-distance difference relative to the seed is affine.
 * Its largest change from the cell center is the diameter times the
 * L1 distance between the two palette entries. Round the bound outward
 * to cover both FP32 distances and subnormal flush-to-zero. */
static bool dense5_may_win(float3 p, float d, float3 seed,
    float best, float diameter)
{
    float3 gap = abs(p - seed);
    float error = max(d, best) * 0x1p-15f + 0x1p-112f;
    return d - best <= diameter * (gap.x + gap.y + gap.z) + error;
}

/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void dense5_fp32_parents(
    constant packed_float3 *palette [[buffer(0)]],
    device Dense5Parent *parents [[buffer(1)]],
    constant uint &colors [[buffer(3)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= 512U) return;
    uint3 xyz = dense5_coordinates(gid, dense5_parent_side);
    float3 center = (float3(xyz) + 0.5f) * 0.125f;
    float best = INFINITY;
    float3 seed = float3(0.0f);
    for (uint c = 0; c < colors; ++c) {
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (d < best) {
            best = d;
            seed = p;
        }
    }
    uint count = 0;
    for (uint c = 0; c < colors; ++c) {
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (dense5_may_win(p, d, seed, best, 0.125f)) {
            parents[gid].index[count++] = uchar(c);
        }
    }
    parents[gid].count = count;
}

/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void dense5_fp32_cells(
    constant packed_float3 *palette [[buffer(0)]],
    device const Dense5Parent *parents [[buffer(1)]],
    device Dense5Cell *cells [[buffer(2)]],
    constant uint &side [[buffer(3)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= side * side * side) return;
    uint3 xyz = dense5_coordinates(gid, side);
    uint3 parent_xyz = xyz / (side / dense5_parent_side);
    uint parent = (parent_xyz.x * 8U + parent_xyz.y) * 8U + parent_xyz.z;
    uint n = parents[parent].count;
    if (n == 1U) {
        cells[gid].first.x = 1U | (uint(parents[parent].index[0]) << 8U);
        return;
    }
    const float diameter = 1.0f / float(side);
    float3 center = (float3(xyz) + 0.5f) * diameter;
    float best = INFINITY;
    float3 seed = float3(0.0f);
    for (uint i = 0; i < n; ++i) {
        uint c = parents[parent].index[i];
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (d < best) {
            best = d;
            seed = p;
        }
    }
    uint count = 0;
    uint packed[8] = {};
    for (uint i = 0; i < n; ++i) {
        uint c = parents[parent].index[i];
        float3 p = float3(palette[c]);
        float d = dense5_squared(center - p);
        if (dense5_may_win(p, d, seed, best, diameter)) {
            if (++count == 32U) {
                cells[gid].first.x = 0U;
                return;
            }
            packed[count >> 2U] |= c << (8U * (count & 3U));
        }
    }
    packed[0] |= count;
    cells[gid].first = uint4(packed[0], packed[1], packed[2], packed[3]);
    if (count >= 16U)
        cells[gid].rest = uint4(packed[4], packed[5], packed[6], packed[7]);
}

/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_5bit(
    constant packed_float3 *palette [[buffer(0)]],
    device const Dense5Parent *parents [[buffer(1)]],
    device const Dense5Cell *cells [[buffer(2)]],
    constant Dense5Params &params [[buffer(3)]],
    device const packed_float3 *pixels [[buffer(4)]],
    device const packed_float3 *tail [[buffer(5)]],
    device uchar *indexes [[buffer(6)]],
    device atomic_uint *repair_count [[buffer(7)]],
    device uint *repairs [[buffer(8)]],
    device uchar *indexes_tail [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= params.count) return;
    device uchar *out = gid < params.output_tail ? indexes + gid
        : indexes_tail + (gid - params.output_tail);
    float3 q = gid < params.input_tail ? float3(pixels[gid])
                                      : float3(tail[gid - params.input_tail]);
    bool grid = params.bounded_palette != 0U &&
        all(q >= 0.0f) && all(q <= 1.0f);
    if (!grid && !all(isfinite(q))) {
        *out = 0U;
        return;
    }
    uint cell = grid ? dense5_address(q, params.grid_side) : 0U;
    uint first = grid ? cells[cell].first.x : 0U;
    uint count = first & 255U;
    if (count == 1U) {
        *out = uchar(first >> 8U);
        return;
    }

    uint index = 0;
    float minimum = INFINITY, second = INFINITY;
    if (count != 0U) {
        device const uchar *list = (device const uchar *)(cells + cell) + 1U;
        for (uint i = 0; i < count; ++i) {
            uint c = list[i];
            float d = dense5_squared(q - float3(palette[c]));
            bool better = d < minimum;
            second = min(second, better ? minimum : d);
            minimum = better ? d : minimum;
            index = better ? c : index;
        }
    } else {
        uint parent = grid ? dense5_address(q, dense5_parent_side) : 0U;
        count = grid ? parents[parent].count : dense5_overflow;
        bool parent_list = count != dense5_overflow;
        if (!parent_list) count = params.colors;
        for (uint i = 0; i < count; ++i) {
            uint c = parent_list ? uint(parents[parent].index[i]) : i;
            float d = dense5_squared(q - float3(palette[c]));
            bool better = d < minimum;
            second = min(second, better ? minimum : d);
            minimum = better ? d : minimum;
            index = better ? c : index;
        }
    }
    *out = uchar(index);
    if (isfinite(minimum) && (count == 1U ||
            (isfinite(second) &&
             second - minimum > second * 0x1p-19f + 0x1p-118f))) return;
    uint slot = atomic_fetch_add_explicit(repair_count, 1u,
                                          memory_order_relaxed);
    if (slot < dense5_repair_limit) repairs[slot] = gid;
}

#else

/* Widen only boundary cells so the positional dither can pass through
 * sub-code-value excursions without discarding the candidate table. */
constant float dense5_positional_halo = 0.03125f;
constant float dense5_positional_error = 0x1p-16f;

static void dense5_positional_box(uint3 xyz, uint side,
    thread float3 &center, thread float3 &diameter)
{
    float step = 1.0f / float(side);
    float3 low = float3(xyz) * step;
    float3 high = low + step;
    low = select(low, float3(-dense5_positional_halo), xyz == 0U);
    high = select(high, float3(1.0f + dense5_positional_halo),
                  xyz == side - 1U);
    center = (low + high) * 0.5f;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Build the candidate bounds in the same signed space as the palette.
    center.yz = (center.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    diameter = high - low + 2.0f * dense5_positional_error;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    diameter.yz *= SIXEL_LOOKUP_CHROMA_SPAN;
#endif
}

static bool dense5_positional_may_win(float3 p, float d, float3 seed,
    float best, float3 diameter)
{
    float3 gap = abs(p - seed) * diameter;
    float error = max(d, best) * 0x1p-15f + 0x1p-112f;
    return d - best <= gap.x + gap.y + gap.z + error;
}

/* The positional consumer supplies only one builder dispatch. Each group
 * builds one 8-cube's candidate set, then assigns child cells to its lanes.
 * Expand both boxes for uncertainty in the dither's corrected coordinates. */
/* Accel: LOOKUP-5BIT metal-fp32 */
kernel void dense5_fp32_build_positional(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device Dense5Cell *cells [[buffer(2)]],
    uint group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]],
    uint lanes [[threads_per_threadgroup]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    threadgroup uchar candidates[256];
    threadgroup uint candidate_count;
    uint colors = counts.y;
    uint child_side = colors <= 32U ? 2U : 8U;
    uint side = 8U * child_side;
    uint parts = child_side == 2U ? 1U : 4U;
    uint parent = group / parts;
    uint part = group % parts;
    uint children = child_side * child_side * child_side / parts;
    uint first_child = part * children;
    uint3 parent_xyz = dense5_coordinates(parent, 8U);
    device Dense5Parent *parents = (device Dense5Parent *)
        (cells + side * side * side);
    float3 center, diameter;

    // Lanes find their portions of the parent minimum in parallel.
    threadgroup float minima[64];
    threadgroup uint seeds[64];
    dense5_positional_box(parent_xyz, 8U, center, diameter);
    float best = INFINITY;
    uint seed_id = 0U;
    for (uint i = lane; i < colors; i += lanes) {
        float d = dense5_squared(center - float3(palette[i]));
        if (d < best) {
            best = d;
            seed_id = i;
        }
    }
    minima[lane] = best;
    seeds[lane] = seed_id;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lane == 0U) {
        for (uint i = 1U; i < lanes; ++i) {
            if (minima[i] < best) {
                best = minima[i];
                seed_id = seeds[i];
            }
        }
        minima[0] = best;
        seeds[0] = seed_id;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Filter each palette entry in its own lane, and compact in ID order.
    best = minima[0];
    float3 seed = float3(palette[seeds[0]]);
    for (uint i = lane; i < colors; i += lanes) {
        float3 p = float3(palette[i]);
        candidates[i] = dense5_positional_may_win(p,
            dense5_squared(center - p), seed, best, diameter);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lane == 0U) {
        uint count = 0U;
        for (uint i = 0U; i < colors; ++i) {
            if (candidates[i] != 0U) {
                if (part == 0U) parents[parent].index[count] = uchar(i);
                candidates[count++] = uchar(i);
            }
        }
        if (part == 0U) parents[parent].count = count;
        candidate_count = count;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    // Parallel parts build their own parent list and write disjoint cells.
    for (uint child = first_child + lane; child < first_child + children;
         child += lanes) {
        uint3 xyz = parent_xyz * child_side
            + dense5_coordinates(child, child_side);
        uint cell = (xyz.x * side + xyz.y) * side + xyz.z;
        if (candidate_count == 1U) {
            cells[cell].first.x = 1U | (uint(candidates[0]) << 8U);
            continue;
        }

        dense5_positional_box(xyz, side, center, diameter);
        best = INFINITY;
        for (uint i = 0U; i < candidate_count; ++i) {
            float3 p = float3(palette[candidates[i]]);
            float d = dense5_squared(center - p);
            if (d < best) {
                best = d;
                seed = p;
            }
        }
        uint count = 0U;
        uint packed[8] = {};
        for (uint i = 0U; i < candidate_count; ++i) {
            uint c = candidates[i];
            float3 p = float3(palette[c]);
            if (dense5_positional_may_win(p, dense5_squared(center - p),
                                           seed, best, diameter)) {
                if (++count == 32U) {
                    break;
                }
                packed[count >> 2U] |= c << (8U * (count & 3U));
            }
        }
        if (count == 32U) {
            cells[cell].first.x = 0U;
            continue;
        }
        packed[0] |= count;
        cells[cell].first = uint4(packed[0], packed[1], packed[2], packed[3]);
        if (count >= 16U)
            cells[cell].rest =
                uint4(packed[4], packed[5], packed[6], packed[7]);
    }
}

static float4 dense5_distances(float3 q, uint4 ids,
    constant packed_float3 *palette)
{
    float3 a = q - float3(palette[ids.x]);
    float3 b = q - float3(palette[ids.y]);
    float3 c = q - float3(palette[ids.z]);
    float3 d = q - float3(palette[ids.w]);
    return float4(dense5_squared(a), dense5_squared(b),
                  dense5_squared(c), dense5_squared(d));
}

static float dense5_min4(float4 d)
{
    return min(min(d.x, d.y), min(d.z, d.w));
}

static uint dense5_min4(uint4 ids)
{
    return min(min(ids.x, ids.y), min(ids.z, ids.w));
}

static uint dense5_certify_pair(float best, float next, uint index,
    uint colors, float error)
{
    if (!isfinite(best)) return colors;
    if (colors == 1U) return 0U;
    if (!isfinite(next)) return colors;
    float margin = next * 0x1p-19f + 0x1p-118f;
    float clear = (next - best) - margin;
    if (clear <= 0.0f) return colors;
    // Compare squared bounds with slack to avoid a square root per query.
    // The floor also covers a squared bound that flushed to zero.
    float squared_limit = (64.0f * error * error) * next + 0x1p-116f;
    return clear * clear > squared_limit ? index : colors;
}

/* Evaluate short packed lists in fixed groups so independent palette
 * fetches can complete together. A tie carries equal first and second
 * distances into the exact-repair check. */
static uint dense5_short_list(float3 q, uint4 packed, uint count,
    constant packed_float3 *palette, uint colors, float error)
{
    uint4 shifts = uint4(0U, 8U, 16U, 24U);
    uint4 lanes = uint4(0U, 1U, 2U, 3U);
    uint4 lo = (uint4(packed.x >> 8U | packed.y << 24U) >> shifts) & 255U;
    uint4 hi = (uint4(packed.y >> 8U | packed.z << 24U) >> shifts) & 255U;
    float4 a = select(float4(INFINITY), dense5_distances(q, lo, palette),
                      lanes < count);
    float4 b = float4(INFINITY);
    if (count > 4U) {
        b = select(b, dense5_distances(q, hi, palette), lanes + 4U < count);
    }
    float best = dense5_min4(min(a, b));
    uint index = dense5_min4(min(select(uint4(255U), lo, a == best),
                               select(uint4(255U), hi, b == best)));
    a = select(a, float4(INFINITY), lo == index);
    b = select(b, float4(INFINITY), hi == index);
    float next = dense5_min4(min(a, b));
    return dense5_certify_pair(best, next, index, colors, error);
}

/* A zero count also covers truncated lists. The full palette remains
 * available at gamut edges and for unusually large query uncertainties. */
static uint lookup_rgbf32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const uchar *workspace, float error)
{
    if (!all(isfinite(q))) return colors;
    uint count = 0U;
    device const uchar *list = workspace;
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    if (error <= dense5_positional_error &&
            all(grid >= -dense5_positional_halo) &&
            all(grid <= 1.0f + dense5_positional_halo)) {
        uint side = colors <= 32U ? 16U : 64U;
        float3 address = clamp(grid, 0.0f, 1.0f);
        uint cell = dense5_address(address, side);
        device const Dense5Cell *entry =
            (device const Dense5Cell *)workspace + cell;
        uint first = entry->first.x;
        count = first & 255U;
        if (count == 1U) return first >> 8U;
        if (count >= 2U && count <= 8U)
            return dense5_short_list(q, entry->first, count, palette, colors,
                                    error);
        list = (device const uchar *)entry + 1U;
        if (count == 0U) {
            device const Dense5Parent *parents = (device const Dense5Parent *)
                (workspace + side * side * side * sizeof(Dense5Cell));
            uint parent = dense5_address(address, 8U);
            count = parents[parent].count;
            list = parents[parent].index;
        }
        if (count == 1U) return list[0];
    }
    float best = INFINITY, next = INFINITY;
    uint index = colors;
    for (uint i = 0U; i < (count == 0U ? colors : count); ++i) {
        uint c = count == 0U ? i : list[i];
        float d = dense5_squared(q - float3(palette[c]));
        if (d < best) {
            next = best;
            best = d;
            index = c;
        } else {
            next = min(next, d);
        }
    }
    return dense5_certify_pair(best, next, index, colors, error);
}

/* Feedback must round distance in the exhaustive consumer's order.
 * Its winner feeds the next phase, so even a rounded tie can propagate. */
static float dense5_feedback_squared(float3 gap)
{
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    return dense5_squared(gap);
#else
    return dot(gap, gap);
#endif
}

/* Spatial feedback needs the winning FP32 register within the dispatch.
 * The cell bounds exclude impossible winners, and the residual solver
 * uses the same squared distance and register order as exhaustive FS. */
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
    if (all(grid >= -dense5_positional_halo) &&
            all(grid <= 1.0f + dense5_positional_halo)) {
        uint side = colors <= 32U ? 16U : 64U;
        float3 clamped = clamp(grid, 0.0f, 1.0f);
        uint cell = dense5_address(clamped, side);
        device const Dense5Cell *entry =
            (device const Dense5Cell *)workspace + cell;
        uint first = entry->first.x;
        count = first & 255U;
        if (count == 1U) return first >> 8U;
        if (count >= 2U && count <= 8U) {
            uint4 packed = entry->first;
            uint4 shifts = uint4(0U, 8U, 16U, 24U);
            uint4 candidates = uint4(packed.x >> 8U | packed.y << 24U) >>
                shifts & 255U;
            float best = INFINITY;
            uint index = colors;
#pragma clang loop unroll(full)
            for (uint i = 0U; i < 4U; ++i) {
                uint c = i < count ? candidates[i] : 0U;
                float3 gap = q - float3(palette[c]);
                float d = dense5_feedback_squared(gap);
                if (i < count && d < best) {
                    best = d;
                    index = candidates[i];
                }
            }
            if (count > 4U) {
                candidates = uint4(packed.y >> 8U | packed.z << 24U) >>
                    shifts & 255U;
#pragma clang loop unroll(full)
                for (uint i = 0U; i < 4U; ++i) {
                    uint c = i + 4U < count ? candidates[i] : 0U;
                    float3 gap = q - float3(palette[c]);
                    float d = dense5_feedback_squared(gap);
                    if (i + 4U < count && d < best) {
                        best = d;
                        index = candidates[i];
                    }
                }
            }
            return index;
        }
        list = (device const uchar *)entry + 1U;
        if (count == 0U) {
            device const Dense5Parent *parents = (device const Dense5Parent *)
                (workspace + side * side * side * sizeof(Dense5Cell));
            uint parent = dense5_address(clamped, 8U);
            count = parents[parent].count;
            list = parents[parent].index;
        }
    }
    float best = INFINITY;
    uint index = colors;
    for (uint i = 0U; i < (count == 0U ? colors : count); ++i) {
        uint c = count == 0U ? i : list[i];
        float3 gap = q - float3(palette[c]);
        float distance = dense5_feedback_squared(gap);
        if (distance < best) {
            best = distance;
            index = c;
        }
    }
    return index;
}
#endif
