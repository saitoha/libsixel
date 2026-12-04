// SPDX-License-Identifier: MIT
// This vptree implementation owns its builder, layout and query together.
// It does not include or call another lookup implementation.
#include <metal_stdlib>
using namespace metal;

#define SIXEL_BYTE_OPAQUE_LOOKUP 1

static uint vptree_distance(constant uchar *palette, uchar3 query, uint i)
{
    int3 gap;

    gap = int3(query) - int3(palette[3u * i], palette[3u * i + 1u],
        palette[3u * i + 2u]);
    return uint(gap.x * gap.x + gap.y * gap.y + gap.z * gap.z);
}
#if defined(VPTREE_RGB8_FRACTIONAL)
#define VPTREE_SEED_BITS 4u
#define VPTREE_SEED_SCALE 32u
#define VPTREE_SEED_DIAMETER 998u
#else
#define VPTREE_SEED_BITS 5u
#define VPTREE_SEED_SCALE 64u
#define VPTREE_SEED_DIAMETER 884u
#endif
#define VPTREE_SEED_MASK ((1u << VPTREE_SEED_BITS) - 1u)

/* Distance rows, packed RGB rows and seeds share the component table.
 * Bit 8 of a seed certifies the nearest color throughout its byte cell.
 * Queries use integer arithmetic without geometry tolerances.
 * Rows have stride 256, including short palettes and padded tails. */
