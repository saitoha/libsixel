/* SPDX-License-Identifier: MIT */
/* Byte-aware 6delta (byte_weight, W) on the GPU. The rule matches the CPU
 * component: distance(query, color) + W * scale * bytes(color), where the
 * retained color costs nothing and the residual of the winner diffuses.
 * Every error diffusion shares this kernel. The host writes its taps, and
 * only LSO2 looks its coefficients up by the size of the residual.
 *
 * Kept residuals must add up until one pixel pays for all of them, which
 * the phased solver cannot do: it moves an error a few pixels per frame.
 * Here one thread owns a segment of a six-row SIXEL band and visits it in
 * diffusion order. It walks down one column and up the next, so a residual
 * first reaches pixels that share its SIXEL cell, where paint is cheapest.
 *
 * This source is appended to the injected lookup program at preparation. */
struct DitherCostParams {
    uint width, height, ncolors, keycolor;
    uint delta, diffuse_kept, weight, opaque;
    uint source_split, retained_stride, retained_x, retained_y;
    uint segments, gate, clamp_policy;
    float deadzone, clamp_lower, clamp_upper;
    uint perturb_seed, perturb_amp[2];
};

/* The threshold selection of the ordinary finish kernel. */
struct Lso2GpuParams {
    uint width, height, ncolors, step;
    uint tiles_x, keycolor, delta, threshold;
    uint metric, columns, rows, tiled, selected_threshold;
    uint selection[128];
    uint batch_stage;
    uint variable, fused_output, opaque, source_split;
    uint retained_stride, retained_x, retained_y;
};

/* The host defines DITHER_COST_SEGMENT, the columns one thread owns,
 * DITHER_COST_LSO2, DITHER_COST_PERTURB and DITHER_COST_TAPS with the
 * dither_cost_taps and dither_cost_weights tables. */
#define DITHER_COST_WARMUP 16
#define DITHER_COST_RECENT 8u
/* Estimated bytes per painted pixel, as in dither-cost.c.
 * Only SIDE differs: this scan reaches the next column of a color before
 * any other row can break the run, so one more SIXEL cell is enough. */
#define DITHER_COST_CELL 0.3f
#define DITHER_COST_SIDE 1.0f
#define DITHER_COST_NEAR 3.0f
#define DITHER_COST_NEW 5.0f
#define DITHER_COST_REACH 6
#define DITHER_COST_BLOCK 8

static uint dither_cost_color_code(constant uchar *palette, uint index)
{
    return uint(palette[3u * index]) |
           (uint(palette[3u * index + 1u]) << 8u) |
           (uint(palette[3u * index + 2u]) << 16u) | (index << 24u);
}

static float3 dither_cost_code_color(uint code)
{
    return float3(code & 255u, (code >> 8u) & 255u, (code >> 16u) & 255u);
}

static uchar3 dither_cost_source(device const uchar *source,
    device const uchar *tail, uint i, constant DitherCostParams &p)
{
    return i < p.source_split
        ? uchar3(((device const packed_uchar3 *)source)[i])
        : uchar3(((device const packed_uchar3 *)tail)[i - p.source_split]);
}

/* Texture hides quantization error, so W grows with local variance:
 * 1 + variance / 25, up to 24, over one 8x6 block of the target. */
static float dither_cost_scale(device const uchar *source,
    device const uchar *tail, int x, uint top, int rows,
    constant DitherCostParams &p)
{
    int left = x - x % DITHER_COST_BLOCK;
    int right = min(left + DITHER_COST_BLOCK, int(p.width));
    uint sum = 0u, squares = 0u;
    uint count = uint(rows * (right - left));
    for (int row = 0; row < rows; ++row) {
        for (int column = left; column < right; ++column) {
            uint value = dither_cost_source(source, tail,
                (top + uint(row)) * p.width + uint(column), p).y;
            sum += value;
            squares += value * value;
        }
    }
    uint variance = (count * squares - sum * sum) / (count * count);
    return min(1.f + float(variance) / 25.f, 24.f);
}

