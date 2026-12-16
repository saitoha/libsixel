// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct RbcFloat32Params {
    uint count, colors, input_tail, output_tail;
};

#if defined(RBC_FLOAT32_LOOKUP_PROGRAM)
enum { rbc_f32_cells = 32768 };
#else
enum { rbc_f32_cells = 4096 };
#endif

struct RbcFloat32Table {
    float4 rows[16][256];
    packed_float3 low[16], high[16];
    uint counts[16];
    // Seed in bits 0-7, cluster mask in 8-23, shortlist length in 24-27.
    // Bit 31 certifies the seed for the entire cell.
    uint seeds[rbc_f32_cells];
    uint2 candidates[rbc_f32_cells];
    uint bounded;
};

static uint rbc_f32_clusters(uint colors)
{
    return min(colors, 16u);
}

static float rbc_f32_norm(float3 d)
{
    // Explicit fusion reduces rounding within the conservative GPU bounds.
    return fma(d.z, d.z, fma(d.y, d.y, d.x * d.x));
}

static void rbc_f32_assign(constant packed_float3 *palette, uint colors,
    threadgroup uchar *owners, uint lane)
{
    uint groups = rbc_f32_clusters(colors);
    if (lane < colors) {
        float3 color = float3(palette[lane]);
        uint owner = 0u;
        float best = INFINITY;
        for (uint j = 0u; j < groups; ++j) {
            float3 pivot = float3(palette[j * colors / groups]);
            float d = rbc_f32_norm(color - pivot);
            if (d < best) {
                best = d;
                owner = j;
            }
        }
        owners[lane] = uchar(owner);
    }
}

static uint rbc_f32_pack(constant packed_float3 *palette, uint colors,
    threadgroup const uchar *owners, device RbcFloat32Table &table,
    uint lane, bool publish, thread float3 &low, thread float3 &high)
{
    uint count = 0u;
    low = float3(1.0f);
    high = float3(0.0f);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    low.yz = 0.5f * SIXEL_LOOKUP_CHROMA_SPAN;
    high.yz = -0.5f * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    for (uint i = 0u; i < colors; ++i) {
        if (owners[i] != lane) continue;
        float3 color = float3(palette[i]);
        low = min(low, color);
        high = max(high, color);
        if (publish) {
            uint column = count & ~3u;
            uint member = count & 3u;
            table.rows[lane][column][member] = color.x;
            table.rows[lane][column + 1u][member] = color.y;
            table.rows[lane][column + 2u][member] = color.z;
            table.rows[lane][column + 3u][member] = as_type<float>(i);
        }
        ++count;
    }
    if (publish) {
        // Initialize short vector tails. Lookup masks the padding lanes out.
        for (uint i = count; i < ((count + 3u) & ~3u); ++i) {
            uint column = i & ~3u;
            uint member = i & 3u;
            for (uint k = 0u; k < 4u; ++k)
                table.rows[lane][column + k][member] = 0;
        }
        table.counts[lane] = count;
        table.low[lane] = low;
        table.high[lane] = high;
    }
    return count;
}

#if !defined(RBC_FLOAT32_LOOKUP_PROGRAM)
/* Accel: LOOKUP-RBC metal-fp32 */
kernel void rbc_f32_build(constant packed_float3 *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device RbcFloat32Table &table [[buffer(2)]],
    uint lane [[thread_index_in_threadgroup]])
{
    threadgroup uchar owners[256];
    rbc_f32_assign(palette, colors, owners, lane);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    float3 low, high;
    if (lane < rbc_f32_clusters(colors))
        rbc_f32_pack(palette, colors, owners, table, lane, true, low, high);
}
#endif

