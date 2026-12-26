/* SPDX-License-Identifier: MIT */
/* Byte-aware 6delta (byte_weight, W) on the GPU. The rule matches the CPU
 * component: distance(query, color) + W * scale * bytes(color), where the
 * retained color costs nothing and the residual of the winner diffuses.
 *
 * Kept residuals must add up until one pixel pays for all of them, which
 * the phased solver cannot do: it moves an error a few pixels per frame.
 * Here one thread owns a segment of a six-row SIXEL band and visits it in
 * diffusion order. It walks down one column and up the next, so a residual
 * first reaches pixels that share its SIXEL cell, where paint is cheapest.
 *
 * This source is appended to the injected lookup program at preparation. */
struct Lso2CostParams {
    uint width, height, ncolors, keycolor;
    uint delta, diffuse_kept, weight, opaque;
    uint source_split, retained_stride, retained_x, retained_y;
    uint segments;
};

/* The host defines LSO2_COST_SEGMENT, the columns one thread owns. */
#define LSO2_COST_WARMUP 16
#define LSO2_COST_RECENT 8u
/* Estimated bytes per painted pixel, as in dither-policy-lso2-cpu-8bit.c.
 * Only SIDE differs: this scan reaches the next column of a color before
 * any other row can break the run, so one more SIXEL cell is enough. */
#define LSO2_COST_CELL 0.3f
#define LSO2_COST_SIDE 1.0f
#define LSO2_COST_NEAR 3.0f
#define LSO2_COST_NEW 5.0f
#define LSO2_COST_REACH 6
#define LSO2_COST_BLOCK 8

static uint lso2_cost_color_code(constant uchar *palette, uint index)
{
    return uint(palette[3u * index]) |
           (uint(palette[3u * index + 1u]) << 8u) |
           (uint(palette[3u * index + 2u]) << 16u) | (index << 24u);
}

static float3 lso2_cost_code_color(uint code)
{
    return float3(code & 255u, (code >> 8u) & 255u, (code >> 16u) & 255u);
}

static uchar3 lso2_cost_source(device const uchar *source,
    device const uchar *tail, uint i, constant Lso2CostParams &p)
{
    return i < p.source_split
        ? uchar3(((device const packed_uchar3 *)source)[i])
        : uchar3(((device const packed_uchar3 *)tail)[i - p.source_split]);
}

/* Texture hides quantization error, so W grows with local variance:
 * 1 + variance / 25, up to 24, over one 8x6 block of the target. */
static float lso2_cost_scale(device const uchar *source,
    device const uchar *tail, int x, uint top, int rows,
    constant Lso2CostParams &p)
{
    int left = x - x % LSO2_COST_BLOCK;
    int right = min(left + LSO2_COST_BLOCK, int(p.width));
    uint sum = 0u, squares = 0u;
    uint count = uint(rows * (right - left));
    for (int row = 0; row < rows; ++row) {
        for (int column = left; column < right; ++column) {
            uint value = lso2_cost_source(source, tail,
                (top + uint(row)) * p.width + uint(column), p).y;
            sum += value;
            squares += value * value;
        }
    }
    uint variance = (count * squares - sum * sum) / (count * count);
    return min(1.f + float(variance) / 25.f, 24.f);
}