/* The same limits as the threshold test of the ordinary finish kernel. */
static uint dither_cost_threshold(uint i, float3 delta,
    constant Lso2GpuParams &p, constant uint *levels)
{
    uint x, y, cell, selected, flags, spatial;

    if (p.columns == 0u) return p.threshold;
    x = i % p.width;
    y = i / p.width;
    cell = p.tiled != 0u ? (y & 63u) * 64u + (x & 63u)
        : (((y + 1u) * p.rows - 1u) / p.height) * p.columns
            + ((x + 1u) * p.columns - 1u) / p.width;
    if (p.variable != 0u && (p.tiled == 2u || p.tiled == 3u)) {
        selected = (levels[cell / 4u] >> (8u * (cell % 4u))) & 255u;
        if (selected == 255u) return p.threshold;
        flags = selected & 192u;
        selected &= 63u;
        if (flags != 0u) {
            spatial = (((y + 1u) * 64u - 1u) / p.height) * 64u
                + ((x + 1u) * 64u - 1u) / p.width;
            if ((p.selection[spatial / 32u] & (1u << (spatial % 32u))) != 0u) {
                if ((flags & 128u) != 0u) selected = 8u;
                if ((flags & 64u) != 0u && (p.tiled == 2u ||
                        abs(dot(delta, float3(54.0, 183.0, 19.0))) <= 1024.0))
                    selected = 16u;
            }
        }
        return min(p.threshold, selected);
    }
    if ((p.selection[cell / 32u] & (1u << (cell % 32u))) == 0u)
        return p.threshold;
    selected = p.variable != 0u
        ? (levels[cell / 4u] >> (8u * (cell % 4u))) & 255u
        : p.selected_threshold;
    return min(p.threshold, selected);
}

static bool dither_cost_within(uint i, float3 query, float3 shown,
    constant Lso2GpuParams &g, constant uint *levels)
{
    float3 gap = abs(query - shown);
    float threshold = float(dither_cost_threshold(i, query - shown, g,
                                                  levels));
    if (g.metric == 2u)
        return dot(gap * gap, float3(2.f, 4.f, 1.f))
            <= 7.f * threshold * threshold;
    return all(gap <= threshold);
}

#if !DITHER_COST_LSO2
/* Limit the corrected sample as the CPU carry limiter does. */
static float3 dither_cost_carry(float3 source, float3 incoming,
    constant DitherCostParams &p)
{
    if (dot(incoming, incoming) < p.deadzone * p.deadzone) return source;
    float3 value = source + incoming;
    if (p.clamp_policy == 3u) return rint(value);
    if (p.clamp_policy == 2u) return rint(clamp(value, 0.f, 255.f));
    if (all(value >= p.clamp_lower) && all(value <= p.clamp_upper))
        return rint(value);
    float scale = 1.f;
    for (uint n = 0u; n < 3u; ++n) {
        if (value[n] < p.clamp_lower)
            scale = min(scale, (source[n] - p.clamp_lower) / (-incoming[n]));
        else if (value[n] > p.clamp_upper)
            scale = min(scale, (p.clamp_upper - source[n]) / incoming[n]);
    }
    return rint(source + incoming * scale);
}
#endif

#if DITHER_COST_PERTURB
static uint dither_cost_mix(uint value)
{
    value = (value ^ (value >> 16u)) * 0x7feb352du;
    value = (value ^ (value >> 15u)) * 0x846ca68bu;
    return value ^ (value >> 16u);
}

/* Perturb the two pairs of Floyd-Steinberg taps as the CPU carry does. */
static float2 dither_cost_perturb(uint x, uint y,
    constant DitherCostParams &p)
{
    float2 delta;
    uint seed = dither_cost_mix(x + p.perturb_seed * 0x9e3779b9u);
    seed = dither_cost_mix(seed + y);
    for (uint pair = 0u; pair < 2u; ++pair) {
        uint h = dither_cost_mix(seed + (pair + 1u) * 0x9e3779b9u);
        delta[pair] = float(((int(h >> 16u) - 32768) *
            int(p.perturb_amp[pair])) / 32768) / 4096.f;
    }
    return delta;
}
#endif

