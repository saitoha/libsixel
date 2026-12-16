// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct VptreeFloat32Params {
    uint count, colors, input_tail, output_tail;
};

static uint
vptree_f32_stride(uint colors)
{
    return (colors + 3u) & ~3u;
}

static uint
vptree_f32_edge(uint colors)
{
    return colors <= 32u ? 8u : 16u;
}

static float
vptree_f32_norm(float3 d)
{
    return (d.x * d.x + d.y * d.y) + d.z * d.z;
}

/* Each palette entry owns a distance-ordered row padded to four lanes.
 * The transposed RGB rows follow the bound keys, then the seed grid. */
static uchar
vptree_f32_seed(uint cell, constant packed_float3 *palette,
    uint colors, uint edge)
{
    uint mask = edge - 1u;
    float3 q = (float3(cell / (edge * edge),
                       (cell / edge) & mask, cell & mask) + 0.5f)
        / float(edge);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    // Transform only the seed grid. Distances use signed palette coordinates.
    q.yz = (q.yz - 0.5f) * SIXEL_LOOKUP_CHROMA_SPAN;
#endif
    float best = INFINITY;
    uint seed = 0;
    for (uint i = 0; i < colors; ++i) {
        float distance = vptree_f32_norm(q - float3(palette[i]));
        if (distance < best) {
            best = distance;
            seed = i;
        }
    }
    return uchar(seed);
}

