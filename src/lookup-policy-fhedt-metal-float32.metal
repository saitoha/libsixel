// SPDX-License-Identifier: MIT
#include <metal_stdlib>
using namespace metal;
#if defined(SIXEL_FHEDT_OKLAB_DELTA)
constant uint oklab_grid_side = 64u;
constant uint oklab_grid_plane = 4096u;
constant uint oklab_grid_size = 262144u;
#ifndef SIXEL_FHEDT_NATIVE_GRID
#define SIXEL_FHEDT_CHROMA_MIN -0.5f
#define SIXEL_FHEDT_CHROMA_SPAN 1.0f
#define SIXEL_FHEDT_LUMA_WEIGHT 9u
#endif
constant float oklab_chroma_weight = 1.0f /
    (float(SIXEL_FHEDT_LUMA_WEIGHT) *
     SIXEL_FHEDT_CHROMA_SPAN * SIXEL_FHEDT_CHROMA_SPAN);
constant float3 native_fhedt_minimum(0.0f, SIXEL_FHEDT_CHROMA_MIN,
    SIXEL_FHEDT_CHROMA_MIN);
constant float3 native_fhedt_span(1.0f, SIXEL_FHEDT_CHROMA_SPAN,
    SIXEL_FHEDT_CHROMA_SPAN);

// Half-up seed rounding uses the unrounded multiply-add at a bin edge.
// For chroma, values at or above the binary64 midpoint just below zero
// round to 0.5 in the CPU's initial translation by +0.5.
static uint oklab_seed_axis(float v, bool chroma)
{
    float scale = chroma ? 63.0f / SIXEL_FHEDT_CHROMA_SPAN : 63.0f;
    float bias = chroma ? 0.5f - SIXEL_FHEDT_CHROMA_MIN * scale : 0.5f;
    uint bin = uint(fma(v, scale, bias));
    if (fma(v, scale, bias - float(bin)) < 0.0f &&
            !(bias == 32.0f && bin == 32u && v >= -0x1p-55f))
        --bin;
    return bin;
}

/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_oklab_seeds(constant packed_float3 *palette [[buffer(0)]],
    constant const uint2 &counts [[buffer(1)]],
    device uint *seeds [[buffer(3)]],
    device atomic_uint *invalid [[buffer(9)]],
    uint at [[thread_position_in_grid]])
{
    if (at >= counts.y) return;
    float3 value(palette[at]);
    bool bounded = all(value >= native_fhedt_minimum) &&
        all(value <= native_fhedt_minimum + native_fhedt_span);
#if defined(SIXEL_FHEDT_NATIVE_GRID)
    // An expanded palette uses weighted exhaustive search on the GPU.
    if (!bounded && all(isfinite(value))) {
        seeds[at] = 0x80000000u;
        return;
    }
#endif
    if (!bounded) {
        atomic_store_explicit(invalid, 1u, memory_order_relaxed);
        seeds[at] = 0u;
        return;
    }
    seeds[at] = oklab_seed_axis(value.x, false) |
        (oklab_seed_axis(value.y, true) << 6u) |
        (oklab_seed_axis(value.z, true) << 12u);
}

// A cell labels the weighted EDT of the quantized seeds. The squared
// chroma weight is the CPU's rounded float(1/9), slightly larger than 1/9.
/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_oklab_build(constant packed_float3 *palette [[buffer(0)]],
    constant const uint2 &counts [[buffer(1)]],
    device uchar *table [[buffer(2)]],
    constant const uint *seeds [[buffer(3)]],
    uint at [[thread_position_in_grid]])
{
    if (at >= oklab_grid_size) return;
    int3 site = int3(at & 63u, (at >> 6u) & 63u, at >> 12u);
    uint best = UINT_MAX, best_ab = UINT_MAX, best_seed = UINT_MAX;
    uint label = 0;
    for (uint i = counts.y; i != 0u;) {
        uint seed = seeds[--i] & 0x3ffffu;
        int3 d = site - int3(seed & 63u, (seed >> 6u) & 63u, seed >> 12u);
        uint ab = uint(d.y * d.y + d.z * d.z);
        uint cost = SIXEL_FHEDT_LUMA_WEIGHT * uint(d.x * d.x) + ab;
        if (cost < best || (cost == best && (ab < best_ab ||
                (ab == best_ab && seed < best_seed)))) {
            best = cost;
            best_ab = ab;
            best_seed = seed;
            label = i;
        }
    }
    table[at] = uchar(label);
#if defined(SIXEL_FHEDT_NATIVE_GRID)
    if (at == 0u) {
        uint extended = 0u;
        for (uint i = 0u; i < counts.y; ++i) extended |= seeds[i] >> 31u;
        table[oklab_grid_size + 256u] = uchar(extended);
    }
#endif
    // CPU refinement visits colliding seeds in reverse register order.
    if (at < counts.y) {
        uchar next = uchar(at);
        for (uint i = at; i != 0u;) {
            if (seeds[--i] == seeds[at]) {
                next = uchar(i);
                break;
            }
        }
        table[oklab_grid_size + at] = next;
    }
    (void)palette;
}

static float2 oklab_fhedt_difference(float a, float b)
{
    float hi = a - b;
    float term = hi - a;
    return float2(hi, (a - (hi - term)) + (-b - term));
}

static float2 oklab_fhedt_add(float2 a, float2 b)
{
    float2 difference = oklab_fhedt_difference(a.x, -b.x);
    float residual = (difference.y + a.y) + b.y;
    return oklab_fhedt_difference(difference.x, -residual);
}

