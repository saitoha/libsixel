// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;

struct DelaunayFloat32Params {
    uint count, colors, input_tail, output_tail;
};

struct DelaunayFloat32Table {
    float4 bounds[256][2];
    uint degrees[256];
    uint rows[256][256];
    uint seeds[4096];
};

// On the unit cube this slack exceeds the absolute roundoff of both
// squared distances and their affine difference. Use it both to enlarge
// the closed cells and for the voxel and radius bounds.
constant float delaunay_f32_slack = 0x1p-17f;

static float delaunay_f32_norm(float3 v)
{
    return fma(v.z, v.z, fma(v.y, v.y, v.x * v.x));
}

// Contract an outward box for each relaxed Voronoi cell. Translate the
// bisector equation by the site to avoid subtracting two large norms.
/* Accel: LOOKUP-DELAUNAY metal-fp32 */
kernel void delaunay_f32_build_bounds(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device DelaunayFloat32Table &table [[buffer(2)]],
    uint row [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]],
    uint group [[simdgroup_index_in_threadgroup]])
{
    // One real SIMD group owns the cell, even if the dispatch spans more.
    if (group != 0u) return;
    uint threads = simd_sum(1u);
    float3 site = float3(palette[row]);
    float3 lo(0.0f), hi(1.0f);
    for (uint i = lane; i < colors; i += threads) {
        float3 gap = float3(palette[i]) - site;
        float3 normal = 2.0f * gap;
        float radius = delaunay_f32_norm(gap) + delaunay_f32_slack;
        float3 terms = min(normal * -site, normal * (1.0f - site));
        for (uint axis = 0u; axis < 3u; ++axis) {
            float coefficient = normal[axis];
            if (abs(coefficient) <= delaunay_f32_slack) continue;
            float numerator = radius - terms[(axis + 1u) % 3u]
                                     - terms[(axis + 2u) % 3u];
            float limit = site[axis] + numerator / coefficient;
            if (coefficient > 0.0f)
                hi[axis] = min(hi[axis], limit + delaunay_f32_slack);
            else
                lo[axis] = max(lo[axis], limit - delaunay_f32_slack);
        }
    }
    lo = float3(simd_max(lo.x), simd_max(lo.y), simd_max(lo.z));
    hi = float3(simd_min(hi.x), simd_min(hi.y), simd_min(hi.z));
    if (lane == 0u) {
        table.bounds[row][0] = float4(lo, 0.0f);
        table.bounds[row][1] = float4(hi, 0.0f);
    }
}

