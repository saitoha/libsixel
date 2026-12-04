#include <metal_stdlib>
using namespace metal;
#ifndef REFINE
#define REFINE 1
#endif
#define PACK_FLAGS (REFINE && R != 256)
#if PACK_FLAGS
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
 * Preserve quantized palette coordinates, collisions and axis ties. */
struct FhedtFractionalParams {
    uint shift, refine, dist2, planes;
    uchar z_to_plane[256], plane_to_z[256];
#if R == 256
    uchar ordered_labels[256];
    ushort plane_offsets[257];
#endif
};
#if R == 256
#define FH_TABLE_WORD (R*R*p.planes)

/* Each X column consumes only seed rows in its Z plane. It folds the
 * original X tie into the row minimum before building the Y envelope. */
/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_xy(device Grid *output [[buffer(3)]],
    constant uchar *palette [[buffer(0)]],
    constant FhedtFractionalParams &p [[buffer(2)]],
    uint line [[thread_position_in_grid]])
{
    if (line >= R * p.planes) return;
    uint plane = line / R;
    int x = int(line % R);
    uint at = p.plane_offsets[plane], end = p.plane_offsets[plane + 1];
    ushort envelope[R];
    int top = -1;
    do {
        uint label = p.ordered_labels[at++];
        int y = (palette[3u * label + 1u] >> p.shift);
        int dx = x - int((palette[3u * label] >> p.shift));
        int cost = dx * dx;
        while (at < end) {
            uint next = p.ordered_labels[at];
            if ((palette[3u * next + 1u] >> p.shift) != y) break;
            ++at;
            int delta = x - int((palette[3u * next] >> p.shift));
            int distance = delta * delta;
            if (distance < cost) {
                cost = distance;
                label = next;
            }
        }
        int start = 0;
        while (top >= 0) {
            uint previous = envelope[top] & 255u;
            int old_y = (palette[3u * previous + 1u] >> p.shift);
            int old_dx = x - int((palette[3u * previous] >> p.shift));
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
            seed_y = (palette[3 * label + 1] >> p.shift);
            int dx = x - int((palette[3 * label] >> p.shift));
            cost_x = dx * dx;
        }
        int dy = y - seed_y;
        output[y * R] = grid_value(cost_x + dy * dy, label);
    }
}