static float2 oklab_fhedt_squared(float2 gap, float weight)
{
    float square = gap.x * gap.x;
    float low = fma(gap.x, gap.x, -square) + 2.0f * gap.x * gap.y;
    float high = square * weight;
    return float2(high, fma(square, weight, -high) + low * weight);
}

static float2 oklab_fhedt_precise_distance(float3 q, float3 p)
{
    float2 x = oklab_fhedt_squared(oklab_fhedt_difference(q.x, p.x), 1.0f);
    float2 y = oklab_fhedt_squared(oklab_fhedt_difference(q.y, p.y),
        oklab_chroma_weight);
    float2 z = oklab_fhedt_squared(oklab_fhedt_difference(q.z, p.z),
        oklab_chroma_weight);
    return oklab_fhedt_add(oklab_fhedt_add(x, y), z);
}

static void oklab_fhedt_consider(float3 query, uint index,
    constant packed_float3 *palette, thread uint &winner, thread float &best)
{
    float3 gap = query - float3(palette[index]);
    float distance = gap.x * gap.x +
        oklab_chroma_weight * (gap.y * gap.y + gap.z * gap.z);
    bool closer = distance < best;
    if (isfinite(best) &&
            abs(distance - best) <= max(distance, best) * 0x1p-20f) {
        float2 a = oklab_fhedt_precise_distance(query, float3(palette[index]));
        float2 b = oklab_fhedt_precise_distance(query, float3(palette[winner]));
        closer = a.x < b.x || (a.x == b.x && a.y < b.y);
    }
    if (closer) {
        winner = index;
        best = distance;
    }
}

static uint lookup_rgbf32_certified(float3 q,
    constant packed_float3 *palette, uint colors,
    device const uchar *table, float uncertainty)
{
    uint winner = 0;
    float best = INFINITY;
    (void)uncertainty;
    if (any(q < native_fhedt_minimum) ||
        any(q > native_fhedt_minimum + native_fhedt_span)
#if defined(SIXEL_FHEDT_NATIVE_GRID)
        || table[oklab_grid_size + 256u] != 0u
#endif
        ) {
        for (uint i = 0; i < colors; ++i)
            oklab_fhedt_consider(q, i, palette, winner, best);
        return winner;
    }

    // Preserve the discarded bits of (q - minimum) * (R - 1) at cell edges.
    float3 minimum = native_fhedt_minimum;
    float3 norm = q - minimum;
    float3 term = norm - q;
    float3 lo = (q - (norm - term)) + (-minimum - term);
    float3 scale = 63.0f / native_fhedt_span;
    float3 scaled = norm * scale;
    float3 error = fma(norm, scale, -scaled) + lo * scale;
    int3 lower = int3(scaled);
    float3 fraction = scaled - float3(lower);
    uint3 rounded = uint3(lower + int3((fraction > 0.5f) |
        ((fraction == 0.5f) & (error >= 0.0f))));
    lower -= int3((fraction == 0.0f) & (error < 0.0f));
    uint at = rounded.x + (rounded.y << 6u) + (rounded.z << 12u);
    uint label = table[at];
    if (table[oklab_grid_size + label] == label &&
            (rounded.x == 0u || table[at - 1u] == label) &&
            (rounded.x == 63u || table[at + 1u] == label) &&
            (rounded.y == 0u || table[at - 64u] == label) &&
            (rounded.y == 63u || table[at + 64u] == label) &&
            (rounded.z == 0u || table[at - 4096u] == label) &&
            (rounded.z == 63u || table[at + 4096u] == label)) return label;

    uint3 step = uint3(lower < 63) * uint3(1u, 64u, 4096u);
    uint base = uint(lower.x + (lower.y << 6) + (lower.z << 12));
    uint prev = colors;
    for (uint i = 0; i < 8u; ++i) {
        uint corner = base + (i & 1u) * step.x +
            ((i >> 1u) & 1u) * step.y + (i >> 2u) * step.z;
        uint candidate = table[corner];
        if (candidate == prev) continue;
        prev = candidate;
        uint next;
        do {
            oklab_fhedt_consider(q, candidate, palette, winner, best);
            next = table[oklab_grid_size + candidate];
            if (next == candidate) break;
            candidate = next;
        } while (true);
    }
    return winner;
}

static uint lookup_rgbf32(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *table)
{
    return lookup_rgbf32_certified(q, palette, colors, table, 0.0f);
}
#else
#ifndef REFINE
#define REFINE 1
#endif
#if REFINE && (POSITIONAL || FHEDT_FEEDBACK) && R < 256
typedef uint Table;
#elif REFINE && R < 256
typedef ushort Table;
#else
typedef uchar Table;
#endif

/* A grid cost needs 18 bits and a label needs eight. Reserve UINT_MAX
 * for a seedless cell; actual distances fit below that sentinel. */
typedef uint Grid;
static Grid grid_value(int cost, int label)
{
    return label < 0 ? UINT_MAX : (uint(cost) << 8) | uint(255 - label);
}
static int grid_cost(Grid value) { return int(value >> 8); }
static int grid_label(Grid value)
{
    return value == UINT_MAX ? -1 : 255 - int(value & 255);
}
/* R is specialized once per pipeline compilation.
 * The host supplies seeds rounded from native FP32 palette coordinates. */
struct FhedtBuildParams {
    uint colors, pixels, input_tail, output_tail, axis, dist2;
    uint planes;
    uint mode, width, phase_x, phase_y, channel_rgb;
    uint gradient_width, gradient_height, gradient_size;
    float strength;
};

/* Clear the column heads in populated Z planes. The X sweep consumes the
 * seed lists after the seed dispatch completes. */
