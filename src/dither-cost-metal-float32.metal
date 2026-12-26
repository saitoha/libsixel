/* SPDX-License-Identifier: MIT */
/* Byte-aware 6delta (byte_weight, W) for float32 samples. The scan and the
 * rule are those of dither-cost-metal-8bit.metal: one thread owns a segment
 * of a six-row SIXEL band, and the cheapest sum of color distance and
 * estimated bytes wins. Two things differ. Colors compete in 8-bit gamma RGB
 * units, which the sample reaches without rounding, and the residual stays
 * in the working space, as in dither-cost-float32.c.
 *
 * The host injects the point lookup, the taps and the retained-plane source,
 * which supplies rgbf32_delta_params, the threshold and the transforms. */
struct DitherCostFloat32Params {
    uint segments, weight, diffuse_kept, clamp_policy;
    float margin, deadzone_squared, perturb;
    uint perturb_seed;
};

#define DITHER_COST_WARMUP 16
#define DITHER_COST_RECENT 8u
/* Estimated bytes per painted pixel, as in dither-cost-metal-8bit.metal. */
#define DITHER_COST_CELL 0.3f
#define DITHER_COST_SIDE 1.0f
#define DITHER_COST_NEAR 3.0f
#define DITHER_COST_NEW 5.0f
#define DITHER_COST_REACH 6
#define DITHER_COST_BLOCK 8

#if defined(DITHER_COST_LOOKUP)
#if defined(SIXEL_RGBF32_LOOKUP_CONFIG)
#define DITHER_COST_CONFIG constant uchar *configuration [[buffer(13)]],
#define DITHER_COST_NEAREST(q) \
    lookup_rgbf32(q, palette, d.colors, workspace, configuration)
#else
#define DITHER_COST_CONFIG
#define DITHER_COST_NEAREST(q) \
    lookup_rgbf32(q, palette, d.colors, workspace)
#endif
#define DITHER_COST_TABLES \
    device const uchar *workspace [[buffer(11)]], DITHER_COST_CONFIG
#else
#define DITHER_COST_TABLES
#define DITHER_COST_NEAREST(q) dither_cost_nearest(q, palette, d.colors)
static uint dither_cost_nearest(float3 query,
    constant const packed_float3 *palette, uint colors)
{
    float best = INFINITY;
    uint index = colors;
    for (uint i = 0u; i < colors; ++i) {
        float3 gap = query - float3(palette[i]);
        float distance = dot(gap, gap);
        if (distance < best) {
            best = distance;
            index = i;
        }
    }
    return index;
}
#endif

/* The native FHEDT searches the whole palette for a query outside its grid.
 * One such lane would hold up the others of its SIMD group at every pixel.
 * The answer is only a candidate, which competes with its true distance, so
 * ask for the nearest point of the grid. */
#if defined(SIXEL_FHEDT_OKLAB_DELTA)
#define DITHER_COST_QUERY(q) clamp(q, native_fhedt_minimum, \
    native_fhedt_minimum + native_fhedt_span)
#else
#define DITHER_COST_QUERY(q) q
#endif

/* Encoded output RGB of a working sample. */
static float3 dither_cost_gamma(float3 sample,
    constant rgbf32_delta_params &d)
{
#if defined(SIXEL_NATIVE_WORKSPACE)
    float3 rgb = native_work_to_linear(sample, d.space);
    float3 a = abs(rgb);
    return copysign(select(1.055f * powr(a, float3(1.0f / 2.4f)) - 0.055f,
        a * 12.92f, a <= 0.0031308f), rgb);
#elif defined(SIXEL_OKLAB_WORKSPACE)
    (void)d;
    return retained_oklab_to_gamma(sample);
#else
    (void)d;
    return sample;
#endif
}

/* The retained bytes as a working sample. */
static float3 dither_cost_working(uchar3 old, constant const float *levels,
    constant const float2 *linear, constant rgbf32_delta_params &d)
{
#if defined(SIXEL_NATIVE_WORKSPACE)
    (void)levels;
    return native_linear_to_work(float3(linear[old.x].x, linear[old.y].x,
        linear[old.z].x), d.space);
#else
    float3 gamma = float3(levels[old.x], levels[old.y], levels[old.z]);
    (void)linear;
    (void)d;
#if defined(SIXEL_OKLAB_WORKSPACE)
    return retained_gamma_to_oklab(gamma);
#else
    return gamma;
#endif
#endif
}

