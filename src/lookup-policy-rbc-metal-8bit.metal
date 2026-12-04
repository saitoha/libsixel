#include <metal_stdlib>
using namespace metal;

#define SIXEL_BYTE_OPAQUE_LOOKUP 1
// The private uint32 workspace contains 16 member rows of 256 entries,
// 256 palette words, 16 counts, 16 minima, 16 maxima, then 32^3 seeds and
// 32^3 masks. Its 69,936 words are reserved by this policy alone.
static uint rbc_pack(constant uchar *p, uint i)
{
    return uint(p[3*i]) | (uint(p[3*i+1]) << 8)
        | (uint(p[3*i+2]) << 16) | (i << 24);
}
static int3 rbc_rgb(uint value)
{
    return int3(value & 255u, (value >> 8) & 255u,
        (value >> 16) & 255u);
}
static uint rbc_distance(int3 a, int3 b)
{
    int3 d;
    d = a - b;
    return uint(d.x*d.x + d.y*d.y + d.z*d.z);
}
/* Accel: LOOKUP-RBC metal */
kernel void rbc_build_clusters(constant uchar *p [[buffer(0)]],
    constant uint& count [[buffer(1)]], device uint *table [[buffer(3)]],
    uint lane [[thread_index_in_threadgroup]])
{
    threadgroup uchar owners[256];
    uint groups, j, pivot, score, best, owner, i, members, value, cluster;
    int3 low, high, color;

    groups = min(count, 16u);
    if (lane < count) {
        value = rbc_pack(p, lane);
        table[4096u + lane] = value;
        color = rbc_rgb(value);
        best = 0xffffffffu;
        owner = 0u;
        for (j = 0u; j < groups; ++j) {
            pivot = j * count / groups;
            score = rbc_distance(color, rbc_rgb(rbc_pack(p, pivot)));
            if (score < best) {
                best = score;
                owner = j;
            }
        }
        owners[lane] = uchar(owner);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lane >= groups) return;
    cluster = lane;
    low = int3(255); high = int3(0);
    members = 0; value = 0;
    for (i = 0; i < count; ++i) {
        if (owners[i] != cluster) continue;
        value = rbc_pack(p, i);
        color = rbc_rgb(value);
        table[cluster*256u + members++] = value;
        low = min(low, color); high = max(high, color);
    }
    table[4352u+cluster] = members;
    table[4368u+cluster] = uint(low.x) | (uint(low.y)<<8)
        | (uint(low.z)<<16);
    table[4384u+cluster] = uint(high.x) | (uint(high.y)<<8)
        | (uint(high.z)<<16);
    // Four-wide reads repeat the last valid member at a short tail.
    for (i = members; i < ((members+3u)&~3u); ++i)
        table[cluster*256u+i] = value;
}