static void fhedt_f32_clear(device uint *heads,
                       FhedtBuildParams p,
                       uint i)
{
    if (i < R * p.planes) heads[i] = UINT_MAX;
}

static void fhedt_f32_seed(device atomic_uint *heads,
                      constant uchar *palette,
                      constant uchar *z_to_plane,
                      FhedtBuildParams p,
                      uint i)
{
    uint y, z, previous;

    if (i >= p.colors) return;
    y = palette[3 * i + 1];
    z = palette[3 * i + 2];
    previous = atomic_exchange_explicit(heads + y + uint(z_to_plane[z]) * R, i,
        memory_order_relaxed);
    atomic_store_explicit(heads + R * p.planes + i, previous,
        memory_order_relaxed);
}

/* A seed's X cost is zero, so scan only that column's palette entries.
 * Threads write consecutive X cells. Explicit tie rules make the result
 * independent of list order: earlier X, then last colliding label. */
static void fhedt_f32_x(device const uint *heads,
                     device Grid *output,
                     constant uchar *palette,
                     FhedtBuildParams p,
                     uint at)
{
    uint candidate;
    int x, seed, best_x, best, distance, minimum;

    if (at >= R * R * p.planes) return;
    x = int(at % R);
    candidate = heads[at / R];
    minimum = 1 << 28;
    best_x = R;
    best = -1;
    while (candidate != UINT_MAX) {
        seed = palette[3 * candidate];
        distance = (x - seed) * (x - seed);
        if (distance < minimum || (distance == minimum &&
                (seed < best_x ||
                 (seed == best_x && int(candidate) > best)))) {
            minimum = distance;
            best_x = seed;
            best = int(candidate);
        }
        candidate = heads[R * p.planes + candidate];
    }
    output[at] = grid_value(minimum, best);
}

static void fhedt_f32_edt(device const Grid *input,
                     device Grid *output,
                     FhedtBuildParams p,
                     device Table *table,
                     constant uchar *plane_to_z,
                     uint line)
{
    ushort envelope[R];
    int k, q, i, old, numerator, denominator, start, end, at;
    int position, length, old_site;
    uint base, stride;
    Grid source;
    int cost, source_cost, label, next_start;
    device ushort *compact;

    if (line >= R * (p.axis == 2 ? R : p.planes)) return;
    base = p.axis == 0 ? line * R
        : p.axis == 1 ? line % R + (line / R) * R * R : line;
    stride = p.axis == 0 ? 1 : p.axis == 1 ? R : R * R;
    /* X and Y never read a plane with no seeds. Z visits only the
     * populated planes in original coordinate order, retaining axis ties. */
    length = p.axis == 2 ? int(p.planes) : R;
    k = -1;
    for (q = 0; q < length; ++q) {
        position = p.axis == 2 ? int(plane_to_z[q]) : q;
        source = input[base + uint(q) * stride];
        if (grid_label(source) < 0) continue;
        start = 0;
        while (k >= 0) {
            old_site = int(envelope[k] & 255u);
            old = p.axis == 2 ? int(plane_to_z[old_site]) : old_site;
            numerator = grid_cost(source) + position * position
                - grid_cost(input[base + uint(old_site) * stride]) - old * old;
            denominator = 2 * (position - old);
            /* First integer position at which the later source strictly
             * wins. Rounding preserves the CPU earlier-source tie. */
            start = numerator / denominator;
            start -= numerator < 0 && numerator % denominator != 0;
            ++start;
            if (start > int(envelope[k] >> 8u)) break;
            --k;
        }
        /* Intervals outside the output line cannot win. Each retained
         * interval can store its first sample and site in two bytes. */
        if (k >= 0 && start >= R) continue;
        ++k;
        envelope[k] = ushort(uint(q) | (uint(k == 0 ? 0 : start) << 8u));
    }
    end = k;
    if (end < 0) {
        for (i = 0; i < R; ++i)
            output[base + uint(i) * stride] = grid_value(1 << 28, -1);
        return;
    }
    /* Cache the active envelope site until its integer interval ends.
     * Keeping the synchronized output loop preserves coalesced Z writes. */
    k = -1;
    next_start = 0;
    for (i = 0; i < R; ++i) {
        if (i == next_start) {
            ++k;
            next_start = k < end ? int(envelope[k + 1] >> 8u) : R;
            old = int(envelope[k] & 255u);
            source = input[base + uint(old) * stride];
            position = p.axis == 2 ? int(plane_to_z[old]) : old;
            source_cost = grid_cost(source);
            label = grid_label(source);
        }
        at = int(base + uint(i) * stride);
        cost = source_cost + (i - position) * (i - position);
        if (p.axis == 2) {
#if REFINE && R < 256
            /* Keep the zero flag beside the label in the packed table. */
            compact = (device ushort *)output;
            compact[at] = ushort(label | (uint(cost == 0) << 8));
#else
            table[at] = uchar(label);
#endif
        } else {
            output[at] = grid_value(cost, label);
        }
    }
}

#if !POSITIONAL && !FHEDT_FEEDBACK
/* A binary32 significand times R-1 fits in 32 bits at every resolution.
 * Retain the integer and half bits of the exact lattice coordinate. */
static uint2 fhedt_f32_coordinate(float channel)
{
    uint bits = as_type<uint>(channel);
    uint exponent = (bits >> 23u) & 255u;
    if (exponent < 118u) return uint2(0u);
    uint product = ((bits & 0x7fffffu) | 0x800000u) * (R - 1u);
    uint shift = 150u - exponent;
    uint lower = shift == 32u ? 0u : product >> shift;
    return uint2(lower, lower + ((product >> (shift - 1u)) & 1u));
}
#endif