/* Texture hides quantization error, so W grows with local variance:
 * 1 + variance / 25, up to 24, over one 8x6 block of the target. */
static float dither_cost_scale(device const packed_float3 *source, int x,
    uint top, int rows, constant rgbf32_delta_params &d)
{
    int left = x - x % DITHER_COST_BLOCK;
    int right = min(left + DITHER_COST_BLOCK, int(d.width));
    float sum = 0.f, squares = 0.f;
    float count = float(rows * (right - left));
    for (int row = 0; row < rows; ++row) {
        for (int column = left; column < right; ++column) {
            float value = 255.f * dither_cost_gamma(float3(source[
                (top + uint(row)) * d.width + uint(column)]), d).y;
            sum += value;
            squares += value * value;
        }
    }
    float mean = sum / count;
    return clamp(1.f + (squares / count - mean * mean) / 25.f, 1.f, 24.f);
}

/* Limit the corrected sample as the ordinary float32 solvers do. */
static float3 dither_cost_candidate(float3 source, float3 incoming,
    constant DitherCostFloat32Params &p)
{
#if !DITHER_COST_LSO2
    if (dot(incoming, incoming) < p.deadzone_squared) return source;
#endif
    float3 value = source + incoming;
    /* The high bits carry twice the magnitude of the chroma minimum. */
    uint policy = p.clamp_policy & 3u;
    float chroma = 0.5f * float(p.clamp_policy >> 2u);
    float3 minimum(0.f, -chroma, -chroma);
    float3 maximum(1.f, chroma, chroma);
    if (chroma == 0.f) maximum.yz = 1.f;
    if (policy == 3u) return value;
    float3 lo = min(source, minimum), hi = max(source, maximum);
    if (policy == 2u) return clamp(value, lo, hi);
    float3 margin = p.margin * (maximum - minimum);
    lo -= margin;
    hi += margin;
    if (all(value >= lo) && all(value <= hi)) return value;
    float scale = 1.f;
    for (uint n = 0u; n < 3u; ++n) {
        if (value[n] < lo[n])
            scale = min(scale, (lo[n] - source[n]) / incoming[n]);
        else if (value[n] > hi[n])
            scale = min(scale, (hi[n] - source[n]) / incoming[n]);
    }
    return source + incoming * scale;
}

#if DITHER_COST_PERTURB
static uint dither_cost_mix(uint value)
{
    value = (value ^ (value >> 16u)) * 0x7feb352du;
    value = (value ^ (value >> 15u)) * 0x846ca68bu;
    return value ^ (value >> 16u);
}

/* Perturb the two pairs of Floyd-Steinberg taps as the float32 CPU does. */
static float2 dither_cost_perturb(uint x, uint y,
    constant DitherCostFloat32Params &p)
{
    uint seed = dither_cost_mix(x + p.perturb_seed * 0x9e3779b9u);
    seed = dither_cost_mix(seed + y);
    uint a = dither_cost_mix(seed + 0x9e3779b9u);
    uint b = dither_cost_mix(seed + 2u * 0x9e3779b9u);
    return float2(int2(uint2(a, b) >> 16u) - 32768) / 32768.f *
        float2(p.perturb * 5.f, p.perturb) / 16.f;
}
#endif