/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_z(device Grid *workspace [[buffer(3)]],
    constant FhedtFractionalParams &p [[buffer(2)]],
    uint line [[thread_position_in_grid]])
{
    ushort envelope[R];
    int k, q, i, old, z, old_z, numerator, denominator, start, end;
    int label, next_start;
    uint at;
    Grid source;
    device uchar *output = (device uchar *)(workspace + FH_TABLE_WORD);

    if (line >= R * R) return;
    k = -1;
    for (q = 0; q < int(p.planes); ++q) {
        source = workspace[line + uint(q) * R * R];
        z = p.plane_to_z[q];
        start = 0;
        while (k >= 0) {
            old = int(envelope[k] & 255u);
            old_z = p.plane_to_z[old];
            numerator = grid_cost(source) + z * z
                - grid_cost(workspace[line + uint(old) * R * R]) - old_z * old_z;
            denominator = 2 * (z - old_z);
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
    /* Load a new site when its interval begins. Keeping the same Z
     * iteration across lanes preserves coalesced output writes. */
    k = -1;
    next_start = 0;
    label = 0;
    for (i = 0; i < R; ++i) {
        if (i == next_start) {
            ++k;
            next_start = k < end ? int(envelope[k + 1] >> 8u) : R;
            old = int(envelope[k] & 255u);
            source = workspace[line + uint(old) * R * R];
            label = grid_label(source);
        }
        at = line + uint(i) * R * R;
        output[at] = uchar(label);
    }
}

#else
#define FH_HEADS (R*p.planes)
#define FH_HEAD_WORDS (FH_HEADS+256)
#define FH_CELLS (R*R*R)
#define FH_ACTIVE (R*R*p.planes)
#define FH_FIRST (PACK_FLAGS ? max(uint(FH_CELLS/2), FH_ACTIVE) : FH_ACTIVE)
#define FH_TABLE_WORD (FH_HEAD_WORDS+FH_FIRST+FH_ACTIVE)

/* The occupied Z planes are ordered by their actual grid coordinates. */
/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_clear(device uint *heads [[buffer(3)]],
                       constant FhedtFractionalParams &p [[buffer(2)]],
                       uint i [[thread_position_in_grid]])
{
    if (i < FH_HEADS) heads[i] = UINT_MAX;
}

/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_seed(device atomic_uint *heads [[buffer(3)]],
                      constant uchar *palette [[buffer(0)]],
                      constant uint &count [[buffer(1)]],
                      constant FhedtFractionalParams &p [[buffer(2)]],
                      uint i [[thread_position_in_grid]])
{
    uint y, z, previous;

    if (i >= count) return;
    y = palette[3 * i + 1] >> p.shift;
    z = p.z_to_plane[palette[3 * i + 2] >> p.shift];
    previous = atomic_exchange_explicit(heads + y + z * R, i,
        memory_order_relaxed);
    atomic_store_explicit(heads + FH_HEADS + i, previous,
        memory_order_relaxed);
}

/* A seed's X cost is zero, so scan only that column's palette entries.
 * Threads write consecutive X cells. Explicit tie rules make the result
 * independent of list order: earlier X, then last colliding label. */
/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_x(device uint *heads [[buffer(3)]],
                     constant uchar *palette [[buffer(0)]],
                     constant FhedtFractionalParams &p [[buffer(2)]],
                     uint at [[thread_position_in_grid]])
{
    device Grid *output;
    uint candidate;
    int x, seed, best_x, best, distance, minimum;

    if (at >= FH_ACTIVE) return;
    output = (device Grid *)(heads+FH_HEAD_WORDS);
    x = int(at % R);
    candidate = heads[at / R];
    minimum = 1 << 28;
    best_x = R;
    best = -1;
    while (candidate != UINT_MAX) {
        seed = palette[3 * candidate] >> p.shift;
        distance = (x - seed) * (x - seed);
        if (distance < minimum || (distance == minimum &&
                (seed < best_x ||
                 (seed == best_x && int(candidate) > best)))) {
            minimum = distance;
            best_x = seed;
            best = int(candidate);
        }
        candidate = heads[FH_HEADS + candidate];
    }
    output[at] = grid_value(minimum, best);
}

static void fhedt_edt(device const Grid *input, device Grid *output,
    device Table *table, constant FhedtFractionalParams &p,
    uint axis, uint line)
{
    ushort envelope[R];
    int k, q, i, old, z, old_z, numerator, denominator, start, end, at;
    uint base, stride;
    Grid source;
    int cost, source_cost, label, next_start;
    device ushort *compact;

    if (line >= (axis == 2 ? uint(R * R) : FH_HEADS)) return;
    base = axis == 1 ? line % R + (line / R) * R * R : line;
    stride = axis == 1 ? R : R * R;
    k = -1;
    for (q = 0; q < (axis == 2 ? int(p.planes) : R); ++q) {
        source = input[base + uint(q) * stride];
        if (grid_label(source) < 0) continue;
        z = axis == 2 ? p.plane_to_z[q] : q;
        start = 0;
        while (k >= 0) {
            old = int(envelope[k] & 255u);
            old_z = axis == 2 ? p.plane_to_z[old] : old;
            numerator = grid_cost(source) + z * z
                - grid_cost(input[base + uint(old) * stride]) - old_z * old_z;
            denominator = 2 * (z - old_z);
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
    /* Load a new site only when the preceding interval ends. Lanes still
     * write one cell at a time to keep Z writes coalesced. */
    k = -1;
    next_start = 0;
    for (i = 0; i < R; ++i) {
        if (i == next_start) {
            ++k;
            next_start = k < end ? int(envelope[k + 1] >> 8u) : R;
            old = int(envelope[k] & 255u);
            source = input[base + uint(old) * stride];
            old_z = axis == 2 ? p.plane_to_z[old] : old;
            source_cost = grid_cost(source);
            label = grid_label(source);
        }
        at = int(base + uint(i) * stride);
        cost = source_cost + (i - old_z) * (i - old_z);
        if (axis == 2) {
#if PACK_FLAGS
            /* Boundary packing consumes labels and the zero-distance bit. */
            compact = (device ushort *)output;
            compact[at] = ushort(label | (uint(cost == 0) << 9));
#else
            table[at] = uchar(label);
#endif
        } else {
            output[at] = grid_value(cost, label);
        }
    }
}

#if PACK_FLAGS
/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_pack(device uint *workspace [[buffer(3)]],
                      constant FhedtFractionalParams &p [[buffer(2)]],
                      uint at [[thread_position_in_grid]])
{
    device const ushort *grid;
    device ushort *table;
    uint x, y, z, boundary;
    int label;

    if (at >= R * R * R) return;
    grid = (device const ushort *)(workspace+FH_HEAD_WORDS);
    table = (device ushort *)(workspace+FH_TABLE_WORD);
    x = at % R;
    y = (at / R) % R;
    z = at / (R * R);
    label = grid[at] & 255;
    boundary = (x > 0 && (grid[at - 1] & 255) != label)
        || (x + 1 < R && (grid[at + 1] & 255) != label)
        || (y > 0 && (grid[at - R] & 255) != label)
        || (y + 1 < R && (grid[at + R] & 255) != label)
        || (z > 0 && (grid[at - R * R] & 255) != label)
        || (z + 1 < R && (grid[at + R * R] & 255) != label);
    /* Retain the zero-distance bit; the fractional query also verifies
     * coincidence with the grid seed before using this shortcut. */
    table[at] = ushort(label | (boundary << 8)
        | (grid[at] & 512));
}

#endif

/* The axis passes read and write disjoint regions in one leased allocation.
 * Encoder boundaries provide visibility between construction passes. */
/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_y(device uint *w [[buffer(3)]],
    constant FhedtFractionalParams &p [[buffer(2)]],
    uint line [[thread_position_in_grid]])
{
    fhedt_edt(w+FH_HEAD_WORDS, w+FH_HEAD_WORDS+FH_FIRST,
        (device Table *)(w+FH_TABLE_WORD), p, 1, line);
}
/* Accel: LOOKUP-FHEDT metal */
kernel void fhedt_z(device uint *w [[buffer(3)]],
    constant FhedtFractionalParams &p [[buffer(2)]],
    uint line [[thread_position_in_grid]])
{
    fhedt_edt(w+FH_HEAD_WORDS+FH_FIRST, w+FH_HEAD_WORDS,
        (device Table *)(w+FH_TABLE_WORD), p, 2, line);
}

#endif

static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint count, constant uchar *configuration,
    device const uchar *workspace)
{
    constant FhedtFractionalParams &p =
        *(constant FhedtFractionalParams *)configuration;
    device const Table *table;
    uint3 cell, corner;
    uint at, word, best, candidate, x, y, z;
    int3 color;
    float3 gap;
    float distance, minimum;

    (void)count;
    cell = uint3(query) >> p.shift;
    at = cell.x + cell.y*R + cell.z*R*R;
    table = (device const Table *)(workspace + FH_TABLE_WORD * 4);
    word = table[at];
    best = word & 255u;
#if !REFINE
    return best;
#elif PACK_FLAGS
    /* A zero-cost grid point cannot certify the fractional space around it.
     * Apply the shortcut only when the actual query is that seed point. */
    if (!(word & 256u) || (p.dist2 && (word & 512u) &&
            all(query == float3(cell << p.shift)))) return best;
#else
    /* At R256 a dense pass just to pack boundary flags dominates small
     * palettes. Compute the same six-neighbor predicate from byte labels. */
    if (p.dist2 && all(query == float3(cell)) &&
            all(cell == uint3(palette[3 * best], palette[3 * best + 1],
                palette[3 * best + 2]))) return best;
    if (!((cell.x > 0 && table[at - 1] != best)
        || (cell.x + 1 < R && table[at + 1] != best)
        || (cell.y > 0 && table[at - R] != best)
        || (cell.y + 1 < R && table[at + R] != best)
        || (cell.z > 0 && table[at - R * R] != best)
        || (cell.z + 1 < R && table[at + R * R] != best))) return best;
#endif
    minimum = INFINITY;
    for (z = 0; z < 2; ++z) {
        for (y = 0; y < 2; ++y) {
            for (x = 0; x < 2; ++x) {
                corner = min(cell+uint3(x,y,z), uint3(R-1));
                at = corner.x + corner.y*R + corner.z*R*R;
                candidate = table[at] & 255u;
                color = int3(palette[3*candidate], palette[3*candidate+1],
                    palette[3*candidate+2]);
                color = (color >> p.shift) << p.shift;
                gap = query-float3(color);
                distance = dot(gap, gap);
                /* Keep the original corner traversal's tie order. */
                if (distance < minimum) {
                    minimum = distance; best = candidate;
                }
            }
        }
    }
    return best;
}
static uint lookup_rgb8(uchar3 query, constant uchar *palette, uint count,
    constant uchar *configuration, device const uchar *workspace)
{
    return lookup_rgb8_fractional(float3(query), palette, count,
        configuration, workspace);
}