#if FHEDT_FEEDBACK
static float2 fhedt_f32_sum(float a, float b)
{
    float sum = a + b;
    float tail = sum - a;
    return float2(sum, (a - (sum - tail)) + (b - tail));
}

static float2 fhedt_f32_distance(float3 q, float3 site)
{
    float2 sum(0.0f);
    for (uint axis = 0u; axis < 3u; ++axis) {
        float2 gap = fhedt_f32_sum(q[axis], -site[axis]);
        float square = gap.x * gap.x;
        float tail = fma(gap.x, gap.x, -square) + 2.0f * gap.x * gap.y;
        float2 head = fhedt_f32_sum(sum.x, square);
        sum = fhedt_f32_sum(head.x, (head.y + sum.y) + tail);
    }
    return sum;
}

/* Most comparisons need a single float. Close distances require their
 * low terms before the register enters the next diffusion phase. */
static bool fhedt_f32_closer(float3 q, float3 site, float3 previous,
    float distance, float best)
{
    if (!isfinite(best) ||
            abs(distance - best) > max(distance, best) * 0x1p-20f)
        return distance < best;
    float2 a = fhedt_f32_distance(q, site);
    float2 b = fhedt_f32_distance(q, previous);
    return a.x < b.x || (a.x == b.x && a.y < b.y);
}
#endif

#if REFINE
template <typename Cell>
static bool fhedt_f32_boundary(device const Cell *table, uint3 p,
    uint at, uint label)
{
    return (p.x > 0u && (table[at - 1u] & 255u) != label)
        || (p.x + 1u < R && (table[at + 1u] & 255u) != label)
        || (p.y > 0u && (table[at - R] & 255u) != label)
        || (p.y + 1u < R && (table[at + R] & 255u) != label)
        || (p.z > 0u && (table[at - R * R] & 255u) != label)
        || (p.z + 1u < R && (table[at + R * R] & 255u) != label);
}

static uint3 fhedt_f32_corner_steps(uint3 lower)
{
    return uint3(lower < R - 1u) * uint3(1u, R, R * R);
}

#if R < 256
static void fhedt_f32_pack(device const ushort *grid,
    device Table *table, uint at)
{
    if (at >= R * R * R) return;
    uint3 coord(at % R, (at / R) % R, at / (R * R));
    uint cell = grid[at];
    uint boundary = uint(fhedt_f32_boundary(grid, coord, at, cell & 255u));
#if POSITIONAL || FHEDT_FEEDBACK
    /* Keep up to three distinct labels in traversal order.
     * More complex cells keep the full walk. */
    uint3 s = fhedt_f32_corner_steps(coord);
    uint3 labels(cell & 255u);
    uint count = 1u;
    for (uint corner = 1u; corner < 8u; ++corner) {
        uint offset = (corner & 1u) * s.x +
            ((corner >> 1u) & 1u) * s.y + (corner >> 2u) * s.z;
        uint label = grid[at + offset] & 255u;
        if (any(labels == label)) continue;
        if (count == 3u) {
            count = 0u;
            break;
        }
        labels[count++] = label;
    }
    cell |= (count << 10u) | (labels.y << 12u) | (labels.z << 20u);
#endif
    table[at] = Table(cell | (boundary << 9u));
}
#endif

static uint fhedt_f32_refine(float3 q, uint3 lower, device const Table *table,
    constant packed_float3 *palette, constant short *next, uint colors)
{
    float best = INFINITY, other = INFINITY;
    float3 winner_site(0.0f);
    uint winner = colors;
    int previous = -1;
#if FHEDT_FEEDBACK
    int older = -1;
#endif
    uint base = lower.x + R * (lower.y + R * lower.z);
#if (POSITIONAL || FHEDT_FEEDBACK) && R < 256
    uint cell = table[base];
    uint count = (cell >> 10u) & 3u;
    if (count != 0u) {
        uint a = cell & 255u;
        uint b = (cell >> 12u) & 255u;
        uint c = (cell >> 20u) & 255u;
        if (next[a] < 0 && next[b] < 0 && next[c] < 0) {
            if (count == 1u) return a;
            float3 u = q - float3(palette[a]);
            float3 v = q - float3(palette[b]);
            float da = dot(u, u), db = dot(v, v);
            float nearest = min(da, db), runner = max(da, db);
            uint candidate = db < da ? b : a;
            if (count == 3u) {
                float3 w = q - float3(palette[c]);
                float dc = dot(w, w);
                runner = min(runner, max(dc, nearest));
                if (dc < nearest) candidate = c;
                nearest = min(nearest, dc);
            }
            bool clear = runner - nearest > runner * 0x1p-20f + 0x1p-118f;
#if !FHEDT_FEEDBACK
            return clear ? candidate : colors;
#else
            // Resolve a near tie in traversal order with the full comparison.
            if (clear) return candidate;
#endif
        }
    }
#endif
    uint3 steps = fhedt_f32_corner_steps(lower);
    for (uint corner = 0u; corner < 8u; ++corner) {
        uint offset = (corner & 1u) * steps.x +
            ((corner >> 1u) & 1u) * steps.y + (corner >> 2u) * steps.z;
        int index = int(table[base + offset] & 255u);
#if FHEDT_FEEDBACK
        if (index == previous || index == older) continue;
        older = previous;
#else
        if (index == previous) continue;
#endif
        previous = index;
        do {
            float3 site = float3(palette[index]);
            if (winner == colors || any(winner_site != site)) {
                float3 gap = q - site;
                float dist = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
#if FHEDT_FEEDBACK
                bool closer = fhedt_f32_closer(q, site, winner_site, dist, best);
#else
                bool closer = dist < best;
#endif
                if (closer) {
                    other = best;
                    best = dist;
                    winner = uint(index);
                    winner_site = site;
                } else {
                    other = min(other, dist);
                }
            }
            index = next[index];
        } while (index >= 0);
    }
#if FHEDT_FEEDBACK
    return winner;
#else
    /* Overlapping FP32 distance bounds require native CPU refinement. */
    return other - best <= other * 0x1p-20f + 0x1p-118f && isfinite(other)
        ? colors : winner;
#endif
}
#endif