// Include every closed-cell neighbor, allowing for roundoff in each
// bisector test. Truncating the distance key toward zero preserves a
// conservative radius bound and leaves eight bits for the register.
/* Accel: LOOKUP-DELAUNAY metal-fp32 */
kernel void delaunay_f32_build_sort(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device DelaunayFloat32Table &table [[buffer(2)]],
    uint row [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]],
    uint threads [[threads_per_threadgroup]])
{
    threadgroup uint keys[256];
    uint key = 0xffffffffu;
    if (lane < colors && lane != row) {
        float3 site = float3(palette[row]);
        float3 gap = float3(palette[lane]) - site;
        float3 lo = max(table.bounds[row][0].xyz,
                        table.bounds[lane][0].xyz);
        float3 hi = min(table.bounds[row][1].xyz,
                        table.bounds[lane][1].xyz);
        float3 a = 2.0f * gap * (lo - site);
        float3 b = 2.0f * gap * (hi - site);
        float distance = delaunay_f32_norm(gap);
        float lower = dot(min(a, b), float3(1.0f));
        float upper = dot(max(a, b), float3(1.0f));
        if (all(lo <= hi) && lower <= distance + delaunay_f32_slack &&
                upper >= distance - delaunay_f32_slack)
            key = (as_type<uint>(distance) & ~255u) | lane;
    }
    keys[lane] = key;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (uint width = 2u; width <= threads; width <<= 1u) {
        for (uint step = width >> 1u; step > 0u; step >>= 1u) {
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
    // At least one key is a sentinel because the row excludes itself.
    key = keys[lane];
    if (lane + 1u < threads && key != 0xffffffffu &&
            keys[lane + 1u] == 0xffffffffu)
        table.degrees[row] = lane + 1u;
    if (lane == 0u && key == 0xffffffffu) table.degrees[row] = 0u;
    table.rows[row][lane] = key;
}

constant uint delaunay_f32_edge = 16u;

/* Accel: LOOKUP-DELAUNAY metal-fp32 */
kernel void delaunay_f32_build_seeds(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    device DelaunayFloat32Table &table [[buffer(2)]],
    uint cell [[thread_position_in_grid]])
{
    uint edge = delaunay_f32_edge;
    uint3 code(cell / (edge * edge), cell / edge % edge, cell % edge);
    float3 center = (float3(code) + 0.5f) / float(edge);
    uint seed = 0u;
    float first = INFINITY, next = INFINITY;
    for (uint i = 0u; i < colors; ++i) {
        float distance = delaunay_f32_norm(center - float3(palette[i]));
        if (distance < first) {
            next = first;
            first = distance;
            seed = i;
        } else {
            next = min(next, distance);
        }
    }
    // A voxel that cannot leave the seed's closed cell needs no walk.
    // Use the closest corner of each adjacent bisector. For interior
    // seeds the cheap triangle bound certifies some voxels immediately.
    float limit = sqrt(first) + sqrt(3.0f) / float(edge);
    bool certified = next > limit * limit + delaunay_f32_slack;
    if (!certified) {
        float3 lo = float3(code) / float(edge);
        float3 hi = float3(code + 1u) / float(edge);
        float3 site = float3(palette[seed]);
        certified = true;
        for (uint i = 0u; i < table.degrees[seed]; ++i) {
            uint key = table.rows[seed][i];
            float3 other = float3(palette[key & 255u]);
            float3 corner = select(lo, hi, other > site);
            float gap = delaunay_f32_norm(corner - other) -
                        delaunay_f32_norm(corner - site);
            if (gap <= delaunay_f32_slack) {
                certified = false;
                break;
            }
        }
    }
    table.seeds[cell] = seed | (certified ? 0x80000000u : 0u);
}

static uint delaunay_f32_find(float3 q, constant packed_float3 *palette,
    uint colors, device const DelaunayFloat32Table &table)
{
    if (!all(q >= 0.0f) || !all(q <= 1.0f)) return colors;
    uint edge = delaunay_f32_edge;
    uint3 code = min(uint3(q * float(edge)), edge - 1u);
    uint center = table.seeds[(code.x * edge + code.y) * edge + code.z];
    if (center >> 31u) return center & 255u;

    float minimum = delaunay_f32_norm(q - float3(palette[center]));
    for (;;) {
        uint best = center;
        float nearest = INFINITY;
        float limit = 4.0f * minimum + 8.0f * delaunay_f32_slack;
        for (uint i = 0u; i < table.degrees[center]; ++i) {
            uint key = table.rows[center][i];
            if (as_type<float>(key & ~255u) > limit) break;
            uint id = key & 255u;
            float score = delaunay_f32_norm(q - float3(palette[id]));
            if (score < minimum) {
                minimum = score;
                best = id;
                break;
            }
            nearest = min(nearest, score);
        }
        // An improving exact neighbor exists unless the site's closed
        // cell contains q. Recheck overlapping scores in CPU precision.
        if (best == center) {
            // Squared distances have relative error, unlike the affine
            // plane tests used in graph construction. Budget both scores.
            float margin = nearest * 0x1p-20f + 0x1p-118f;
            return isfinite(nearest) && nearest - minimum <= margin
                ? colors : best;
        }
        center = best;
    }
}

/* Accel: LOOKUP-DELAUNAY metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_delaunay(
    device const packed_float3 *input [[buffer(0)]],
    device const packed_float3 *tail [[buffer(1)]],
    device uchar *output [[buffer(2)]],
    device uchar *output_tail [[buffer(3)]],
    constant packed_float3 *palette [[buffer(4)]],
    device const DelaunayFloat32Table &table [[buffer(5)]],
    constant DelaunayFloat32Params &p [[buffer(7)]],
    device atomic_uint *repair_count [[buffer(8)]],
    device uint *repairs [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    float3 q = gid < p.input_tail ? float3(input[gid])
                                  : float3(tail[gid - p.input_tail]);
    uint result = delaunay_f32_find(q, palette, p.colors, table);
    if (result == p.colors) {
        uint slot = atomic_fetch_add_explicit(repair_count, 1u,
                                               memory_order_relaxed);
        if (slot < 4096u) repairs[slot] = gid;
        result = 0u;
    }
    if (gid < p.output_tail) output[gid] = uchar(result);
    else output_tail[gid - p.output_tail] = uchar(result);
}