/* Accel: LOOKUP-RBC metal */
kernel void rbc_seed(constant uchar *palette [[buffer(0)]],
    constant uint& ncolors [[buffer(1)]],
    constant uint& fractional [[buffer(2)]],
    device uint *table [[buffer(3)]],
    uint cell [[thread_position_in_grid]])
{
    int3 q, c, d;
    uint best, minimum, next, distance, i, j, mask, limit, bits, edge;
    uint scale, radius, diameter;
    int3 lo, hi, low, high, corner;
    uint2 candidates;
    uint size;
    bits = 4u;
    edge = 1u << bits;
    if (cell >= edge * edge * edge) return;
    scale = edge * 2u;
    int3 code(cell >> (2u * bits), (cell >> bits) & (edge - 1u),
              cell & (edge - 1u));
    q = (2 * code + 1) * 255;
    // A seed need only be a valid palette color. Rational centers keep
    // construction exact without rounding a cell center to one byte.
    best = 0; minimum = next = 0xffffffffu;
    for (i = 0; i < ncolors; ++i) {
        c = rbc_rgb(rbc_pack(palette,i)) * scale;
        d = q-c;
        distance = uint(d.x*d.x+d.y*d.y+d.z*d.z);
        if (distance < minimum) {
            next = minimum;
            minimum = distance;
            best = i;
        } else {
            next = min(next, distance);
        }
    }
    table[4400u+cell] = rbc_pack(palette,best);
    // Twice the largest center-to-corner distance in scaled RGB.
    diameter = fractional ? 998u : 884u;
    radius = uint(sqrt(float(minimum))) + 1u;
    if (radius * radius >= minimum &&
            next > (radius + diameter) * (radius + diameter) +
                   uint(fractional) * scale * scale) {
        table[37168u + cell] = 0u;
        return;
    }
    int width = 256 / int(edge);
    lo = code * width;
    hi = min(lo + width - 1 + int(fractional), int3(255));
    c = rbc_rgb(rbc_pack(palette,best));
    candidates = uint2(best, 0u);
    size = 1u;
    for (i = 0u; i < ncolors; ++i) {
        if (i == best) continue;
        d = rbc_rgb(rbc_pack(palette, i));
        // Minimize the affine difference over the closed byte cell.
        corner = select(lo, hi, d > c);
        if (rbc_distance(corner, d) >
                rbc_distance(corner, c) + fractional) continue;
        if (size == 8u) {
            size = 0u;
            break;
        }
        candidates[size / 4u] |= i << ((size % 4u) * 8u);
        ++size;
    }
    if (size == 1u) {
        table[37168u + cell] = 0u;
        return;
    }
    if (size != 0u) {
        // Compact lists occupy a separate part of the seed allocation.
        table[8496u + cell] = candidates.x;
        table[12592u + cell] = candidates.y;
        table[37168u + cell] = size << 16u;
        return;
    }
    d = max(abs(lo-c),abs(hi-c));
    limit = uint(d.x*d.x+d.y*d.y+d.z*d.z);
    mask = 0;
    // A whole cluster may be excluded only if its cell-to-box lower bound
    // exceeds the worst seed distance anywhere in the selected integer
    // or continuous RGB cell.
    for (j = 0; j < min(ncolors,16u); ++j) {
        if (table[4352u+j] == 0) continue;
        low = rbc_rgb(table[4368u+j]);
        high = rbc_rgb(table[4384u+j]);
        d = max(max(low-hi,lo-high),int3(0));
        distance = uint(d.x*d.x+d.y*d.y+d.z*d.z);
        if (distance <= limit + fractional) mask |= 1u<<j;
    }
    table[37168u+cell] = mask;
}

static uint lookup_rgb8(uchar3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    device const uint *table;
    uint best, j, members, at, d2, b2, cell, seed, mask, size, id;
    uint2 ids;
    int3 q, d;
    uint4 packed, scores;
    int4 dr, dg, db;
    (void)palette; (void)ncolors; (void)configuration;
    table = (device const uint *)workspace;
    q = int3(query);
    cell = (uint(query.x >> 4) << 8) | (uint(query.y >> 4) << 4)
        | uint(query.z >> 4);
    // Strict lower-bound pruning retains ties. Encoding the index in the
    // low byte of each score selects the first original palette entry.
    seed = table[4400u+cell];
    mask = table[37168u+cell];
    if (mask == 0u) return seed >> 24u;
    best = (rbc_distance(q,rbc_rgb(seed))<<8) | (seed>>24);
    size = mask >> 16u;
    if (size != 0u) {
        ids = uint2(table[8496u + cell], table[12592u + cell]);
        for (at = 1u; at < size; ++at) {
            id = (ids[at / 4u] >> ((at % 4u) * 8u)) & 255u;
            d2 = rbc_distance(q, rbc_rgb(table[4096u + id]));
            best = min(best, (d2 << 8u) | id);
        }
        return best & 255u;
    }
    while (mask != 0) {
        j = ctz(mask);
        mask &= mask-1u;
        members = table[4352u+j];
        if (members == 0) continue;
        b2 = best >> 8;
        // The cluster box gives an integer lower bound in RGB space.
        d = max(max(rbc_rgb(table[4368u+j])-q,
            q-rbc_rgb(table[4384u+j])), int3(0));
        d2 = uint(d.x*d.x + d.y*d.y + d.z*d.z);
        if (d2 > b2) continue;
        for (at = 0; at < members; at += 4) {
            packed = ((device const uint4 *)table)[j*64u + at/4u];
            dr = int4(packed & 255u) - q.x;
            dg = int4((packed >> 8)&255u) - q.y;
            db = int4((packed >> 16)&255u) - q.z;
            scores = (uint4(dr*dr + dg*dg + db*db)<<8) | (packed>>24);
            best = min(best, min(min(scores.x, scores.y),
                min(scores.z, scores.w)));
        }
    }
    return best & 255u;
}