#if POSITIONAL || FHEDT_FEEDBACK
struct FhedtExteriorCell {
    ushort count;
    uchar labels[256];
};

#if FHEDT_FEEDBACK
#define FHEDT_SHELL_SUBDIVISIONS 16u
#define FHEDT_SHELL_BORDER 2u
#else
#define FHEDT_SHELL_SUBDIVISIONS 8u
#define FHEDT_SHELL_BORDER 1u
#endif
#define FHEDT_SHELL_WIDTH (FHEDT_SHELL_SUBDIVISIONS + 2u * FHEDT_SHELL_BORDER)
#define FHEDT_SHELL_FACE (FHEDT_SHELL_WIDTH * FHEDT_SHELL_WIDTH)

/* A dyadic shell surrounds the unit cube. Each cell's center winner is a
 * witness: a candidate can be dropped only if the affine difference of
 * squared distances stays positive throughout that closed cell. */
static void fhedt_f32_build_exterior(
    device FhedtExteriorCell *cells,
    constant packed_float3 *palette,
    FhedtBuildParams p,
    uint i)
{
    if (i >= 6u * FHEDT_SHELL_FACE) return;
    uint axis = i / (2u * FHEDT_SHELL_FACE);
    bool upper = i % (2u * FHEDT_SHELL_FACE) >= FHEDT_SHELL_FACE;
    float width = 1.0f / float(FHEDT_SHELL_SUBDIVISIONS);
    float3 center;
    center[axis] = upper ? 1.0625f : -0.0625f;
    center[(axis + 1u) % 3u] =
        (float(i % FHEDT_SHELL_WIDTH) + 0.5f) * width - 0.125f;
    center[(axis + 2u) % 3u] =
        (float((i / FHEDT_SHELL_WIDTH) % FHEDT_SHELL_WIDTH) + 0.5f)
        * width - 0.125f;
    float best = INFINITY;
    float3 witness(0.0f);
    for (uint c = 0; c < p.colors; ++c) {
        float3 site = float3(palette[c]);
        float3 gap = center - site;
        float distance = dot(gap, gap);
        if (distance < best) {
            best = distance;
            witness = site;
        }
    }
    uint count = 0u;
    for (uint c = 0; c < p.colors; ++c) {
        float3 site = float3(palette[c]);
        float3 gap = center - site;
        float3 delta = abs(site - witness);
#if FHEDT_FEEDBACK
        // The face-normal slab is wider than the two tangent intervals.
        float radius = (delta.x + delta.y + delta.z + delta[axis]) * width;
#else
        float radius = (delta.x + delta.y + delta.z) * width;
#endif
        // The margin covers float error over the shell's bounded domain.
        if (dot(gap, gap) - best <= radius + 0x1p-15f)
            cells[i].labels[count++] = uchar(c);
    }
    cells[i].count = ushort(count);
}

#if POSITIONAL
static float3 fhedt_f32_positional(float3 sample, uint x, uint y,
    constant FhedtBuildParams &p, device const float *noise,
    device const uchar *gradient, constant float *weights)
{
    float3 shift;
#if POSITIONAL == 1
    uint3 phase = ((x + y * 236u) * 119u + uint3(0u, 37u, 74u)) & 255u;
    shift = (float3(phase) * (1.0f / 128.0f) - 1.0f) * p.strength;
#elif POSITIONAL == 2
    uint3 phase = (((x + uint3(0u, 29u, 58u)) ^ (y * 149u)) * 1234u) & 511u;
    shift = (float3(phase) * (1.0f / 256.0f) - 1.0f) * p.strength;
#else
    uint sx = x + p.phase_x, sy = y + p.phase_y;
    if (p.channel_rgb != 0u) {
        uint3 ix = (sx + uint3(17u, 34u, 51u)) & 63u;
        uint3 iy = (sy + uint3(31u, 62u, 93u)) & 63u;
        uint3 phase = ix + iy * 64u;
        shift = float3(noise[phase.x], noise[phase.y], noise[phase.z]);
    } else {
        shift = float3(noise[(sx & 63u) + ((sy & 63u) * 64u)]);
    }
    if (x < p.gradient_width && y < p.gradient_height) {
        size_t at = size_t(y) * p.gradient_width + x;
        if (at < p.gradient_size) shift *= weights[gradient[at]];
    }
#endif
#if FUSED_QUERY
    return fma(shift, float3(32.0f / 255.0f), sample);
#else
    return sample + shift * (32.0f / 255.0f);
#endif
}

#endif

/* FHEDT defines exterior points by a native palette scan. Check the FP32
 * winner against the runner-up before accepting it in place of CPU FP64. */
