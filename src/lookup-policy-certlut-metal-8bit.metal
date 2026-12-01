#include <metal_stdlib>
using namespace metal;
#ifndef CERTLUT_METAL_AXIS_BITS
#define CERTLUT_METAL_AXIS_BITS 4
#endif
enum {
    certlut_bits = CERTLUT_METAL_AXIS_BITS,
    certlut_edge = 1 << certlut_bits,
    certlut_cell_width = 256 / certlut_edge,
    certlut_cells = certlut_edge * certlut_edge * certlut_edge,
    certlut_palette_words = 256,
    certlut_capacity = 64,
    certlut_counts = certlut_palette_words
        + certlut_cells*certlut_capacity
};
static uint certlut_cell(uint3 code)
{
    uint3 cell = code / uint(certlut_cell_width);
    return (cell.x << (2 * certlut_bits)) |
        (cell.y << certlut_bits) | cell.z;
}
static int3 certlut_rgb(uint value)
{
    return int3(value&255u, (value>>8)&255u, (value>>16)&255u);
}
static uint certlut_distance2(int3 a, int3 b)
{
    int3 d;
    d = a-b;
    return uint(d.x*d.x+d.y*d.y+d.z*d.z);
}
/* Accel: LOOKUP-CERTLUT metal */
kernel void certlut_pack(constant uchar *palette [[buffer(0)]],
    constant uint& count [[buffer(1)]],
    device uint *table [[buffer(3)]],
    uint at [[thread_position_in_grid]])
{
    uint i;
    if (at >= certlut_palette_words) return;
    // Repeating the last valid entry makes the final vector load safe.
    i = min(at, count-1u);
    table[at] = uint(palette[3*i]) | (uint(palette[3*i+1])<<8)
        | (uint(palette[3*i+2])<<16) | (i<<24);
}
static uint certlut_nearest(int3 query, uint count,
    device const uint *table)
{
    uint i;
    uint4 packed, scores, best;
    int4 dr, dg, db;
    best = uint4(0xffffffffu);
    for (i = 0; i < (count+3u)/4u; ++i) {
        packed = ((device const uint4 *)table)[i];
        dr = int4(packed&255u)-query.x;
        dg = int4((packed>>8)&255u)-query.y;
        db = int4((packed>>16)&255u)-query.z;
        scores = (uint4(dr*dr+dg*dg+db*db)<<8) | (packed>>24);
        best = min(best, scores);
    }
    // Reduce independent lanes once. The packed index still breaks ties.
    return min(min(best.x, best.y), min(best.z, best.w)) & 255u;
}
// Retain every color that can beat or tie the center winner in the cell.
// Squared-distance differences are affine, so their exact box minimum
// is attained at a corner chosen independently on each axis.
/* Accel: LOOKUP-CERTLUT metal */
kernel void certlut_build(constant uchar *palette [[buffer(0)]],
    constant uint& count [[buffer(1)]],
    constant uint& fractional [[buffer(2)]],
    device uint *table [[buffer(3)]],
    uint cell [[thread_position_in_grid]])
{
    int3 low, high, a, b, corner;
    int margin;
    uint best, i, kept, last, row;
    (void)palette;
    if (cell >= certlut_cells) return;
    low = int3(cell >> (2 * certlut_bits),
        (cell >> certlut_bits) & (certlut_edge - 1),
        cell & (certlut_edge - 1)) * int(certlut_cell_width);
    // Fractional cells include the interval above the last integer.
    // Closing the upper face is conservative; the last cell stops at 255.
    high = min(low + int(certlut_cell_width) - 1 + int(fractional), int3(255));
    best = certlut_nearest(low + certlut_cell_width / 2, count, table);
    a = certlut_rgb(table[best]);
    row = certlut_palette_words+cell*certlut_capacity;
    kept = 0;
    last = table[best];
    for (i = 0; i < count; ++i) {
        b = certlut_rgb(table[i]);
        corner = select(high,low,a>=b);
        // Each squared RGB distance fits in 18 bits. Its signed
        // difference remains exact in int32 throughout the byte domain.
        margin = int(certlut_distance2(corner,b))
            - int(certlut_distance2(corner,a));
        if (i != best && (margin > 0 || (margin == 0 && i > best)))
            continue;
        if (kept < certlut_capacity) table[row+kept] = table[i];
        last = table[i];
        ++kept;
    }
    // Overflow never truncates candidates: zero requests a full scan.
    if (kept > certlut_capacity) {
        table[certlut_counts+cell] = 0;
        return;
    }
    table[certlut_counts+cell] = kept;
    for (i = kept; i < ((kept+3u)&~3u); ++i) table[row+i] = last;
}
static uint lookup_rgb8(uchar3 query, constant uchar *palette,
    uint count, constant uchar *configuration,
    device const uchar *workspace)
{
    device const uint *table;
    uint cell, kept, row;
    (void)palette;
    (void)configuration;
    table = (device const uint *)workspace;
    cell = certlut_cell(uint3(query));
    kept = table[certlut_counts+cell];
    if (kept == 0) return certlut_nearest(int3(query),count,table);
    row = certlut_palette_words+cell*certlut_capacity;
    if (kept == 1) return table[row]>>24;
    return certlut_nearest(int3(query),kept,table+row);
}

/* Palette packing is exact. Keep fractional coordinates in distance tests;
 * a packed integer score would discard the information diffusion needs. */
static uint certlut_fractional(float3 query, uint count,
    device const uint *table)
{
    uint i, packed, best, index;
    float minimum, distance;
    float3 gap;

    if (count <= 4U) {
        // The builder pads a row to four entries with its last color.
        uint4 row = *((device const uint4 *)table);
        float3 a = query - float3(certlut_rgb(row.x));
        float3 b = query - float3(certlut_rgb(row.y));
        float3 c = query - float3(certlut_rgb(row.z));
        float3 d = query - float3(certlut_rgb(row.w));
        float4 distance = float4(dot(a, a), dot(b, b), dot(c, c), dot(d, d));
        float closest = min(min(distance.x, distance.y),
                            min(distance.z, distance.w));
        uint4 tied = select(uint4(255U), row >> 24U, distance == closest);
        return min(min(tied.x, tied.y), min(tied.z, tied.w));
    }

    best = 0;
    minimum = INFINITY;
    for (i = 0; i < count; ++i) {
        packed = table[i];
        index = packed >> 24;
        gap = query-float3(packed&255u, (packed>>8)&255u,
            (packed>>16)&255u);
        distance = dot(gap, gap);
        if (distance < minimum || (distance == minimum && index < best)) {
            minimum = distance;
            best = index;
        }
    }
    return best;
}
static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint count, constant uchar *configuration,
    device const uchar *workspace)
{
    device const uint *table;
    uint cell, kept, row;

    (void)palette; (void)configuration;
    table = (device const uint *)workspace;
    cell = certlut_cell(uint3(query));
    kept = table[certlut_counts+cell];
    if (kept == 0) return certlut_fractional(query,count,table);
    row = certlut_palette_words+cell*certlut_capacity;
    if (kept == 1) return table[row]>>24;
    return certlut_fractional(query,kept,table+row);
}