/* Accel: DITHER-LSO2 metal */
/* Accel: DITHER-FS metal */
/* Accel: DITHER-ATKINSON metal */
/* Accel: DITHER-JAJUNI metal */
/* Accel: DITHER-STUCKI metal */
/* Accel: DITHER-BURKES metal */
/* Accel: DITHER-SIERRA1 metal */
/* Accel: DITHER-SIERRA2 metal */
/* Accel: DITHER-SIERRA3 metal */
kernel void dither_gpu_cost(device const uchar *source [[buffer(0)]],
    device const uchar *tail [[buffer(19)]],
    constant uchar *palette [[buffer(1)]],
    constant DitherCostParams &p [[buffer(4)]],
    constant Lso2GpuParams &g [[buffer(5)]],
    constant float *weights [[buffer(7)]],
    device const uchar *transparent [[buffer(8)]],
    device const uchar *retained [[buffer(9)]],
    device const uchar *valid [[buffer(10)]],
    device uchar *result [[buffer(11)]],
    constant uchar *configuration [[buffer(12)]],
    device const uchar *workspace [[buffer(13)]],
    device atomic_uint *invalid [[buffer(14)]],
    device uchar *skip [[buffer(15)]],
    constant uint *levels [[buffer(18)]],
    uint lane [[thread_position_in_grid]])
{
#if !DITHER_COST_LSO2
    (void)weights;
#endif
    /* Residuals for this column and two later ones. */
    float3 carry[3][6];
    uint colors[DITHER_COST_RECENT];
    int columns[DITHER_COST_RECENT];
    uint band = lane / p.segments, top = band * 6u;
    int rows = min(6, int(p.height - top));
    /* Stagger the segments, so no joint repeats in the band below. */
    int begin = int(lane % p.segments) * DITHER_COST_SEGMENT -
        int(band * 5u % (DITHER_COST_SEGMENT / 8u)) *
        DITHER_COST_BLOCK;
    int end = min(begin + DITHER_COST_SEGMENT, int(p.width));
    begin = max(begin, 0);
    if (begin >= end) return;

    for (uint i = 0u; i < 3u; ++i)
        for (uint j = 0u; j < 6u; ++j) carry[i][j] = float3(0.f);
    for (uint i = 0u; i < DITHER_COST_RECENT; ++i) {
        colors[i] = 0u;
        columns[i] = -1024;
    }
    float unit = 0.f;
    /* The columns before a segment only develop its first residuals. */
    for (int x = max(begin - DITHER_COST_WARMUP, 0); x < end; ++x) {
        uint now = uint(x) % 3u;
        int step = (x & 1) != 0 ? -1 : 1;
        if (x % DITHER_COST_BLOCK == 0) {
            unit = float(p.weight) *
                dither_cost_scale(source, tail, x, top, rows, p);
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
            float3 candidate = float3(dither_cost_source(source, tail, i, p));
#if DITHER_COST_LSO2
            candidate = clamp(candidate + carry[now][row], 0.f, 255.f);
#else
            candidate = dither_cost_carry(candidate, carry[now][row], p);
#endif
            float3 query = clamp(candidate, 0.f, 255.f);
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
            uint code = 0u, slot = DITHER_COST_RECENT;
            /* The threshold comes first, as in dither-cost.c. */
            bool held = keep && p.gate != 0u &&
                dither_cost_within(i, query, shown, g, levels);
            if (!held && best > unit * DITHER_COST_CELL) {
                /* Colors already painted nearby in this band. */
                for (uint k = 0u; k < DITHER_COST_RECENT; ++k) {
                    int age = x - columns[k];
                    if (age > DITHER_COST_REACH) continue;
                    gap = query - dither_cost_code_color(colors[k]);
                    distance = dot(gap, gap) + unit * (age == 0
                        ? DITHER_COST_CELL : age == 1
                        ? DITHER_COST_SIDE : DITHER_COST_NEAR);
                    if (distance < best) {
                        best = distance;
                        code = colors[k];
                        slot = k;
                        keep = false;
                    }
                }
                if (best > unit * DITHER_COST_NEW) {
                    uint index = lookup_rgb8_fractional(query, palette,
                        p.ncolors, configuration, workspace);
                    if (index >= p.ncolors) {
                        atomic_store_explicit(invalid, 1u,
                                              memory_order_relaxed);
                        return;
                    }
                    uint fresh = dither_cost_color_code(palette, index);
                    gap = query - dither_cost_code_color(fresh);
                    distance = dot(gap, gap) + unit * DITHER_COST_NEW;
                    if (distance < best) {
                        code = fresh;
                        keep = false;
                        /* Reuse its slot, or replace the oldest color. */
                        slot = 0u;
                        for (uint k = 0u; k < DITHER_COST_RECENT; ++k) {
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
                shown = dither_cost_code_color(code);
                colors[slot] = code;
                columns[slot] = x;
            }
            if (x >= begin) {
                result[i] = uchar(keep ? p.keycolor : code >> 24u);
                skip[i] = uchar(!keep ? 0 : exact ? 1 : 3);
            }
            if (keep && p.diffuse_kept == 0u) continue;
            /* Transposed taps. The band edge folds them inward, so every
             * band conserves its own mean color. */
            float3 error = candidate - shown;
#if DITHER_COST_LSO2
            uint3 level = min(uint3(abs(error) + .5f), uint3(255u));
#endif
#if DITHER_COST_PERTURB
            float2 delta = dither_cost_perturb(uint(x), top + uint(row), p);
#endif
            for (uint tap = 0u; tap < DITHER_COST_TAPS; ++tap) {
                int target = row + step * dither_cost_taps[tap].x;
                int column = dither_cost_taps[tap].y;
                if (column == 0 && (target < 0 || target >= rows)) column = 1;
                target = clamp(target, 0, rows - 1);
#if DITHER_COST_LSO2
                uint at = tap * 256u;
                float3 weight = float3(weights[at + level.x],
                    weights[at + level.y], weights[at + level.z]);
#elif DITHER_COST_PERTURB
                float weight = dither_cost_weights[tap] +
                    (tap < 2u ? delta[tap] : -delta[tap - 2u]);
#else
                float weight = dither_cost_weights[tap];
#endif
                carry[uint(x + column) % 3u][target] += error * weight;
            }
        }
        for (int row = 0; row < 6; ++row) carry[now][row] = float3(0.f);
    }
}