static uint fhedt_f32_exterior(float3 q, constant packed_float3 *palette,
    uint colors, device const FhedtExteriorCell *cells)
{
#if !FHEDT_FEEDBACK
    if (!all(abs(q) <= 4.0f)) return colors;
#endif
    uint count = colors;
    device const uchar *labels = nullptr;
    if (all(q >= -0.125f) && all(q <= 1.125f)) {
        uint axis = (q.x < 0.0f || q.x > 1.0f) ? 0u
            : (q.y < 0.0f || q.y > 1.0f) ? 1u : 2u;
        uint side = q[axis] > 1.0f ? FHEDT_SHELL_FACE : 0u;
        uint u = min(uint(q[(axis + 1u) % 3u] * FHEDT_SHELL_SUBDIVISIONS +
            FHEDT_SHELL_BORDER), FHEDT_SHELL_WIDTH - 1u);
        uint v = min(uint(q[(axis + 2u) % 3u] * FHEDT_SHELL_SUBDIVISIONS +
            FHEDT_SHELL_BORDER), FHEDT_SHELL_WIDTH - 1u);
        device const FhedtExteriorCell &cell = cells[
            axis * (2u * FHEDT_SHELL_FACE) + side + v * FHEDT_SHELL_WIDTH + u];
        count = cell.count;
        labels = cell.labels;
        if (count == 1u) return labels[0];
    }
    float best = INFINITY, other = INFINITY;
    float3 winner_site(0.0f);
    uint winner = colors;
    for (uint i = 0; i < count; ++i) {
        uint c = labels != nullptr ? uint(labels[i]) : i;
        float3 site = float3(palette[c]);
        float3 d = q - site;
        float distance = (d.x * d.x + d.y * d.y) + d.z * d.z;
#if FHEDT_FEEDBACK
        bool closer = fhedt_f32_closer(q, site, winner_site, distance, best);
#else
        bool closer = distance < best;
#endif
        if (closer) {
            other = best;
            best = distance;
            winner = c;
            winner_site = site;
        } else {
            other = min(other, distance);
        }
    }
#if FHEDT_FEEDBACK
    return winner;
#else
    return other - best <= other * 0x1p-20f + 0x1p-118f && isfinite(other)
        ? colors : winner;
#endif
}
#endif

#if !FHEDT_FEEDBACK
/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_clear_grid(device uint *heads [[buffer(0)]],
    constant FhedtBuildParams &p [[buffer(6)]],
    uint i [[thread_position_in_grid]])
{
    fhedt_f32_clear(heads, p, i);
}

/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_seed_grid(device atomic_uint *heads [[buffer(0)]],
    constant uchar *palette [[buffer(2)]],
    constant uchar *z_to_plane [[buffer(7)]],
    constant FhedtBuildParams &p [[buffer(6)]],
    uint i [[thread_position_in_grid]])
{
    fhedt_f32_seed(heads, palette, z_to_plane, p, i);
}

/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_sweep_x(device const uint *heads [[buffer(0)]],
    device Grid *output [[buffer(1)]], constant uchar *palette [[buffer(2)]],
    constant FhedtBuildParams &p [[buffer(6)]],
    uint i [[thread_position_in_grid]])
{
    fhedt_f32_x(heads, output, palette, p, i);
}

/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_sweep_axis(device const Grid *input [[buffer(0)]],
    device Grid *output [[buffer(1)]], device Table *table [[buffer(3)]],
    constant uchar *plane_to_z [[buffer(8)]],
    constant FhedtBuildParams &p [[buffer(6)]],
    uint i [[thread_position_in_grid]])
{
    fhedt_f32_edt(input, output, p, table, plane_to_z, i);
}

#if REFINE && R < 256
/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_pack_grid(device const ushort *grid [[buffer(0)]],
    device Table *table [[buffer(3)]], uint i [[thread_position_in_grid]])
{
    fhedt_f32_pack(grid, table, i);
}
#endif

#if POSITIONAL
/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_exterior_grid(
    device FhedtExteriorCell *cells [[buffer(14)]],
    constant packed_float3 *palette [[buffer(1)]],
    constant FhedtBuildParams &p [[buffer(6)]],
    uint i [[thread_position_in_grid]])
{
    fhedt_f32_build_exterior(cells, palette, p, i);
}
#endif

/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void sixel_gpu_palette_rgbf32_fhedt(
    device const packed_float3 *pixels [[buffer(0)]],
    constant packed_float3 *palette [[buffer(1)]],
    device const Table *table [[buffer(2)]],
    device uchar *indexes [[buffer(3)]],
    device const packed_float3 *tail [[buffer(4)]],
    device uchar *index_tail [[buffer(5)]],
    constant FhedtBuildParams &p [[buffer(6)]],
    constant short *next [[buffer(7)]],
    device atomic_uint *repair_count [[buffer(8)]],
    device uint *repair_slots [[buffer(9)]],
    constant uchar *seeds [[buffer(10)]],
#if POSITIONAL
    device const float *noise [[buffer(11)]],
    device const uchar *gradient [[buffer(12)]],
    constant float *weights [[buffer(13)]],
    device const FhedtExteriorCell *exterior [[buffer(14)]],
    uint2 xy [[thread_position_in_grid]])
#else
    uint i [[thread_position_in_grid]])