static uint rbc_f32_cell(constant packed_float3 *palette, uint colors,
    device uint2 &ids, uint cell, uint edge, float pad, float border,
    thread float3 &low, thread float3 &high, thread float &limit)
{
    uint3 code(cell / (edge * edge), (cell / edge) % edge, cell % edge);
    low = float3(code) / float(edge) - pad;
    high = float3(code + 1u) / float(edge) + pad;
    low -= select(float3(0.0f), float3(border), code == 0u);
    high += select(float3(0.0f), float3(border), code == edge - 1u);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Intersect voxel and cluster bounds in signed palette coordinates.
    low.yz = (low.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
    high.yz = (high.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float3 q = (low + high) * 0.5f;
    uint seed = 0u;
    float best = INFINITY, next = INFINITY;
    for (uint i = 0u; i < colors; ++i) {
        float d = rbc_f32_norm(q - float3(palette[i]));
        if (d < best) {
            next = best;
            best = d;
            seed = i;
        } else {
            next = min(next, d);
        }
    }
    // A unique winner throughout the cell needs no cluster traversal.
    // The rounded radius includes the FP32 error in both center distances.
    float radius = sqrt(best) + length(high - low) * 1.00001f;
    if (next > radius * radius * (1.0f + 0x1p-15f) + 0x1p-112f) {
        return seed | 0x80000000u;
    }
    float3 pivot = float3(palette[seed]);
    uint2 packed_ids(seed, 0u);
    uint count = 1u;
    for (uint i = 0u; i < colors; ++i) {
        if (i == seed) continue;
        float3 member = float3(palette[i]);
        // The difference of squared distances is affine. Its minimum
        // over the cell is at the corner toward the competing color.
        float3 corner = select(low, high, member > pivot);
        float margin = rbc_f32_norm(corner - member) -
                       rbc_f32_norm(corner - pivot);
        // Cover the rounding of both distances near the unit cube.
        if (margin > 0x1p-17f) continue;
        if (count == 8u) {
            count = 0u;
            break;
        }
        packed_ids[count / 4u] |= i << ((count % 4u) * 8u);
        ++count;
    }
    if (count == 1u) {
        return seed | 0x80000000u;
    }
    if (count != 0u) {
        ids = packed_ids;
        return seed | (count << 24u);
    }
    limit = rbc_f32_norm(max(abs(low - pivot), abs(high - pivot)));
    limit = limit * (1.0f + 0x1p-15f) + 0x1p-112f;
    return seed;
}

#if defined(RBC_FLOAT32_LOOKUP_PROGRAM)
static uint rbc_f32_dither_edge(uint colors)
{
    return colors <= 32u ? 16u : 32u;
}

// Consumer programs have one build dispatch. Replicate the small cover
// in threadgroup memory to let every group build its independent cells.
/* Accel: LOOKUP-RBC metal-fp32 */
kernel void rbc_f32_build_dither(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device RbcFloat32Table &table [[buffer(2)]],
    uint group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    threadgroup uchar owners[256];
    threadgroup float3 lows[16], highs[16];
    threadgroup uint members[16];
    threadgroup bool bounded;
    uint colors = counts.y;
    uint groups = rbc_f32_clusters(colors);
    if (lane == 0u) {
        bounded = true;
        for (uint i = 0u; i < colors; ++i) {
            float3 q = float3(palette[i]);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
            q.yz = q.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
            bounded &= all(q >= 0.0f) && all(q <= 1.0f);
        }
        if (group == 0u) table.bounded = uint(bounded);
    }
    rbc_f32_assign(palette, colors, owners, lane);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (!bounded) return;
    if (lane < groups) {
        float3 low, high;
        members[lane] = rbc_f32_pack(palette, colors, owners, table, lane,
                                    group == 0u, low, high);
        lows[lane] = low;
        highs[lane] = high;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Cover positional rounding across all cell faces. Extend the outer
    // cells to certify common dither excursions beyond the source cube.
    uint cell = group * 256u + lane;
    float3 low, high;
    float limit;
    uint entry = rbc_f32_cell(palette, colors, table.candidates[cell],
        cell, rbc_f32_dither_edge(colors), 0x1p-14f, 0.0625f, low, high, limit);
    if (entry >> 24u == 0u) {
        for (uint j = 0u; j < groups; ++j) {
            if (!members[j]) continue;
            float3 gap = max(max(lows[j] - high, low - highs[j]), 0.0f);
            if (rbc_f32_norm(gap) <= limit) entry |= 1u << (8u + j);
        }
    }
    table.seeds[cell] = entry;
}
#else
/* Accel: LOOKUP-RBC metal-fp32 */
kernel void rbc_f32_seed(constant packed_float3 *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device RbcFloat32Table &table [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
    float3 low, high;
    float limit;
    uint entry = rbc_f32_cell(palette, colors, table.candidates[cell],
                              cell, 16u, 0.0f, 0.0f, low, high, limit);
    if (entry >> 24u != 0u) {
        table.seeds[cell] = entry;
        return;
    }
    uint mask = 0u;
    for (uint j = 0u; j < rbc_f32_clusters(colors); ++j) {
        if (!table.counts[j]) continue;
        float3 d = max(max(float3(table.low[j]) - high,
                           low - float3(table.high[j])), 0.0f);
        if (rbc_f32_norm(d) <= limit) mask |= 1u << j;
    }
    table.seeds[cell] = entry | (mask << 8u);
}
#endif

#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
static float rbc_f32_score(float3 d)
{
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    return (d.x * d.x + d.y * d.y) + d.z * d.z;
#else
    return dot(d, d);
#endif
}
#else
static float rbc_f32_score(float3 d)
{
    return rbc_f32_norm(d);
}
#endif

static uint rbc_f32_find(float3 q, constant packed_float3 *palette,
    uint colors, device const RbcFloat32Table &table, float error)
{
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
#if defined(RBC_FLOAT32_LOOKUP_PROGRAM)
    if (!all(isfinite(q))) return colors;
#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
    if (!table.bounded || any(abs(q) > 0x1p60f)) {
        float best = INFINITY;
        uint winner = colors;
        for (uint i = 0u; i < colors; ++i) {
            float d = rbc_f32_score(q - float3(palette[i]));
            if (d < best) {
                best = d;
                winner = i;
            }
        }
        return winner;
    }
#else
    if (!table.bounded || any(abs(q) > 0x1p60f)) return colors;
#endif
    uint edge = rbc_f32_dither_edge(colors);
    bool cell_valid = all(grid >= -0.0625f) && all(grid <= 1.0625f)
        && error <= 0x1p-14f;
#else
    if (any(q != saturate(q))) return colors;
    const uint edge = 16u;
    const bool cell_valid = true;
#endif
    if (colors == 1u) return 0u;
    uint3 code = min(uint3(saturate(grid) * float(edge)), edge - 1u);
    uint cell = (code.x * edge + code.y) * edge + code.z;
    uint entry = table.seeds[cell];
    uint seed = entry & 255u;
    if (cell_valid && entry >> 31u) return seed;
    float best = rbc_f32_score(q - float3(palette[seed]));
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
    float next = INFINITY;
#endif
    uint index = seed;
    uint count = entry >> 24u;
    if (cell_valid && count != 0u) {
        uint2 ids = table.candidates[cell];
        for (uint i = 1u; i < count; ++i) {
            uint id = (ids[i / 4u] >> ((i % 4u) * 8u)) & 255u;
            float d = rbc_f32_score(q - float3(palette[id]));
            if (d < best || (d == best && id < index)) {
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
                next = best;
#endif
                best = d;
                index = id;
            }
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
            else next = min(next, d);
#endif
        }
    }
    uint mask = cell_valid ? ((entry >> 8u) & 0xffffu)
        : (1u << rbc_f32_clusters(colors)) - 1u;
    while (mask != 0u) {
        uint j = ctz(mask);
        mask &= mask - 1u;
        float3 gap = max(max(float3(table.low[j]) - q,
                             q - float3(table.high[j])), 0.0f);
        float limit = best * (1.0f + 0x1p-15f) + 0x1p-112f;
        if (error != 0.0f) limit += (4.0f * sqrt(best) + 4.0f * error) * error;
        if (rbc_f32_norm(gap) > limit) continue;
        uint members = table.counts[j];
        for (uint i = 0u; i < members; i += 4u) {
            float4 dx = q.x - table.rows[j][i];
            float4 dy = q.y - table.rows[j][i + 1u];
            float4 dz = q.z - table.rows[j][i + 2u];
            uint4 ids = as_type<uint4>(table.rows[j][i + 3u]);
            bool4 valid = (ids != seed) & (i + uint4(0, 1, 2, 3) < members);
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
            float4 scores = (dx * dx + dy * dy) + dz * dz;
#elif defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
            float3 a(dx.x, dy.x, dz.x), b(dx.y, dy.y, dz.y);
            float3 c(dx.z, dy.z, dz.z), d(dx.w, dy.w, dz.w);
            float4 scores(dot(a, a), dot(b, b), dot(c, c), dot(d, d));
#else
            float4 scores = fma(dz, dz, fma(dy, dy, dx * dx));
#endif
            scores = select(float4(INFINITY), scores, valid);
            float first = min(min(scores.x, scores.y), min(scores.z, scores.w));
#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
            if (first <= best) {
                uint4 tied = select(uint4(colors), ids, scores == first);
                uint winner = min(min(tied.x, tied.y), min(tied.z, tied.w));
                index = first == best ? min(index, winner) : winner;
                best = first;
            }
#else
            if (first > best) {
                next = min(first, next);
                continue;
            }
            uint lane = first == scores.x ? 0u : first == scores.y ? 1u :
                        first == scores.z ? 2u : 3u;
            scores[lane] = INFINITY;
            next = min(best, min(next, min(min(scores.x, scores.y),
                                           min(scores.z, scores.w))));
            best = first;
            index = ids[lane];
#endif
        }
    }
#if !defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) && !defined(SIXEL_NATIVE_LOOKUP_EXACT)
    // Recheck overlapping distances in double before publishing indexes.
    if (isfinite(next)) {
        float margin = next * 0x1p-19f + 0x1p-118f;
        if (error != 0.0f) margin += 4.0f * sqrt(next) * error;
        if (next - best <= margin) return colors;
    }
#endif
    return index;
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
    return rbc_f32_find(q, palette, colors,
        *(device const RbcFloat32Table *)workspace, 0.0f);
}
#elif defined(RBC_FLOAT32_LOOKUP_PROGRAM)
static uint lookup_rgbf32_certified(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace, float error)
{
    return rbc_f32_find(q, palette, colors,
        *(device const RbcFloat32Table *)workspace, error);
}
#else

/* Accel: LOOKUP-RBC metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_rbc(
    device const packed_float3 *input [[buffer(0)]],
    device const packed_float3 *tail [[buffer(1)]],
    device uchar *output [[buffer(2)]],
    device uchar *output_tail [[buffer(3)]],
    constant packed_float3 *palette [[buffer(4)]],
    device const RbcFloat32Table &table [[buffer(5)]],
    constant RbcFloat32Params &p [[buffer(7)]],
    device atomic_uint *repair_count [[buffer(8)]],
    device uint *repairs [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    float3 q = gid < p.input_tail ? float3(input[gid])
                                  : float3(tail[gid - p.input_tail]);
    uint result = rbc_f32_find(q, palette, p.colors, table, 0.0f);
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
