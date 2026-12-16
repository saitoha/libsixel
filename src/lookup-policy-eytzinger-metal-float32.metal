/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

#if defined(EYTZINGER_FP32_LOOKUP_PROGRAM)
struct EytzingerFloat32Table {
    float4 sorted[256];
    ushort ranks[769];
    uchar indexes[256];
    ushort bounded;
};
static_assert(sizeof(EytzingerFloat32Table) == 5904, "workspace layout");
#define EYTZINGER_FP32_TABLE_SPACE device
#else
struct EytzingerFloat32Params {
    uint count, colors, input_tail, output_tail;
};
#define EYTZINGER_FP32_TABLE_SPACE constant
#endif

static void eytzinger_f32_measure_one(float3 q, float3 color, uint rank,
    thread float &best, thread float &second, thread uint &winner)
{
    float3 d = q - color;
    float distance = (d.x * d.x + d.y * d.y) + d.z * d.z;
    if (distance < best) {
        second = best;
        best = distance;
        winner = rank;
    } else {
        second = min(second, distance);
    }
}

static float eytzinger_f32_min(float4 v)
{
    return min(min(v.x, v.y), min(v.z, v.w));
}

static void eytzinger_f32_measure(float3 q, EYTZINGER_FP32_TABLE_SPACE const float4 *sorted,
    uint rank, uint colors, thread float &best, thread float &second,
    thread uint &winner)
{
    float3 a = q - sorted[rank].xyz;
    float3 b = q - sorted[rank + 1U].xyz;
    float3 c = q - sorted[rank + 2U].xyz;
    float3 d = q - sorted[rank + 3U].xyz;
    float4 r = float4(a.x, b.x, c.x, d.x);
    float4 g = float4(a.y, b.y, c.y, d.y);
    float4 blue = float4(a.z, b.z, c.z, d.z);
    uint4 lanes = uint4(0U, 1U, 2U, 3U);
    float4 distances = (r * r + g * g) + blue * blue;
    distances = select(float4(INFINITY), distances, rank + lanes < colors);
    float lowest = eytzinger_f32_min(distances);
    if (lowest < best) {
        uint4 choices = select(uint4(4U), lanes, distances == lowest);
        uint lane = min(min(choices.x, choices.y), min(choices.z, choices.w));
        second = min(best, eytzinger_f32_min(
            select(distances, float4(INFINITY), lane == lanes)));
        best = lowest;
        winner = rank + lane;
    } else {
        second = min(second, lowest);
    }
}

static bool eytzinger_f32_prune(float gap, float best, float slack)
{
    // Cauchy-Schwarz bounds the squared sum by three times squared RGB
    // distance. Shrink the gap for the rounded sums and only prune outside
    // the winning distance's uncertainty interval.
    gap -= slack;
    return gap > 0.0f && gap * gap > best * (3.0f + 0x1p-15f) + 0x1p-110f;
}

static uint eytzinger_f32_search(float3 q,
    EYTZINGER_FP32_TABLE_SPACE const float4 *sorted, float key, uint seed,
    uint colors, float slack, thread float &best, thread float &second)
{
    uint winner = 0U;
    if (colors <= 32U) {
        eytzinger_f32_measure_one(q, sorted[seed].xyz, seed, best,
                                  second, winner);
        int left = int(seed) - 1;
        uint right = seed + 1U;
        while (left >= 0 || right < colors) {
            if (left >= 0) {
                float4 color = sorted[left];
                if (eytzinger_f32_prune(key - color.w, best, slack)) {
                    left = -1;
                } else {
                    eytzinger_f32_measure_one(q, color.xyz, uint(left),
                                             best, second, winner);
                    --left;
                }
            }
            if (right < colors) {
                float4 color = sorted[right];
                if (eytzinger_f32_prune(color.w - key, best, slack)) {
                    right = colors;
                } else {
                    eytzinger_f32_measure_one(q, color.xyz, right,
                                             best, second, winner);
                    ++right;
                }
            }
        }
    } else {
        uint rank = seed & ~3U;
        eytzinger_f32_measure(q, sorted, rank, colors, best,
                              second, winner);
        for (int left = int(rank) - 4; left >= 0; left -= 4) {
            if (eytzinger_f32_prune(key - sorted[left + 3].w, best, slack))
                break;
            eytzinger_f32_measure(q, sorted, uint(left), colors,
                                  best, second, winner);
        }
        for (uint right = rank + 4U; right < colors; right += 4U) {
            if (eytzinger_f32_prune(sorted[right].w - key, best, slack))
                break;
            eytzinger_f32_measure(q, sorted, right, colors, best,
                                  second, winner);
        }
    }
    return winner;
}
#undef EYTZINGER_FP32_TABLE_SPACE