/* Accel: DITHER-LSO2 metal */
kernel void lso2_gpu_cost(device const uchar *source [[buffer(0)]],
    device const uchar *tail [[buffer(19)]],
    constant uchar *palette [[buffer(1)]],
    constant Lso2CostParams &p [[buffer(4)]],
    constant float *weights [[buffer(7)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *retained [[buffer(9)]],
    device const uchar *valid [[buffer(10)]],
    device uchar *result [[buffer(11)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    device uchar *skip [[buffer(15)]],
    uint lane [[thread_position_in_grid]])
{
    /* Residuals for this column and two later ones. */
    float3 carry[3][6];
    uint colors[LSO2_COST_RECENT];
    int columns[LSO2_COST_RECENT];
    uint band = lane / p.segments, top = band * 6u;
    int rows = min(6, int(p.height - top));
    /* Stagger the segments, so no joint repeats in the band below. */
    int begin = int(lane % p.segments) * LSO2_COST_SEGMENT -
        int(band * 5u % (LSO2_COST_SEGMENT / 8u)) *
        LSO2_COST_BLOCK;
    int end = min(begin + LSO2_COST_SEGMENT, int(p.width));
    begin = max(begin, 0);
    if (begin >= end) return;

    for (uint i = 0u; i < 3u; ++i)
        for (uint j = 0u; j < 6u; ++j) carry[i][j] = float3(0.f);
    for (uint i = 0u; i < LSO2_COST_RECENT; ++i) {
        colors[i] = 0u;
        columns[i] = -1024;
    }
    float unit = 0.f;
    /* The columns before a segment only develop its first residuals. */
    for (int x = max(begin - LSO2_COST_WARMUP, 0); x < end; ++x) {
        uint now = uint(x) % 3u, next = uint(x + 1) % 3u;
        uint after = uint(x + 2) % 3u;
        int step = (x & 1) != 0 ? -1 : 1;
        if (x % LSO2_COST_BLOCK == 0) {
            unit = float(p.weight) *
                lso2_cost_scale(source, tail, x, top, rows, p);
        }
        for (int n = 0; n < rows; ++n) {
            int row = step > 0 ? n : rows - 1 - n;
            uint i = (top + uint(row)) * p.width + uint(x);
            if (!p.opaque && transparent[i] != 0) {
                if (x >= begin) {
                    result[i] = uchar(p.keycolor);
                    skip[i] = 1;
                }
                continue;
            }
            float3 query = clamp(float3(lso2_cost_source(source, tail, i, p))
                + carry[now][row], 0.f, 255.f);
            float3 shown = float3(0.f), gap;
            float best = INFINITY, distance;
            uint r = (top + uint(row) + p.retained_y) * p.retained_stride
                + uint(x) + p.retained_x;
            bool keep = p.delta != 0u && valid[r] != 0;
            if (keep) {
                shown = float3(((device const packed_uchar3 *)retained)[r]);
                gap = query - shown;
                best = dot(gap, gap);
            }
            bool exact = keep && all(abs(query - shown) < .5f);
            uint code = 0u, slot = LSO2_COST_RECENT;
            if (best > unit * LSO2_COST_CELL) {
                /* Colors already painted nearby in this band. */
                for (uint k = 0u; k < LSO2_COST_RECENT; ++k) {
                    int age = x - columns[k];
                    if (age > LSO2_COST_REACH) continue;
                    gap = query - lso2_cost_code_color(colors[k]);
                    distance = dot(gap, gap) + unit * (age == 0
                        ? LSO2_COST_CELL : age == 1
                        ? LSO2_COST_SIDE : LSO2_COST_NEAR);
                    if (distance < best) {
                        best = distance;
                        code = colors[k];
                        slot = k;
                        keep = false;
                    }
                }
                if (best > unit * LSO2_COST_NEW) {
                    uint index = lookup_rgb8_fractional(query, palette,
                        p.ncolors, configuration, workspace);
                    if (index >= p.ncolors) {
                        atomic_store_explicit(invalid, 1u,
                                              memory_order_relaxed);
                        return;
                    }
                    uint fresh = lso2_cost_color_code(palette, index);
                    gap = query - lso2_cost_code_color(fresh);
                    distance = dot(gap, gap) + unit * LSO2_COST_NEW;
                    if (distance < best) {
                        code = fresh;
                        keep = false;
                        /* Reuse its slot, or replace the oldest color. */
                        slot = 0u;
                        for (uint k = 0u; k < LSO2_COST_RECENT; ++k) {
                            if (colors[k] == fresh && columns[k] >= 0) {
                                slot = k;
                                break;
                            }
                            if (columns[k] < columns[slot]) slot = k;
                        }
                    }
                }
            }
            if (!keep) {
                shown = lso2_cost_code_color(code);
                colors[slot] = code;
                columns[slot] = x;
            }
            if (x >= begin) {
                result[i] = uchar(keep ? p.keycolor : code >> 24u);
                skip[i] = uchar(!keep ? 0 : exact ? 1 : 3);
            }
            if (keep && p.diffuse_kept == 0u) continue;
            /* Transposed LSO2 taps. The band edge folds them inward, so
             * every band conserves its own mean color. */
            float3 error = query - shown;
            uint3 level = min(uint3(abs(error) + .5f), uint3(255u));
            float3 share[6];
            for (uint tap = 0u; tap < 6u; ++tap) {
                uint at = tap * 256u;
                share[tap] = error * float3(weights[at + level.x],
                    weights[at + level.y], weights[at + level.z]);
            }
            int ahead = row + step, second = row + 2 * step;
            int behind = clamp(row - step, 0, rows - 1);
            if (ahead >= 0 && ahead < rows) carry[now][ahead] += share[0];
            else carry[next][row] += share[0];
            if (second >= 0 && second < rows) carry[now][second] += share[1];
            else carry[next][clamp(second, 0, rows - 1)] += share[1];
            carry[next][behind] += share[2];
            carry[next][row] += share[3];
            carry[next][clamp(ahead, 0, rows - 1)] += share[4];
            carry[after][row] += share[5];
        }
        for (int row = 0; row < 6; ++row) carry[now][row] = float3(0.f);
    }
}