/* The mask builder covers the continuous cell for fractional plans.
 * Runtime box bounds and member distances retain the unrounded query. */
static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    device const uint *table;
    uint3 code;
    uint cell, seed, best, mask, j, at, index, size;
    uint4 packed, indexes, tied;
    uint2 ids;
    float minimum, distance;
    float3 gap, a, b, c, d;
    float4 dr, dg, db, scores;

    (void)palette; (void)ncolors; (void)configuration;
    table = (device const uint *)workspace;
    code = uint3(query) >> 4;
    cell = (code.x<<8) | (code.y<<4) | code.z;
    seed = table[4400u+cell];
    best = seed>>24;
    mask = table[37168u+cell];
    if (mask == 0u) return best;
    gap = query-float3(rbc_rgb(seed));
    minimum = dot(gap,gap);
    size = mask >> 16u;
    if (size != 0u) {
        ids = uint2(table[8496u + cell], table[12592u + cell]);
        for (at = 1u; at < size; ++at) {
            index = (ids[at / 4u] >> ((at % 4u) * 8u)) & 255u;
            gap = query - float3(rbc_rgb(table[4096u + index]));
            distance = dot(gap, gap);
            if (distance < minimum || (distance == minimum && index < best)) {
                minimum = distance;
                best = index;
            }
        }
        return best;
    }
    while (mask != 0) {
        j = ctz(mask);
        mask &= mask-1u;
        gap = max(max(float3(rbc_rgb(table[4368u+j]))-query,
            query-float3(rbc_rgb(table[4384u+j]))),float3(0));
        // A conservative slack protects pruning near float ties only.
        if (dot(gap,gap) > minimum+1.f) continue;
        for (at = 0; at < table[4352u+j]; at += 4u) {
            packed = ((device const uint4 *)table)[j*64u + at/4u];
            indexes = packed >> 24;
            dr = query.x - float4(packed & 255u);
            dg = query.y - float4((packed >> 8) & 255u);
            db = query.z - float4((packed >> 16) & 255u);
            a = float3(dr.x, dg.x, db.x);
            b = float3(dr.y, dg.y, db.y);
            c = float3(dr.z, dg.z, db.z);
            d = float3(dr.w, dg.w, db.w);
            // Match the scalar fractional distance order and register tie.
            scores = float4(dot(a, a), dot(b, b), dot(c, c), dot(d, d));
            distance = min(min(scores.x, scores.y), min(scores.z, scores.w));
            if (distance <= minimum) {
                tied = select(uint4(256u), indexes, scores == distance);
                index = min(min(tied.x, tied.y), min(tied.z, tied.w));
                best = distance == minimum ? min(index, best) : index;
                minimum = distance;
            }
        }
    }
    return best;
}

struct RbcByteApply {
    uint count, input_tail, index_tail;
};

/* Accel: LOOKUP-RBC metal */
kernel void rbc_apply_plain(
    device const uchar *workspace [[buffer(3)]],
    constant RbcByteApply &p [[buffer(4)]],
    device const packed_uchar3 *source [[buffer(5)]],
    device const packed_uchar3 *tail [[buffer(6)]],
    device uchar *indexes [[buffer(7)]],
    device uchar *index_tail [[buffer(8)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    uchar3 q = gid < p.input_tail ? uchar3(source[gid])
        : uchar3(tail[gid - p.input_tail]);
    uchar index = uchar(lookup_rgb8(q, nullptr, 0u, nullptr, workspace));
    if (gid < p.index_tail) indexes[gid] = index;
    else index_tail[gid - p.index_tail] = index;
}