#if defined(EYTZINGER_FP32_LOOKUP_PROGRAM)
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
constant float eytzinger_f32_min_key = -SIXEL_LOOKUP_CHROMA_SPAN;
#else
constant float eytzinger_f32_min_key = 0.0f;
#endif

static float3 eytzinger_f32_grid(float3 color)
{
#if defined(SIXEL_LOOKUP_CHROMA_SPAN)
    color.yz = color.yz / SIXEL_LOOKUP_CHROMA_SPAN + 0.5f;
#endif
    return color;
}

/* Accel: LOOKUP-EYTZINGER metal-fp32 */
kernel void eytzinger_float32_build_lookup(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device EytzingerFloat32Table &table [[buffer(2)]],
    uint lane [[thread_index_in_threadgroup]])
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += counts.y;
#endif
    threadgroup float4 entries[256];
    uint colors = counts.y;
    float3 color = lane < colors ? float3(palette[lane]) : float3(0.0f);
    float3 grid = eytzinger_f32_grid(color);
    bool bounded = all(grid >= 0.0f) && all(grid <= 1.0f);
    float key = bounded ? (color.x + color.y) + color.z
                        : eytzinger_f32_min_key - 1.0f;
    entries[lane] = float4(color, key);
    threadgroup_barrier(mem_flags::mem_threadgroup);

    // Rank by projected sum. Break float ties by register so each lane
    // writes a unique slot. Ambiguous distances use the CPU order instead.
    if (lane < colors) {
        uint rank = 0U;
        for (uint i = 0; i < colors; ++i) {
            float other = entries[i].w;
            rank += uint(other < key || (other == key && i < lane));
        }
        table.sorted[rank] = entries[lane];
        table.indexes[rank] = uchar(lane);
        // An invalid entry sorts first and disables certification.
        if (rank == 0U) table.bounded = ushort(bounded);
    } else if (lane < ((colors + 3U) & ~3U)) {
        table.sorted[lane] = float4(0.0f);
        table.indexes[lane] = 0U;
    }
    threadgroup_barrier(mem_flags::mem_device);
    for (uint bin = lane; bin < 769U; bin += 256U) {
        uint lo = 0U, hi = colors - 1U;
        // The bins address the projection without shifting stored distances.
        float target = (float(bin) / 256.0f) + eytzinger_f32_min_key;
        while (lo < hi) {
            uint mid = (lo + hi) / 2U;
            if (table.sorted[mid].w < target) lo = mid + 1U;
            else hi = mid;
        }
        table.ranks[bin] = ushort(lo);
    }
}

#if defined(SIXEL_RGBF32_FEEDBACK_LOOKUP) || defined(SIXEL_NATIVE_LOOKUP_EXACT)
// Feedback must choose the same register as the exhaustive phase kernel.
// Preserve its distance accumulation order and lowest-register tie rule.
static void eytzinger_f32_feedback_group(float3 q,
    device const EytzingerFloat32Table &table, uint rank, uint colors,
    thread float &best, thread uint &winner)
{
    uint4 ranks = rank + uint4(0U, 1U, 2U, 3U);
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
    float4 a = table.sorted[ranks.x];
    float4 b = table.sorted[ranks.y];
    float4 c = table.sorted[ranks.z];
    float4 d = table.sorted[ranks.w];
    float4 r = q.x - float4(a.x, b.x, c.x, d.x);
    float4 g = q.y - float4(a.y, b.y, c.y, d.y);
    float4 blue = q.z - float4(a.z, b.z, c.z, d.z);
    float4 distance = (r * r + g * g) + blue * blue;
#else
    float3 a = q - table.sorted[ranks.x].xyz;
    float3 b = q - table.sorted[ranks.y].xyz;
    float3 c = q - table.sorted[ranks.z].xyz;
    float3 d = q - table.sorted[ranks.w].xyz;
    float4 distance = float4(dot(a, a), dot(b, b), dot(c, c), dot(d, d));
#endif
    float4 distances = select(float4(INFINITY), distance, ranks < colors);
    float lowest = eytzinger_f32_min(distances);
    if (lowest <= best) {
        uint4 indexes = uint4(table.indexes[ranks.x], table.indexes[ranks.y],
                              table.indexes[ranks.z], table.indexes[ranks.w]);
        uint4 tied = select(uint4(colors), indexes,
                            (ranks < colors) & (distances == lowest));
        uint index = min(min(tied.x, tied.y), min(tied.z, tied.w));
        winner = lowest == best ? min(winner, index) : index;
        best = lowest;
    }
}