#endif
{
#if POSITIONAL
    if (xy.x >= p.width) return;
    uint i = xy.y * p.width + xy.x;
#endif
    if (i >= p.pixels) return;
    float3 q = i < p.input_tail ? float3(pixels[i])
                               : float3(tail[i - p.input_tail]);
#if POSITIONAL
    q = fhedt_f32_positional(q, xy.x, xy.y, p, noise, gradient, weights);
#endif
    uint winner = p.colors;
    if (all(q >= 0.0f) && all(q <= 1.0f)) {
#if POSITIONAL
        /* The rounded product can cross a cell threshold only by landing
         * on it. The fused residual recovers which side owns that query. */
        float3 scaled = q * float(R - 1u);
        uint3 lower = uint3(scaled);
        float3 fraction = scaled - float3(lower);
        float3 residual = fma(q, float3(R - 1u), -scaled);
        uint3 rounded = lower + uint3((fraction > 0.5f) |
            ((fraction == 0.5f) & (residual >= 0.0f)));
#if REFINE
        lower -= uint3((fraction == 0.0f) & (residual < 0.0f));
#endif
#else
        uint2 x = fhedt_f32_coordinate(q.x);
        uint2 y = fhedt_f32_coordinate(q.y);
        uint2 z = fhedt_f32_coordinate(q.z);
        uint3 rounded(x.y, y.y, z.y);
#if REFINE
        uint3 lower(x.x, y.x, z.x);
#endif
#endif
        uint at = rounded.x + R * (rounded.y + R * rounded.z);
        uint cell = table[at];
        winner = cell & 255u;
#if REFINE
#if R < 256
        bool boundary = (cell & 512u) != 0u;
        bool zero = (cell & 256u) != 0u;
#else
        /* The winning seed has zero lattice cost iff its coordinate
         * matches the rounded query. R256 keeps one byte per cell. */
        bool boundary = fhedt_f32_boundary(table, rounded, at, winner);
        uint seed = winner * 3u;
        bool zero = p.dist2 && all(rounded ==
            uint3(seeds[seed], seeds[seed + 1u], seeds[seed + 2u]));
#endif
        if (next[winner] >= 0 || ((!p.dist2 || !zero) && boundary)) {
            winner = fhedt_f32_refine(q, lower, table,
                                     palette, next, p.colors);
        }
#endif
    }
#if POSITIONAL
    else {
        winner = fhedt_f32_exterior(q, palette, p.colors, exterior);
    }
#endif
    if (winner == p.colors) {
        uint slot = atomic_fetch_add_explicit(repair_count, 1u,
                                              memory_order_relaxed);
        if (slot < 4096u) repair_slots[slot] = i;
    }
    if (i < p.output_tail) indexes[i] = uchar(winner);
    else index_tail[i - p.output_tail] = uchar(winner);
}

#else
#define SIXEL_RGBF32_LOOKUP_CONFIG 1

struct FhedtFeedbackParams {
    uint planes, dist2, packed_boundary;
    uchar seeds[768], z_to_plane[256], plane_to_z[256];
    short next[256];
#if FHEDT_SPARSE_XY
    uchar ordered_labels[256];
    ushort plane_offsets[257];
#endif
};

static uint fhedt_feedback_table_offset(constant FhedtFeedbackParams &config)
{
    uint active = R * R * config.planes * sizeof(Grid);
#if REFINE && R < 256
    return active + max(active, uint(R * R * R * sizeof(ushort)));
#elif FHEDT_SPARSE_XY
    return active;
#else
    return 2u * active;
#endif
}

#if FHEDT_SPARSE_XY
/* Each X column consumes only seed rows in its Z plane. It folds the
 * original X tie into the row minimum before building the Y envelope. */
static void fhedt_feedback_xy(device Grid *output,
    constant FhedtFeedbackParams &config, uint line)
{
    if (line >= R * config.planes) return;
    uint plane = line / R;
    int x = int(line % R);
    uint at = config.plane_offsets[plane], end = config.plane_offsets[plane + 1];
    ushort envelope[R];
    int top = -1;
    do {
        uint label = config.ordered_labels[at++];
        int y = config.seeds[3u * label + 1u];
        int dx = x - int(config.seeds[3u * label]);
        int cost = dx * dx;
        while (at < end) {
            uint next = config.ordered_labels[at];
            if (config.seeds[3u * next + 1u] != y) break;
            ++at;
            int delta = x - int(config.seeds[3u * next]);
            int distance = delta * delta;
            if (distance < cost) {
                cost = distance;
                label = next;
            }
        }
        int start = 0;
        while (top >= 0) {
            uint previous = envelope[top] & 255u;
            int old_y = config.seeds[3u * previous + 1u];
            int old_dx = x - int(config.seeds[3u * previous]);
            int numerator = cost + y * y - old_dx * old_dx - old_y * old_y;
            int denominator = 2 * (y - old_y);
            /* Later Y wins only at a strictly lower integer distance. */
            start = numerator / denominator;
            start += numerator >= 0 || numerator % denominator == 0;
            if (start > int(envelope[top] >> 8u)) break;
            --top;
        }
        if (top >= 0 && start >= R) continue;
        ++top;
        envelope[top] = ushort(label | (uint(top == 0 ? 0 : start) << 8u));
    } while (at < end);

    int last = top;
    int next_start = 0, seed_y = 0, cost_x = 0, label = 0;
    top = -1;
    output += plane * R * R + uint(x);
    for (int y = 0; y < R; ++y) {
        if (y == next_start) {
            ++top;
            next_start = top < last ? int(envelope[top + 1] >> 8u) : R;
            label = int(envelope[top] & 255u);
            seed_y = config.seeds[3 * label + 1];
            int dx = x - int(config.seeds[3 * label]);
            cost_x = dx * dx;
        }
        int dy = y - seed_y;
        output[y * R] = grid_value(cost_x + dy * dy, label);
    }
}
#endif

static uint fhedt_feedback_exterior_offset(
    constant FhedtFeedbackParams &config)
{
    uint grid = R * R * R;
    return fhedt_feedback_table_offset(config) + grid * sizeof(Table)
        + (config.packed_boundary ? grid / 4u : 0u);
}