static uint
vptree_seed(constant uchar *palette, uint ncolors, uint cell)
{
    int3 q, color, gap;
    uint best, minimum, second, distance, radius, i;

    /* Scale rational centers to integer coordinates. */
    q = int3(2u * (cell >> (2u * VPTREE_SEED_BITS)) + 1u,
             2u * ((cell >> VPTREE_SEED_BITS) & VPTREE_SEED_MASK) + 1u,
             2u * (cell & VPTREE_SEED_MASK) + 1u) * 255;
    best = 0u;
    minimum = second = 0xffffffffu;
    for (i = 0u; i < ncolors; ++i) {
        color = int3(palette[i * 3u], palette[i * 3u + 1u],
                     palette[i * 3u + 2u]) * VPTREE_SEED_SCALE;
        gap = q - color;
        distance = uint(gap.x * gap.x + gap.y * gap.y + gap.z * gap.z);
        if (distance < minimum) {
            second = minimum;
            minimum = distance;
            best = i;
        } else {
            second = min(second, distance);
        }
    }
    /* The second center distance must exceed the first by twice the
     * cell radius. The fractional grid also allows for rounded distances. */
    radius = uint(sqrt(float(minimum))) + 1u;
    uint cutoff = radius + VPTREE_SEED_DIAMETER;
    return best | (radius * radius >= minimum &&
                   second > cutoff * cutoff ? 256u : 0u);
}
/* Accel: LOOKUP-VPTREE metal */
kernel void vptree_build_table(
    constant uchar *palette [[buffer(0)]],
    constant uint& ncolors [[buffer(1)]],
    device uint *table [[buffer(3)]],
    uint row [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]],
    uint group [[threads_per_threadgroup]])
{
    threadgroup uint keys[256];
    threadgroup uint own_at;
    uchar3 center;
    uint width, step, other, a, b, at, key, index, rgb;
    bool ascending;

    if (row >= ncolors) {
        at = (row - ncolors) * group + lane;
        table[131072u + at] = vptree_seed(palette, ncolors, at);
        return;
    }
    center = uchar3(palette[row * 3u], palette[row * 3u + 1u],
                    palette[row * 3u + 2u]);
    keys[lane] = lane < ncolors
        ? (vptree_distance(palette, center, lane) << 8) | lane
        : 0xffffffffu;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (width = 2u; width < 2u * ncolors; width <<= 1) {
        for (step = width >> 1; step > 0u; step >>= 1) {
            other = lane ^ step;
            if (other > lane) {
                a = keys[lane];
                b = keys[other];
                ascending = (lane & width) == 0u;
                keys[lane] = ascending ? min(a, b) : max(a, b);
                keys[other] = ascending ? max(a, b) : min(a, b);
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
        }
    }
    /* Original indexes distinguish the center even among duplicate colors.
     * Locate and omit it in parallel, without a serial compaction pass. */
    if ((keys[lane] & 255u) == row) {
        own_at = lane;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    at = min(lane, ncolors > 1u ? ncolors - 2u : 0u);
    at += at >= own_at && ncolors > 1u;
    key = keys[at];
    index = key & 255u;
    rgb = uint(palette[index * 3u])
        | (uint(palette[index * 3u + 1u]) << 8)
        | (uint(palette[index * 3u + 2u]) << 16) | (index << 24);
    table[row * 256u + lane] = key;
    table[65536u + row * 256u + lane] = rgb;
}
static uint lookup_rgb8(uchar3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    device const uint *table;
    uint center, best, limit, at, key, cell;
    uint4 packed, scores;
    int4 dr, dg, db;

    (void)configuration;
    table = (device const uint *)workspace;
    cell = (uint(query.x >> 3) << 10) | (uint(query.y >> 3) << 5)
        | uint(query.z >> 3);
    center = table[131072u + cell];
    if (center >= 256u) return center & 255u;
    best = (vptree_distance(palette, query, center) << 8) | center;
    /* Every color no worse than c lies within twice |q-c|. Equality must
     * survive for ties. One scan suffices because the row is complete. */
    limit = 4u * (best >> 8);
    for (at = 0u; at + 1u < ncolors; at += 4u) {
        if ((table[center * 256u + at] >> 8) > limit) {
            break;
        }
        packed = ((device const uint4 *)table)[
            16384u + center * 64u + at / 4u];
        dr = int4(packed & 255u) - int(query.x);
        dg = int4((packed >> 8) & 255u) - int(query.y);
        db = int4((packed >> 16) & 255u) - int(query.z);
        scores = (uint4(dr * dr + dg * dg + db * db) << 8)
            | (packed >> 24);
        key = min(min(scores.x, scores.y), min(scores.z, scores.w));
        best = min(best, key);
    }
    return best & 255u;
}

/* Scan four sorted neighbors at a time using the scalar kernel's exact
 * FP32 dot-product order and the lowest-register tie rule. */
static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    device const uint *table = (device const uint *)workspace;
    uint3 code = uint3(clamp(query, 0.f, 255.f)) >> (8u - VPTREE_SEED_BITS);
    uint cell = (code.x << (2u * VPTREE_SEED_BITS)) |
        (code.y << VPTREE_SEED_BITS) | code.z;
    uint seed = table[131072u + cell];
    uint center = seed & 255u;
#if defined(VPTREE_RGB8_FRACTIONAL)
    if ((seed & 256u) && all(query >= 0.f) && all(query <= 255.f))
        return center;
#endif
    float3 gap = query - float3(palette[3u * center],
        palette[3u * center + 1u], palette[3u * center + 2u]);
    float minimum = dot(gap, gap);
    float limit = 4.f * minimum + 1.f;
    uint best = center;
    for (uint at = 0u; at + 1u < ncolors; at += 4u) {
        if (float(table[center * 256u + at] >> 8) > limit) break;
        uint4 packed = ((device const uint4 *)table)[
            16384u + center * 64u + at / 4u];
        float4 r = query.x - float4(packed & 255u);
        float4 g = query.y - float4((packed >> 8u) & 255u);
        float4 b = query.z - float4((packed >> 16u) & 255u);
        float4 d = float4(dot(float3(r.x, g.x, b.x), float3(r.x, g.x, b.x)),
                          dot(float3(r.y, g.y, b.y), float3(r.y, g.y, b.y)),
                          dot(float3(r.z, g.z, b.z), float3(r.z, g.z, b.z)),
                          dot(float3(r.w, g.w, b.w), float3(r.w, g.w, b.w)));
        float score = min(min(d.x, d.y), min(d.z, d.w));
        if (score <= minimum) {
            uint4 tied = select(uint4(ncolors), packed >> 24u, d == score);
            uint winner = min(min(tied.x, tied.y), min(tied.z, tied.w));
            best = score == minimum ? min(best, winner) : winner;
            minimum = score;
        }
    }
    (void)configuration;
    return best;
}