static uint lookup_rgbf32(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace)
{
#if defined(SIXEL_LOOKUP_NORMALIZED_CHROMA)
    // Axis-normalized registers follow the palette. Indexes are shared.
    palette += colors;
    q.yz /= SIXEL_LOOKUP_NORMALIZED_CHROMA;
#endif
    device const EytzingerFloat32Table &table =
        *(device const EytzingerFloat32Table *)workspace;
    float best = INFINITY;
    uint winner = colors;
    float3 grid = eytzinger_f32_grid(q);
    if (!table.bounded || !all(grid >= -1.0f) || !all(grid <= 2.0f)) {
        for (uint i = 0U; i < colors; ++i) {
            float3 gap = q - float3(palette[i]);
#if defined(SIXEL_RGBF32_FEEDBACK_RGB_ORDER)
            float distance = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
#else
            float distance = dot(gap, gap);
#endif
            if (distance < best) {
                best = distance;
                winner = i;
            }
        }
        return winner;
    }

    // The same conservative projection bound also covers ties in the
    // FP32 distances. The selected residual feeds into later phases.
    float key = (q.x + q.y) + q.z;
    uint bin = uint(clamp(key - eytzinger_f32_min_key, 0.0f, 3.0f) * 256.0f);
    uint seed = table.ranks[bin] & ~3U;
    eytzinger_f32_feedback_group(q, table, seed, colors, best, winner);
    for (int left = int(seed) - 4; left >= 0; left -= 4) {
        if (eytzinger_f32_prune(key - table.sorted[left + 3].w,
                               best, 0x1p-18f))
            break;
        eytzinger_f32_feedback_group(q, table, uint(left), colors,
                                    best, winner);
    }
    for (uint right = seed + 4U; right < colors; right += 4U) {
        if (eytzinger_f32_prune(table.sorted[right].w - key,
                               best, 0x1p-18f))
            break;
        eytzinger_f32_feedback_group(q, table, right, colors, best, winner);
    }
    return winner;
}
#else
static uint lookup_rgbf32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const uchar *workspace, float error)
{
    (void)palette;
    if (colors == 1U) return 0U;
    device const EytzingerFloat32Table &table =
        *(device const EytzingerFloat32Table *)workspace;
    if (!table.bounded || !all(q >= -1.0f) || !all(q <= 2.0f) ||
        !(error <= 0x1p-16f)) return colors;

    float key = (q.x + q.y) + q.z;
    uint seed = table.ranks[uint(clamp(key, 0.0f, 3.0f) * 256.0f)];
    float best = INFINITY, second = INFINITY;
    // The L2 query error affects both the projected gap and the radius
    // through the triangle inequality. Four times the bound covers both.
    uint winner = eytzinger_f32_search(q, table.sorted, key, seed, colors,
        0x1p-18f + 4.0f * error, best, second);
    if (isfinite(second)) {
        float gap = second - best - second * 0x1p-19f - 0x1p-118f;
        // A query perturbation changes the distance difference by at
        // most 2 * error * (sqrt(best) + sqrt(second)).
        if (!(gap > 0.0f &&
              gap * gap > (64.0f * error * error) * second + 0x1p-116f))
            return colors;
    }
    return table.indexes[winner];
}
#endif
#else
/* Accel: LOOKUP-EYTZINGER metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_eytzinger(
    device const packed_float3 *input [[buffer(0)]],
    device const packed_float3 *tail [[buffer(1)]],
    device uchar *output [[buffer(2)]],
    device uchar *output_tail [[buffer(3)]],
    constant float4 *sorted [[buffer(4)]],
    constant ushort *ranks [[buffer(5)]],
    constant uchar *indexes [[buffer(6)]],
    constant EytzingerFloat32Params &p [[buffer(7)]],
    device atomic_uint *repair_count [[buffer(8)]],
    device uint *repairs [[buffer(9)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    float3 q = gid < p.input_tail ? float3(input[gid])
                                  : float3(tail[gid - p.input_tail]);
    uint result = 0;
    if (p.colors != 1U) {
        bool uncertain = !all(q >= 0.0f) || !all(q <= 1.0f);
        if (!uncertain) {
            float best = INFINITY, second = INFINITY;
            float key = (q.x + q.y) + q.z;
            uint seed = ranks[uint(key * 256.0f)];
            uint winner = eytzinger_f32_search(q, sorted, key, seed, p.colors,
                                                 0x1p-20f, best, second);
            result = indexes[winner];
            uncertain = isfinite(second) &&
                second - best <= second * 0x1p-19f + 0x1p-118f;
        }
        if (uncertain) {
            uint slot = atomic_fetch_add_explicit(repair_count, 1U,
                                                   memory_order_relaxed);
            if (slot < 4096U) repairs[slot] = gid;
        }
    }
    if (gid < p.output_tail) output[gid] = uchar(result);
    else output_tail[gid - p.output_tail] = uchar(result);
}
#endif