/* Accel: DITHER-LSO2 metal-fp32 */
/* Accel: DITHER-FS metal-fp32 */
/* Accel: DITHER-ATKINSON metal-fp32 */
/* Accel: DITHER-JAJUNI metal-fp32 */
/* Accel: DITHER-STUCKI metal-fp32 */
/* Accel: DITHER-BURKES metal-fp32 */
/* Accel: DITHER-SIERRA1 metal-fp32 */
/* Accel: DITHER-SIERRA2 metal-fp32 */
/* Accel: DITHER-SIERRA3 metal-fp32 */
kernel void dither_gpu_cost_rgbf32(
    device const packed_float3 *source [[buffer(0)]],
    constant const packed_float3 *palette [[buffer(1)]],
    device uchar *indexes [[buffer(2)]],
    constant rgbf32_delta_params &d [[buffer(3)]],
    device uchar *skip [[buffer(4)]],
    device const packed_uchar3 *history [[buffer(5)]],
    device const uchar *valid [[buffer(6)]],
    constant const packed_uchar3 *wire [[buffer(7)]],
    constant const float *levels [[buffer(8)]],
    device atomic_uint *failure [[buffer(9)]],
    constant const uint *thresholds [[buffer(10)]],
    DITHER_COST_TABLES
    constant const uint *activity [[buffer(12)]],
    constant DitherCostFloat32Params &p [[buffer(14)]],
#if DITHER_COST_LSO2
    constant const float *weights [[buffer(15)]],
#endif
    constant const float2 *linear [[buffer(19)]],
    uint lane [[thread_position_in_grid]])
{
    /* Residuals for this column and two later ones. */
    float3 carry[3][6];
    uint colors[DITHER_COST_RECENT];
    int columns[DITHER_COST_RECENT];
    uint band = lane / p.segments, top = band * 6u;
    int rows = min(6, int(d.height - top));
    /* Stagger the segments, so no joint repeats in the band below. */
    int begin = int(lane % p.segments) * DITHER_COST_SEGMENT -
        int(band * 5u % (DITHER_COST_SEGMENT / 8u)) *
        DITHER_COST_BLOCK;
    int end = min(begin + DITHER_COST_SEGMENT, int(d.width));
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
                dither_cost_scale(source, x, top, rows, d);
        }
        for (int n = 0; n < rows; ++n) {
            int row = step > 0 ? n : rows - 1 - n;
            uint y = top + uint(row);
            uint i = y * d.width + uint(x);
            float3 sample = dither_cost_candidate(float3(source[i]),
                                                  carry[now][row], p);
            float3 gamma = dither_cost_gamma(sample, d);
            if (!all(isfinite(sample)) || !all(isfinite(gamma))) {
                atomic_store_explicit(failure, 1u, memory_order_relaxed);
                return;
            }
            float3 query = gamma * 255.f, gap;
            float best = INFINITY, distance;
            uint r = d.origin + y * d.stride + uint(x);
            uchar3 old = uchar3(0);
            bool keep = d.enabled != 0u && valid[r] != 0;
            bool held = false, exact = false;
            if (keep) {
                old = uchar3(history[r]);
                gap = abs(query - float3(old));
                best = dot(gap, gap);
                exact = all(gap < .5f);
                /* The threshold comes first, as in dither-cost.c. */
                if (d.threshold != 0u) {
                    bool uncertain;
                    uint limit = rgbf32_delta_threshold(uint(x), y, d, gamma,
                        float3(0.f), old, levels, thresholds, activity,
                        false, uncertain);
                    held = all(gap <= float(limit));
                }
            }
            uint index = 0u, slot = DITHER_COST_RECENT;
            if (!held && best > unit * DITHER_COST_CELL) {
                /* Colors already painted nearby in this band. */
                for (uint k = 0u; k < DITHER_COST_RECENT; ++k) {
                    int age = x - columns[k];
                    if (age > DITHER_COST_REACH) continue;
                    gap = query - float3(wire[colors[k]]);
                    distance = dot(gap, gap) + unit * (age == 0
                        ? DITHER_COST_CELL : age == 1
                        ? DITHER_COST_SIDE : DITHER_COST_NEAR);
                    if (distance < best) {
                        best = distance;
                        index = colors[k];
                        slot = k;
                        keep = false;
                    }
                }
                if (best > unit * DITHER_COST_NEW) {
                    uint fresh =
                        DITHER_COST_NEAREST(DITHER_COST_QUERY(sample));
                    if (fresh >= d.colors) {
                        atomic_store_explicit(failure, 1u,
                                              memory_order_relaxed);
                        return;
                    }
                    gap = query - float3(wire[fresh]);
                    distance = dot(gap, gap) + unit * DITHER_COST_NEW;
                    if (distance < best) {
                        index = fresh;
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
                colors[slot] = index;
                columns[slot] = x;
            }
            if (x >= begin) {
                /* Omitted indexes are never consumed. */
                indexes[i] = uchar(index);
                skip[i] = uchar(!keep ? 0 : exact ? 1 : 3);
            }
            if (keep && p.diffuse_kept == 0u) continue;
            /* Transposed taps. The band edge folds them inward, so every
             * band conserves its own mean color. */
            float3 error = sample - (keep
                ? dither_cost_working(old, levels, linear, d)
                : float3(palette[index]));
#if DITHER_COST_LSO2
            uint3 level = uint3(min(abs(error) * 255.f + .5f, 255.f));
#endif
#if DITHER_COST_PERTURB
            float2 delta = dither_cost_perturb(uint(x), y, p);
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