#if REFINE && R == 256
static void fhedt_feedback_pack_boundary(device const uint *table,
    device uchar *flags, uint i)
{
    // Four adjacent byte labels share the same six vectorized comparisons.
    uint x = i & 63u, y = (i >> 6u) & 255u, z = i >> 14u;
    uint c = table[i];
    uint left = x > 0u ? table[i - 1u] >> 24u : c & 255u;
    uint right = x < 63u ? table[i + 1u] << 24u : c & 0xff000000u;
    uint diff = c ^ ((c << 8u) | left);
    diff |= c ^ ((c >> 8u) | right);
    if (y > 0u) diff |= c ^ table[i - 64u];
    if (y < 255u) diff |= c ^ table[i + 64u];
    if (z > 0u) diff |= c ^ table[i - 16384u];
    if (z < 255u) diff |= c ^ table[i + 16384u];
    diff |= diff >> 4u;
    diff |= diff >> 2u;
    diff |= diff >> 1u;
    flags[i] = uchar((diff & 1u) | ((diff >> 7u) & 2u) |
        ((diff >> 14u) & 4u) | ((diff >> 21u) & 8u));
}
#endif

/* Accel: LOOKUP-FHEDT metal-fp32 */
kernel void fhedt_f32_feedback_build(
    constant packed_float3 *palette [[buffer(0)]],
    constant uint2 &counts [[buffer(1)]],
    device uchar *workspace [[buffer(2)]],
    constant FhedtFeedbackParams &config [[buffer(3)]],
    constant uint &step [[buffer(4)]],
    uint i [[thread_position_in_grid]])
{
    FhedtBuildParams p;
    p.colors = counts.y;
    p.planes = config.planes;
    device Grid *a = (device Grid *)workspace;
    device Grid *b = a + R * R * p.planes;
    device Table *table =
        (device Table *)(workspace + fhedt_feedback_table_offset(config));
    switch (step) {
#if !FHEDT_SPARSE_XY
    case 0u:
        fhedt_f32_clear(a, p, i);
        break;
    case 1u:
        fhedt_f32_seed((device atomic_uint *)a, config.seeds,
            config.z_to_plane, p, i);
        break;
    case 2u:
        fhedt_f32_x(a, b, config.seeds, p, i);
        break;
#endif
    case 3u:
#if FHEDT_SPARSE_XY
        fhedt_feedback_xy(a, config, i);
#else
        p.axis = 1u;
        fhedt_f32_edt(b, a, p, table, config.plane_to_z, i);
#endif
        break;
    case 4u:
        p.axis = 2u;
        fhedt_f32_edt(a, b, p, table, config.plane_to_z, i);
        break;
#if REFINE && R < 256
    case 5u:
        fhedt_f32_pack((device const ushort *)b, table, i);
        break;
#elif REFINE
    case 5u:
        fhedt_feedback_pack_boundary((device const uint *)table,
            (device uchar *)table + R * R * R, i);
        break;
#endif
    default:
        fhedt_f32_build_exterior((device FhedtExteriorCell *)(workspace +
            fhedt_feedback_exterior_offset(config)), palette, p, i);
        break;
    }
}

static uint lookup_rgbf32(float3 q, constant packed_float3 *palette,
    uint colors, device const uchar *workspace, constant uchar *raw_config)
{
    constant FhedtFeedbackParams &config =
        *(constant FhedtFeedbackParams *)raw_config;
    if (any(q < 0.0f) || any(q > 1.0f)) {
        device const FhedtExteriorCell *shell =
            (device const FhedtExteriorCell *)(workspace +
                fhedt_feedback_exterior_offset(config));
        return fhedt_f32_exterior(q, palette, colors, shell);
    }
    device const Table *table = (device const Table *)(workspace +
        fhedt_feedback_table_offset(config));
    float3 scaled = q * float(R - 1u);
    uint3 lower = uint3(scaled);
    float3 fraction = scaled - float3(lower);
#if REFINE && R < 256
    /* When all enclosing vertices carry the same uncollided seed, both the
     * rounded lookup and the optional refinement select that seed. Products
     * rounded to an integer can lie just below that boundary, so leave those
     * queries to the general path. */
    if (all(fraction != 0.0f)) {
        uint cell = table[lower.x + R * (lower.y + R * lower.z)];
        uint seed = cell & 255u;
        if (((cell >> 10u) & 3u) == 1u && config.next[seed] < 0)
            return seed;
    }
#endif
    uint3 rounded = lower + uint3(fraction > 0.5f);
    // Only a rounded product on the half-cell threshold needs its exact
    // multiplication error to decide the seed cell.
    if (any(fraction == 0.5f)) {
        float3 residual = fma(q, float3(R - 1u), -scaled);
        rounded += uint3((fraction == 0.5f) & (residual >= 0.0f));
    }
    uint at = rounded.x + R * (rounded.y + R * rounded.z);
    uint cell = table[at];
    uint label = cell & 255u;
#if REFINE
#if R < 256
    bool boundary = (cell & 512u) != 0u;
    bool zero = (cell & 256u) != 0u;
#else
    uint seed = label * 3u;
    bool boundary = config.packed_boundary
        ? ((table[R * R * R + (at >> 2u)] >> (at & 3u)) & 1u) != 0u
        : fhedt_f32_boundary(table, rounded, at, label);
    bool zero = config.dist2 && all(rounded ==
        uint3(config.seeds[seed], config.seeds[seed + 1u],
              config.seeds[seed + 2u]));
#endif
    if (config.next[label] >= 0 || ((!config.dist2 || !zero) && boundary)) {
        if (any(fraction == 0.0f)) {
            float3 residual = fma(q, float3(R - 1u), -scaled);
            lower -= uint3((fraction == 0.0f) & (residual < 0.0f));
        }
        return fhedt_f32_refine(q, lower, table, palette, config.next, colors);
    }
#endif
    return label;
}
#endif

#endif // SIXEL_FHEDT_OKLAB_DELTA