/* Accel: LOOKUP-VPTREE metal-fp32 */
kernel void
vptree_f32_build(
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
    uint colors = counts.y;
    uint stride = vptree_f32_stride(colors);
    uint row_entries = colors * stride;
    uint coords_offset = row_entries * sizeof(uint);
    uint seed_offset = coords_offset + row_entries * 3u * sizeof(float);
    if (row >= colors) {
        uint cell = (row - colors) * 256u + lane;
        workspace[seed_offset + cell] =
            vptree_f32_seed(cell, palette, colors, vptree_f32_edge(colors));
        return;
    }
#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
    if (row == 0u && lane == 0u) {
        bool bounded = true;
        for (uint i = 0; i < colors; ++i) {
            float3 color = float3(palette[i]);
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
            color.yz = color.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
            bounded &= all(color >= 0.0f) && all(color <= 1.0f);
        }
        uint cells = vptree_f32_edge(colors);
        device uint *flag =
            (device uint *)(workspace + seed_offset + cells * cells * cells);
        *flag = uint(bounded);
    }
#endif
    device uint *rows = (device uint *)workspace;
    device float *coords =
        (device float *)(workspace + coords_offset);

    // Drop the low eight radius bits to make room for the register ID.
    uint key = 0xffffffffu;
    if (lane < colors) {
        float3 diff = float3(palette[row]) - float3(palette[lane]);
        float d = vptree_f32_norm(diff);
        key = (as_type<uint>(d) & ~255u) | lane;
    }
    keys[lane] = key;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (uint width = 2u; width < 2u * colors; width <<= 1) {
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

    if (lane >= stride) return;
    key = keys[lane];
    rows[row * stride + lane] = key;
    float3 color = lane < colors ? float3(palette[key & 255u]) : float3(0.0f);
    uint base = row * stride * 3u + (lane / 4u) * 12u + lane % 4u;
    coords[base] = color.x;
    coords[base + 4u] = color.y;
    coords[base + 8u] = color.z;
}

#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
static float
vptree_f32_feedback_distance(float3 gap)
{
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    return vptree_f32_norm(gap);
#else
    return dot(gap, gap);
#endif
}

static uint
lookup_rgbf32(float3 q, constant packed_float3 *palette, uint colors,
    device const uchar *workspace)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    q.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    uint width = vptree_f32_stride(colors) / 4u;
    uint edge = vptree_f32_edge(colors);
    uint entries = colors * width;
    device const uint4 *rows = (device const uint4 *)workspace;
    device const float4 *coords = (device const float4 *)(rows + entries);
    device const uchar *seeds = (device const uchar *)(coords + entries * 3u);
    device const uint *bounded =
        (device const uint *)(seeds + edge * edge * edge);
    float3 grid = q;
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    grid.yz = grid.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    // The exhaustive phase kernel is also the fallback outside the bounded
    // domain. It uses the same arithmetic and strictly ordered registers.
    if (!*bounded || !all(grid >= -1.0f) || !all(grid <= 2.0f)) {
        float best = INFINITY;
        uint winner = colors;
        for (uint i = 0; i < colors; ++i) {
            float distance = vptree_f32_feedback_distance(
                q - float3(palette[i]));
            if (distance < best) {
                best = distance;
                winner = i;
            }
        }
        return winner;
    }
    if (colors == 1u) return 0u;
    uint3 cell = min(uint3(clamp(grid, 0.0f, 1.0f) * float(edge)), edge - 1u);
    uint seed = seeds[(cell.x * edge + cell.y) * edge + cell.z];
    float best = vptree_f32_feedback_distance(q - float3(palette[seed]));
    uint winner = seed;
    // Any register that improves or ties the seed is within twice its
    // distance. Round the cutoff outward for the two FP32 distance orders.
    float limit = best * (4.0f + 0x1p-15f) + 0x1p-112f;
    uint row = seed * width;
    for (uint i = 0; i < width; ++i) {
        uint4 keys = rows[row + i];
        if (as_type<float>(keys.x & ~255u) > limit) break;
        uint base = (row + i) * 3u;
        float4 r = q.x - coords[base];
        float4 g = q.y - coords[base + 1u];
        float4 b = q.z - coords[base + 2u];
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
        float4 distance = (r * r + g * g) + b * b;
#else
        float4 distance = float4(dot(float3(r.x, g.x, b.x),
                                     float3(r.x, g.x, b.x)),
                                 dot(float3(r.y, g.y, b.y),
                                     float3(r.y, g.y, b.y)),
                                 dot(float3(r.z, g.z, b.z),
                                     float3(r.z, g.z, b.z)),
                                 dot(float3(r.w, g.w, b.w),
                                     float3(r.w, g.w, b.w)));
#endif
        distance = select(distance, float4(INFINITY), keys == 0xffffffffu);
        float lowest = min(min(distance.x, distance.y),
                           min(distance.z, distance.w));
        if (lowest <= best) {
            uint4 tied = select(uint4(colors), keys & 255u, distance == lowest);
            uint index = min(min(tied.x, tied.y), min(tied.z, tied.w));
            winner = lowest == best ? min(winner, index) : index;
            best = lowest;
        }
    }
    return winner;
}
#else
static uint
vptree_f32_search(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace, float error)
{
    uint stride = vptree_f32_stride(colors);
    uint edge = vptree_f32_edge(colors);
    uint row_entries = colors * stride;
    uint coords_offset = row_entries * sizeof(uint);
    uint seed_offset = coords_offset + row_entries * 3u * sizeof(float);
    device const uint4 *rows = (device const uint4 *)workspace;
    device const float4 *coords =
        (device const float4 *)(workspace + coords_offset);
    device const uchar *seeds = workspace + seed_offset;
    if (!all(isfinite(q))) return colors;
    uint3 cell = min(uint3(clamp(q, 0.0f, 1.0f) * float(edge)), edge - 1u);
    uint seed = seeds[(cell.x * edge + cell.y) * edge + cell.z];
    float best = vptree_f32_norm(q - float3(palette[seed]));

    // A competitor within the seed distance lies inside twice that
    // distance from the seed. Round the squared cutoff outward to cover
    // the FP32 errors in both norms. The stored radius is rounded down.
    float limit = best * (4.0f + 0x1p-15f) + 0x1p-112f;
    // A displaced query is at most sqrt(best) + error from the seed.
    if (error != 0.0f)
        limit += (8.0f * sqrt(best) + 4.0f * error) * error;
    if (!isfinite(limit)) return colors;
    float next = INFINITY;
    uint index = seed;
    for (uint i = 0; i < stride / 4u; ++i) {
        uint4 keys = rows[seed * (stride / 4u) + i];
        if (as_type<float>(keys.x & ~255u) > limit) break;

        uint base = seed * (stride / 4u) * 3u + i * 3u;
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
    if (isfinite(next)) {
        float margin = next * 0x1p-19f + 0x1p-118f;
        // The shared quadratic term cancels in the distance difference.
        if (error != 0.0f) margin += 4.0f * sqrt(next) * error;
        if (next - best <= margin) return colors;
    }
    return index;
}

#if defined(VPTREE_FP32_LOOKUP_PROGRAM)
static uint
lookup_rgbf32_certified(float3 q, constant packed_float3 *palette, uint colors,
    device const uchar *workspace, float error)
{
    if (colors == 1u) return all(isfinite(q)) ? 0u : colors;
    return vptree_f32_search(q, palette, colors, workspace, error);
}
#else
/* Accel: LOOKUP-VPTREE metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_vptree(
    device const packed_float3 *input [[buffer(0)]],
    device const packed_float3 *tail [[buffer(1)]],
    device uchar *output [[buffer(2)]],
    device uchar *output_tail [[buffer(3)]],
    constant packed_float3 *palette [[buffer(4)]],
    device const uchar *workspace [[buffer(5)]],
    constant VptreeFloat32Params &p [[buffer(7)]],
    device atomic_uint *repair_count [[buffer(8)]],
    device uint *repairs [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    float3 q = gid < p.input_tail ? float3(input[gid])
                                  : float3(tail[gid - p.input_tail]);
    uint result = p.colors == 1u ? 0u :
        vptree_f32_search(q, palette, p.colors, workspace, 0.0f);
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
#endif /* SIXEL_RGBF32_FEEDBACK_LOOKUP */
