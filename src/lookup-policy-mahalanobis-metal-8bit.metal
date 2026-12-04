#include <metal_stdlib>
using namespace metal;

#define SIXEL_BYTE_OPAQUE_LOOKUP 1

#if defined(MAHAL_BYTE_DENSE_FRACTIONAL)
enum { mahal_byte_bits = 5 };
#else
enum { mahal_byte_bits = 4 };
#endif
enum {
    mahal_byte_edge = 1 << mahal_byte_bits,
    mahal_byte_mask = mahal_byte_edge - 1,
    mahal_byte_cells = 1 << (3 * mahal_byte_bits)
};

struct MahalByteCell {
    uint seed_and_count;
    uint words[8];
};

struct MahalByteTable {
    uint palette[256];
    MahalByteCell cells[mahal_byte_cells];
};

static uint mahal_byte_pack(constant uchar *palette, uint index)
{
    return uint(palette[3u * index]) | (uint(palette[3u * index + 1u]) << 8u)
        | (uint(palette[3u * index + 2u]) << 16u);
}

static int3 mahal_byte_rgb(uint color)
{
    return int3(color & 255u, (color >> 8u) & 255u, color >> 16u);
}

static uint mahal_byte_score(int3 d)
{
    return uint(d.x * d.x + d.y * d.y + d.z * d.z);
}

/* Accel: LOOKUP-MAHALANOBIS metal */
kernel void mahalanobis_build(constant uchar *palette [[buffer(0)]],
    constant uint &colors [[buffer(1)]],
    constant uint &fractional [[buffer(2)]],
    device MahalByteTable &table [[buffer(3)]],
    uint cell [[thread_position_in_grid]])
{
    if (cell < colors) table.palette[cell] = mahal_byte_pack(palette, cell);
    int3 code(cell >> (2 * mahal_byte_bits),
              (cell >> mahal_byte_bits) & mahal_byte_mask,
              cell & mahal_byte_mask);
    int width = 256 / mahal_byte_edge;
    int3 low = code * width;
    int3 high = min(low + width - 1 + int(fractional), int3(255));
    int3 center2 = low + high;
    uint best = 0xffffffffu;
    uint seed = 0u;
    for (uint i = 0u; i < colors; ++i) {
        int3 color = mahal_byte_rgb(mahal_byte_pack(palette, i));
        uint score = mahal_byte_score(center2 - 2 * color);
        if (score < best) {
            best = score;
            seed = i;
        }
    }
    int3 pivot = mahal_byte_rgb(mahal_byte_pack(palette, seed));
    uint mask[8] = {};
    uint2 packed(0u);
    uint count = 0u;
    for (uint i = 0u; i < colors; ++i) {
        if (i == seed) continue;
        int3 color = mahal_byte_rgb(mahal_byte_pack(palette, i));
        int3 corner = select(low, high, color > pivot);
        // Equality stays eligible so scoring can preserve the register tie.
        if (mahal_byte_score(corner - color) >
                mahal_byte_score(corner - pivot) + fractional) continue;
        mask[i >> 5u] |= 1u << (i & 31u);
        if (count < 8u) packed[count >> 2u] |= i << ((count & 3u) * 8u);
        ++count;
    }
    table.cells[cell].seed_and_count = seed | (count << 8u);
    if (count <= 8u) {
        table.cells[cell].words[0] = packed.x;
        table.cells[cell].words[1] = packed.y;
    } else {
        for (uint i = 0u; i < 8u; ++i) table.cells[cell].words[i] = mask[i];
    }
}

static uint mahal_byte_key(int3 q, device const MahalByteTable &table, uint i)
{
    return (mahal_byte_score(q - mahal_byte_rgb(table.palette[i])) << 8u) | i;
}

static uint lookup_rgb8(uchar3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    (void)palette; (void)ncolors; (void)configuration;
    device const MahalByteTable &table =
        *(device const MahalByteTable *)workspace;
    uint3 code = uint3(query) >> (8 - mahal_byte_bits);
    device const MahalByteCell &cell =
        table.cells[(code.x << (2 * mahal_byte_bits)) |
                    (code.y << mahal_byte_bits) | code.z];
    uint seed = cell.seed_and_count & 255u;
    uint count = cell.seed_and_count >> 8u;
    if (count == 0u) return seed;
    int3 q = int3(query);
    uint best = mahal_byte_key(q, table, seed);
    if (count <= 8u) {
        for (uint i = 0u; i < count; ++i) {
            uint index = (cell.words[i >> 2u] >> ((i & 3u) * 8u)) & 255u;
            best = min(best, mahal_byte_key(q, table, index));
        }
    } else {
        for (uint word = 0u; word < 8u; ++word) {
            uint mask = cell.words[word];
            while (mask != 0u) {
                uint index = word * 32u + ctz(mask);
                best = min(best, mahal_byte_key(q, table, index));
                mask &= mask - 1u;
            }
        }
    }
    return best & 255u;
}

struct MahalByteApply {
    uint count, input_tail, index_tail;
};

/* Accel: LOOKUP-MAHALANOBIS metal */
kernel void mahalanobis_apply_plain(
    device const uchar *workspace [[buffer(3)]],
    constant MahalByteApply &p [[buffer(4)]],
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

static void mahal_fractional_consider(float3 q, device const MahalByteTable &t,
    uint i, thread float &best, thread uint &winner)
{
    float3 gap = q - float3(mahal_byte_rgb(t.palette[i]));
    float distance = dot(gap, gap);
    if (distance < best || (distance == best && i < winner)) {
        best = distance;
        winner = i;
    }
}

/* Fractional cells preserve the unrounded query and the original FP32
 * score order. Integer corner bounds reserve slack for that arithmetic. */
static uint lookup_rgb8_fractional(float3 q, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    (void)palette; (void)configuration;
    device const MahalByteTable &table =
        *(device const MahalByteTable *)workspace;
    uint3 code = uint3(q) >> (8 - mahal_byte_bits);
    device const MahalByteCell &cell =
        table.cells[(code.x << (2 * mahal_byte_bits)) |
                    (code.y << mahal_byte_bits) | code.z];
    uint winner = cell.seed_and_count & 255u;
    uint count = cell.seed_and_count >> 8u;
    if (count == 0u) return winner;
    float3 gap = q - float3(mahal_byte_rgb(table.palette[winner]));
    float best = dot(gap, gap);
    if (count <= 8u) {
        for (uint i = 0u; i < count; ++i) {
            uint index = (cell.words[i >> 2u] >> ((i & 3u) * 8u)) & 255u;
            mahal_fractional_consider(q, table, index, best, winner);
        }
    } else {
        for (uint word = 0u; word < (ncolors + 31u) / 32u; ++word) {
            uint mask = cell.words[word];
            while (mask != 0u) {
                uint index = word * 32u + ctz(mask);
                mahal_fractional_consider(q, table, index, best, winner);
                mask &= mask - 1u;
            }
        }
    }
    return winner;
}
