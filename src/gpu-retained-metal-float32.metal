/* SPDX-License-Identifier: MIT */
struct rgbf32_delta_params {
    uint pixels, colors, width, stride, origin, enabled;
    uint threshold, tiled, height, compare_query, allow_omission;
    uint separate_indexes, space;
};

/* Compare the exact FP32 samples against the integer-code threshold. Two
 * floats encode each threshold; only differences rounded to its high part
 * need the low part. For normalized gamma samples FastTwoSum recovers the
 * subtraction residual. Extended inputs keep the conservative scalar recheck. */
static uchar
rgbf32_delta_early(float3 query, float3 old, float3 query_error,
    float threshold, float threshold_low)
{
    float3 gap = abs(query - old);
    float limit = max(gap.x, max(gap.y, gap.z));
    if (all(query_error == 0.0f)) {
        if (all((as_type<uint3>(query) & 0x7fffffffu) ==
                (as_type<uint3>(old) & 0x7fffffffu))) return 1;
        if (threshold == 0.0f) return 0;
        if (limit < threshold) return 3;
        if (limit > threshold) return 0;
        if (all(query >= 0.0f) && all(query <= 1.0f)) {
            float3 lower = min(query, old);
            float3 upper = max(query, old);
            float3 low = (upper - gap) - lower;
            if (any((gap == threshold) & (low == threshold_low)))
                return 255;
            return all((gap < threshold) |
                ((gap == threshold) & (low <= threshold_low))) ? 3 : 0;
        }
        return 255;
    }
    float absolute_error = max(query_error.x,
        max(query_error.y, query_error.z));
    if (abs(limit - threshold) <= absolute_error +
            max(limit, threshold) * 0x1p-20f + 0x1p-118f)
        return 255;
    return limit < threshold ? 3 : 0;
}

/* The early gate has already excluded this query. Only the candidate and
 * retained wire distances still affect whether the encoder paints. */
static uchar
rgbf32_delta_nearest(float3 query, uchar3 history, uchar3 candidate,
    constant const float *levels, float3 query_error)
{
    if (all(history == candidate)) return 1;
    float3 a = query - float3(levels[history.x], levels[history.y],
        levels[history.z]);
    float3 b = query - float3(levels[candidate.x], levels[candidate.y],
        levels[candidate.z]);
    float da = (a.x * a.x + a.y * a.y) + a.z * a.z;
    float db = (b.x * b.x + b.y * b.y) + b.z * b.z;
    float error = max(da, db) * 0x1p-19f + 0x1p-118f +
        4.0f * dot(abs(a) + abs(b) + query_error, query_error);
    if (!isfinite(da) || !isfinite(db) || abs(da - db) <= error)
        return 255;
    return da < db ? 1 : 0;
}

#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL) && !defined(RGBF32_DELTA_LOOKUP)
/* Exhaustive positional lookup has no table. Certify the winner against
 * the runner-up with the same query-error bound as the point programs. */
static uint
rgbf32_retained_exhaustive(float3 query, constant packed_float3 *palette,
    uint colors, float error)
{
    float best = INFINITY, next = INFINITY;
    uint index = colors;
    for (uint i = 0; i < colors; ++i) {
        float3 gap = query - float3(palette[i]);
        float distance = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
        if (!isfinite(distance)) return colors;
        if (distance < best) {
            next = best;
            best = distance;
            index = i;
        } else {
            next = min(next, distance);
        }
    }
    if (isfinite(next) && next - best <=
            next * 0x1p-19f + 0x1p-118f + 4.0f * sqrt(next) * error)
        return colors;
    return index;
}
#endif

struct rgbf32_delta_sample {
    float3 query, error, comparison, comparison_error;
    uchar3 old;
    uchar decision;
    bool have_history;
};

// A shared deadline decoder keeps both working-space families on the
// same activity coordinates, band schedules and threshold caps.
static uint rgbf32_delta_threshold(uint x, uint y,
    constant rgbf32_delta_params &params, float3 comparison,
    float3 comparison_error, uchar3 old, constant const float *levels,
    constant const uint *thresholds, constant const uint *activity,
    bool conservative, thread bool &uncertain_luma)
{
    uncertain_luma = false;
    uint code = params.threshold;
    if (params.tiled) {
        uint cell = (y & 63u) * 64u + (x & 63u);
        code = (thresholds[cell / 4] >> ((cell % 4) * 8)) & 255u;
    }
    if (params.tiled >= 2) {
        if (code == 255u) {
            code = params.threshold;
        } else {
            uint flags = code & 192u;
            code &= 63u;
            if (flags) {
                // A display-sized axis fits the scaled cell coordinate
                // in uint. Keep the wide calculation for larger canvases.
                uint row = params.height <= 0x03ffffffu
                    ? ((y + 1u) * 64u - 1u) / params.height
                    : uint(((ulong(y) + 1) * 64 - 1) / params.height);
                uint col = params.width <= 0x03ffffffu
                    ? ((x + 1u) * 64u - 1u) / params.width
                    : uint(((ulong(x) + 1) * 64 - 1) / params.width);
                uint cell = row * 64u + col;
                if (activity[cell / 32] & (1u << (cell & 31u))) {
                    if (flags & 128u) code = 8u;
                    if (flags & 64u) {
                        if (params.tiled == 2) {
                            code = 16u;
                        } else {
                            float3 diff = comparison - float3(
                                levels[old.x], levels[old.y],
                                levels[old.z]);
                            float luma = abs(dot(diff,
                                float3(54.0f, 183.0f, 19.0f)));
                            float limit = 1024.0f / 255.0f;
                            // Gamma can recheck. A native transform near
                            // the boundary keeps the earlier deadline.
                            uncertain_luma = abs(luma - limit) <=
                                (dot(abs(diff), float3(54, 183, 19)) +
                                 limit) * 0x1p-20f +
                                dot(comparison_error,
                                    float3(54, 183, 19));
                            if (luma <= limit &&
                                    (!conservative || !uncertain_luma))
                                code = 16u;
                        }
                    }
                }
            }
            code = min(code, params.threshold);
        }
    }
    return code;
}

static rgbf32_delta_sample rgbf32_delta_prepare(uint gid,
    device const packed_float3 *pixels,
    constant rgbf32_delta_params &params,
    device const packed_uchar3 *history, device const uchar *valid,
    constant const float *levels, constant const float *levels_low,
    constant const uint *thresholds, constant const uint *activity
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    , constant uchar *dither_parameters, device const float *noise,
    device const uchar *gradient, constant const float *weights
#endif
    )
{
    if (gid >= params.pixels)
        return {float3(INFINITY), float3(0), float3(0), float3(0),
                uchar3(0), 0, false};
    uint x = gid % params.width, y = gid / params.width;
    float3 query = float3(pixels[gid]);
    float3 error = float3(0.0f);
    float3 comparison = query;
    float3 comparison_error = float3(0.0f);
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    if (params.compare_query != 0) {
        query = rgbf32_retained_query(query, x, y, dither_parameters, noise,
            gradient, weights, error);
        comparison = query;
        comparison_error = error;
    }
#endif
    uchar decision = 0;
    uchar3 old = uchar3(0);
    uint offset = params.origin + y * params.stride + x;
    bool have_history = params.enabled && valid[offset];
    if (have_history) {
        bool uncertain_luma;
        old = uchar3(history[offset]);
        uint code = rgbf32_delta_threshold(x, y, params, comparison,
            comparison_error, old, levels, thresholds, activity, false,
            uncertain_luma);
        float3 retained = float3(levels[old.x], levels[old.y],
            levels[old.z]);
        decision = uncertain_luma ? 255 : rgbf32_delta_early(comparison,
            retained, comparison_error, levels[code], levels_low[code]);
    }
    if (params.allow_omission && (decision == 1 || decision == 3))
        query = float3(INFINITY);
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL) && \
        !defined(RGBF32_DELTA_PREINDEXED)
    else if (params.compare_query == 0)
        query = rgbf32_retained_query(query, x, y, dither_parameters, noise,
            gradient, weights, error);
#endif
    return {query, error, comparison, comparison_error, old, decision,
            have_history};
}

static void rgbf32_delta_publish(uint gid, uint index,
    thread const rgbf32_delta_sample &sample,
    constant rgbf32_delta_params &params,
    device uchar *indexes, device uchar *skip,
    device atomic_uint *uncertain, constant const packed_uchar3 *wire,
    constant const float *levels)
{
    uchar decision = sample.decision;
    if (params.allow_omission && (decision == 1 || decision == 3)) {
        // Omitted indices are never consumed by retention or SIXEL output.
        indexes[gid] = 0;
        skip[gid] = decision;
        return;
    }
    if (index >= params.colors) {
        // 254 requests lookup and retention. 255 requests retention only.
        decision = 254;
    } else if (sample.have_history && decision == 0) {
        decision = rgbf32_delta_nearest(sample.comparison, sample.old,
            uchar3(wire[index]), levels, sample.comparison_error);
    }
    if (decision >= 254)
        atomic_fetch_or_explicit(uncertain + (gid >> 5),
            1u << (gid & 31), memory_order_relaxed);
#if !defined(RGBF32_DELTA_PREINDEXED)
    indexes[gid] = uchar(index);
#endif
    skip[gid] = decision;
}

#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
#define RETAINED_DITHER_ARGS , dither_parameters, noise, gradient, weights
#else
#define RETAINED_DITHER_ARGS
#endif
#define RETAINED_SAMPLE(i) rgbf32_delta_prepare(i, pixels, params, history, \
    valid, levels, levels_low, thresholds, activity RETAINED_DITHER_ARGS)

static float rgbf32_delta_query_bound(float3 error)
{
    return 2.0f * (error.x + error.y + error.z);
}

#if defined(SIXEL_OKLAB_WORKSPACE)
static float3 retained_oklab_to_gamma(float3 q)
{
    float3 lms = float3(
        (q.x + 0.3963377774f * q.y) + 0.2158037573f * q.z,
        (q.x - 0.1055613458f * q.y) - 0.0638541728f * q.z,
        (q.x - 0.0894841775f * q.y) - 1.2914855480f * q.z);
    lms = (lms * lms) * lms;
    float3 rgb = float3(
        (4.0767416621f * lms.x - 3.3077115913f * lms.y) + 0.2309699292f * lms.z,
        (-1.2684380046f * lms.x + 2.6097574011f * lms.y) - 0.3413193965f * lms.z,
        (-0.0041960863f * lms.x - 0.7034186147f * lms.y) + 1.7076147010f * lms.z);
    float3 a = abs(rgb);
    return copysign(select(1.055f * powr(a, float3(1.0f / 2.4f)) - 0.055f,
        a * 12.92f, a <= 0.0031308f), rgb);
}

static float3 retained_gamma_to_oklab(float3 rgb)
{
    float3 linear = select(powr((rgb + 0.055f) / 1.055f, float3(2.4f)),
        rgb / 12.92f, rgb <= 0.04045f);
    float3 lms = float3(
        dot(linear, float3(.4122214708f, .5363325363f, .0514459929f)),
        dot(linear, float3(.2119034982f, .6806995451f, .1073969566f)),
        dot(linear, float3(.0883024619f, .2817188376f, .6299787005f)));
    lms = powr(lms, float3(1.0f / 3.0f));
    return float3(
        dot(lms, float3(.2104542553f, .7936177850f, -.0040720468f)),
        dot(lms, float3(1.9779984951f, -2.4285922050f, .4505937099f)),
        dot(lms, float3(.0259040371f, .7827717662f, -.8086757660f)));
}

// High and residual parts of the working-space matrix coefficients.
constant float2 retained_oklab_to_lms[9] = {
    float2(1.000000000e+0f, 0.000000000e+0f),
    float2(3.963377774e-1f, 2.382505304e-11f),
    float2(2.158037573e-1f, -9.913625476e-12f),
    float2(1.000000000e+0f, 0.000000000e+0f),
    float2(-1.055613458e-1f, 1.565857166e-11f),
    float2(-6.385417283e-2f, 2.581329595e-11f),
    float2(1.000000000e+0f, 0.000000000e+0f),
    float2(-8.948417753e-2f, 2.981186131e-11f),
    float2(-1.291485548e+0f, 1.940914096e-11f)
};
constant float2 retained_lms_to_linear[9] = {
    float2(4.076741695e+0f, -3.330405463e-8f),
    float2(-3.307711601e+0f, 9.957323854e-9f),
    float2(2.309699357e-1f, -6.455593837e-9f),
    float2(-1.268437982e+0f, -2.299447033e-8f),
    float2(2.609757423e+0f, -2.230087937e-8f),
    float2(-3.413193822e-1f, -1.430929597e-8f),
    float2(-4.196086433e-3f, 1.327847970e-10f),
    float2(-7.034186125e-1f, -2.219836315e-9f),
    float2(1.707614660e+0f, 4.073693916e-8f)
};
constant float2 retained_linear_to_lms[9] = {
    float2(4.122214615e-1f, 9.265499479e-9f),
    float2(5.363325477e-1f, -1.136464256e-8f),
    float2(5.144599453e-2f, -1.626147883e-9f),
    float2(2.119034976e-1f, 6.232864225e-10f),
    float2(6.806995273e-1f, 1.783635817e-8f),
    float2(1.073969603e-1f, -3.658483960e-9f),
    float2(8.830246329e-2f, -1.393075544e-9f),
    float2(2.817188501e-1f, -1.253580351e-8f),
    float2(6.299787164e-1f, -1.587344300e-8f)
};
constant float2 retained_lms_to_oklab[9] = {
    float2(2.104542553e-1f, -4.248351670e-11f),
    float2(7.936177850e-1f, 2.304079150e-11f),
    float2(-4.072046839e-3f, 3.870077175e-11f),
    float2(1.977998495e+0f, -1.928679438e-12f),
    float2(-2.428592205e+0f, 4.760725147e-11f),
    float2(4.505937099e-1f, -4.567873857e-11f),
    float2(2.590403706e-2f, 4.164657508e-11f),
    float2(7.827717662e-1f, 1.423949847e-11f),
    float2(-8.086757660e-1f, -8.789080574e-12f)
};
constant float2 retained_transfer_1292 = float2(1.292000008e+1f, -7.629394361e-8f);
constant float2 retained_transfer_1055 = float2(1.054999948e+0f, 5.245208712e-8f);
constant float2 retained_transfer_55 = float2(5.499999970e-2f, 2.980232172e-10f);
// Correct the rare close decisions on the device. A pair of floats retains
// the residual through the matrix and power transforms.
static float2 retained_pair_add(float2 a, float2 b)
{
    float sum = precise::fma(a.x, 1.0f, b.x);
    float term = sum - a.x;
    float error = ((a.x - (sum - term)) + (b.x - term)) + (a.y + b.y);
    float hi = sum + error;
    return float2(hi, (sum - hi) + error);
}

static float2 retained_pair_mul(float2 a, float2 b)
{
    // The residual needs a separately rounded product on all Metal devices.
#pragma clang fp contract(off)
#pragma METAL fp contract(off)
    float product = precise::fma(a.x, b.x, 0.0f);
    float error = (precise::fma(a.x, b.x, -product) + a.x * b.y) + a.y * b.x;
    float hi = product + error;
    return float2(hi, (product - hi) + error);
}

struct retained_color_pair {
    float2 x, y, z;
};

static retained_color_pair retained_precise_matrix(
    retained_color_pair input, constant float2 *m)
{
    return {
        retained_pair_add(retained_pair_add(retained_pair_mul(input.x, m[0]),
            retained_pair_mul(input.y, m[1])), retained_pair_mul(input.z, m[2])),
        retained_pair_add(retained_pair_add(retained_pair_mul(input.x, m[3]),
            retained_pair_mul(input.y, m[4])), retained_pair_mul(input.z, m[5])),
        retained_pair_add(retained_pair_add(retained_pair_mul(input.x, m[6]),
            retained_pair_mul(input.y, m[7])), retained_pair_mul(input.z, m[8]))
    };
}

static retained_color_pair retained_color_high(float3 q)
{
    return { float2(q.x, 0.0f), float2(q.y, 0.0f), float2(q.z, 0.0f) };
}

static float2 retained_pair_cube(float2 a)
{
    return retained_pair_mul(retained_pair_mul(a, a), a);
}

static float2 retained_pair_cbrt(float2 a)
{
    if (a.x == 0.0f) return float2(0.0f);
    float guess = powr(a.x, 1.0f / 3.0f);
    float2 root(guess, 0.0f);
    float2 error = retained_pair_add(a, -retained_pair_cube(root));
    return retained_pair_add(root, float2(error.x / (3.0f * guess * guess), 0));
}

static float2 retained_pair_encode(float2 a)
{
    bool negative = a.x < 0.0f;
    float2 mag = negative ? -a : a;
    float2 result;
    if (mag.x <= 0.0031308f) {
        result = retained_pair_mul(mag, retained_transfer_1292);
    } else {
        // The sRGB exponent is 5/12. Correct the initial power by solving
        // y^12 = x^5, using one Newton step on the residual.
        float2 y(powr(mag.x, 1.0f / 2.4f), 0.0f);
        float2 x2 = retained_pair_mul(mag, mag);
        float2 x4 = retained_pair_mul(x2, x2);
        float2 y2 = retained_pair_mul(y, y);
        float2 y4 = retained_pair_mul(y2, y2);
        float2 y8 = retained_pair_mul(y4, y4);
        float2 y12 = retained_pair_mul(y8, y4);
        float2 error = retained_pair_add(retained_pair_mul(x4, mag), -y12);
        y = retained_pair_add(y, float2(error.x * y.x / (12.0f * y12.x), 0));
        result = retained_pair_add(retained_pair_mul(y, retained_transfer_1055),
            -retained_transfer_55);
    }
    return negative ? -result : result;
}

static retained_color_pair retained_oklab_to_gamma_precise(float3 q)
{
    retained_color_pair lms = retained_precise_matrix(retained_color_high(q),
        retained_oklab_to_lms);
    retained_color_pair linear = retained_precise_matrix({
        retained_pair_cube(lms.x), retained_pair_cube(lms.y),
        retained_pair_cube(lms.z) }, retained_lms_to_linear);
    return {retained_pair_encode(linear.x), retained_pair_encode(linear.y),
        retained_pair_encode(linear.z)};
}

static retained_color_pair retained_gamma_to_oklab_precise(uchar3 q,
    constant const float2 *linear)
{
    retained_color_pair lms = retained_precise_matrix({
        linear[q.x], linear[q.y], linear[q.z] }, retained_linear_to_lms);
    return retained_precise_matrix({
        retained_pair_cbrt(lms.x), retained_pair_cbrt(lms.y),
        retained_pair_cbrt(lms.z) }, retained_lms_to_oklab);
}

static float retained_oklab_distance_difference(float3 q, float3 old,
    float3 candidate)
{
    return dot(candidate - old, (q - old) + (q - candidate));
}

static float2 retained_precise_distance_axis(float2 q, float2 old,
    float2 candidate)
{
    return retained_pair_mul(retained_pair_add(candidate, -old),
        retained_pair_add(retained_pair_add(q, -old),
            retained_pair_add(q, -candidate)));
}

static bool retained_precise_farther(retained_color_pair q,
    retained_color_pair old, retained_color_pair candidate)
{
    float2 distance = retained_pair_add(retained_pair_add(
        retained_precise_distance_axis(q.x, old.x, candidate.x),
        retained_precise_distance_axis(q.y, old.y, candidate.y)),
        retained_precise_distance_axis(q.z, old.z, candidate.z));
    return distance.x > 0.0f || (distance.x == 0.0f && distance.y > 0.0f);
}

static float2 retained_precise_gap(float2 a, float b)
{
    float2 gap = retained_pair_add(a, float2(-b, 0.0f));
    return gap.x < 0.0f ? -gap : gap;
}

static bool retained_precise_within(float2 gap, float2 limit)
{
    return gap.x < limit.x || (gap.x == limit.x && gap.y <= limit.y);
}
#endif

#if defined(SIXEL_OKLAB_WORKSPACE) || defined(SIXEL_NATIVE_WORKSPACE)
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
#define RETAINED_OKLAB_QUERY(source, x, y) rgbf32_retained_query(source, x, y, \
    dither_parameters, noise, gradient, weights, ignored)
#else
#define RETAINED_OKLAB_QUERY(source, x, y) source
#endif

#if !defined(RGBF32_DELTA_LOOKUP) && !defined(RGBF32_DELTA_PREINDEXED)
static uint retained_oklab_exhaustive(float3 query,
    constant const packed_float3 *palette, uint colors)
{
    float best = INFINITY;
    uint chosen = colors;
    for (uint i = 0; i < colors; ++i) {
        float3 gap = query - float3(palette[i]);
        float distance = dot(gap, gap);
        if (distance < best) {
            best = distance;
            chosen = i;
        }
    }
    return chosen;
}
#endif

static void retained_oklab_publish(uint gid, uint chosen, float3 compare,
    constant rgbf32_delta_params &params, device uchar *indexes,
    device uchar *skip, device const packed_uchar3 *history,
    device const uchar *valid, constant const packed_uchar3 *wire,
    constant const float *levels, device atomic_uint *uncertain,
    constant const uint *thresholds, constant const uint *activity,
    constant const float *levels_low, constant const float2 *linear)
{
    uint x = gid % params.width, y = gid / params.width;
    uint offset = params.origin + y * params.stride + x;
    if (chosen >= params.colors) {
        indexes[gid] = 0;
        skip[gid] = 1;
        atomic_store_explicit(uncertain, 1u, memory_order_relaxed);
        return;
    }
    indexes[gid] = uchar(chosen);
    skip[gid] = 0;
    if (!params.enabled || !valid[offset]) return;
#if defined(SIXEL_NATIVE_WORKSPACE)
    float3 rgb = native_work_to_linear(compare, params.space);
    float3 a = abs(rgb);
    float3 gamma = copysign(select(
        1.055f * powr(a, float3(1.0f / 2.4f)) - 0.055f,
        a * 12.92f, a <= 0.0031308f), rgb);
    if (!all(isfinite(gamma))) return;
#else
    float3 gamma = retained_oklab_to_gamma(compare);
#endif
    uchar3 previous = uchar3(history[offset]);
    float3 old = float3(levels[previous.x], levels[previous.y],
        levels[previous.z]);
    bool uncertain_luma;
    uint threshold = rgbf32_delta_threshold(x, y, params, gamma,
        float3(0x1p-12f), previous, levels, thresholds, activity, true,
        uncertain_luma);
    float3 gap = abs(gamma - old);
    float largest = max(gap.x, max(gap.y, gap.z));
#if defined(SIXEL_NATIVE_WORKSPACE)
    // Near the FP32 transform boundary, let the new color paint. The
    // exact match of emitted registers can still keep without a test.
    const float guard = 0x1p-12f;
    if (largest + guard < levels[threshold]) {
        skip[gid] = 3;
        return;
    }
    uchar3 code = uchar3(wire[chosen]);
    if (all(previous == code)) {
        skip[gid] = 1;
        return;
    }
    float3 paint = float3(levels[code.x], levels[code.y], levels[code.z]);
    float3 direction = paint - old;
    if (dot(direction, (gamma - old) + (gamma - paint)) >=
            -guard * dot(abs(direction), float3(1.0f))) return;

    float3 old_linear(linear[previous.x].x, linear[previous.y].x,
        linear[previous.z].x);
    float3 new_linear(linear[code.x].x, linear[code.y].x,
        linear[code.z].x);
    float3 old_work = native_linear_to_work(old_linear, params.space);
    float3 new_work = native_linear_to_work(new_linear, params.space);
    direction = new_work - old_work;
    if (dot(direction, (compare - old_work) + (compare - new_work)) <
            -guard * dot(abs(direction), float3(1.0f))) skip[gid] = 1;
#else
    bool close_threshold = abs(largest - levels[threshold]) <= 0x1p-16f;
    retained_color_pair precise_gamma;
    if (close_threshold) {
        precise_gamma = retained_oklab_to_gamma_precise(compare);
        float2 limit(levels[threshold], levels_low[threshold]);
        float2 gx = retained_precise_gap(precise_gamma.x, old.x);
        float2 gy = retained_precise_gap(precise_gamma.y, old.y);
        float2 gz = retained_precise_gap(precise_gamma.z, old.z);
        if (retained_precise_within(gx, limit) &&
                retained_precise_within(gy, limit) &&
                retained_precise_within(gz, limit)) {
            skip[gid] = threshold != 0 && (gx.x > 0 || gy.x > 0 || gz.x > 0)
                ? 3 : 1;
            return;
        }
    } else if (largest < levels[threshold]) {
        skip[gid] = any(gap != 0.0f) ? 3 : 1;
        return;
    }
    uchar3 code = uchar3(wire[chosen]);
    if (all(previous == code)) {
        skip[gid] = 1;
        return;
    }
    float3 paint = float3(levels[code.x], levels[code.y], levels[code.z]);
    float d = retained_oklab_distance_difference(gamma, old, paint);
    if (abs(d) <= 0x1p-16f) {
        if (!close_threshold)
            precise_gamma = retained_oklab_to_gamma_precise(compare);
        if (retained_precise_farther(precise_gamma, retained_color_high(old),
                retained_color_high(paint))) return;
    } else if (d > 0.0f) return;

    d = retained_oklab_distance_difference(compare, retained_gamma_to_oklab(old),
        retained_gamma_to_oklab(paint));
    if (abs(d) <= 0x1p-16f) {
        if (retained_precise_farther(retained_color_high(compare),
                retained_gamma_to_oklab_precise(previous, linear),
                retained_gamma_to_oklab_precise(code, linear))) return;
    } else if (d > 0.0f) return;
    skip[gid] = 1;
#endif
}
#endif

/* Accel: DITHER-NONE metal-fp32 */
#if defined(RGBF32_DELTA_PREINDEXED)
kernel void sixel_gpu_palette_rgbf32_fhedt_delta(
#elif defined(RGBF32_DELTA_LOOKUP)
kernel void sixel_gpu_palette_rgbf32_lookup_delta(
#else
kernel void sixel_gpu_palette_rgbf32_none_delta(
#endif
    device const packed_float3 *pixels [[buffer(0)]],
    constant const packed_float3 *palette [[buffer(1)]],
    device uchar *indexes [[buffer(2)]],
    constant rgbf32_delta_params &params [[buffer(3)]],
    device uchar *skip [[buffer(4)]],
    device const packed_uchar3 *history [[buffer(5)]],
    device const uchar *valid [[buffer(6)]],
    constant const packed_uchar3 *wire [[buffer(7)]],
    constant const float *levels [[buffer(8)]],
    device atomic_uint *uncertain [[buffer(9)]],
    constant const uint *thresholds [[buffer(10)]],
#if defined(RGBF32_DELTA_LOOKUP) && !defined(SIXEL_RGBF32_TILE_LOOKUP)
    device const uchar *workspace [[buffer(11)]],
#endif
    constant const uint *activity [[buffer(12)]],
    constant const float *levels_low [[buffer(17)]],
#if defined(RGBF32_DELTA_PREINDEXED)
    device const uchar *solved [[buffer(18)]],
#endif
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    constant uchar *dither_parameters [[buffer(13)]],
    device const float *noise [[buffer(14)]],
    device const uchar *gradient [[buffer(15)]],
    constant const float *weights [[buffer(16)]],
#endif
#if defined(SIXEL_OKLAB_WORKSPACE) || defined(SIXEL_NATIVE_WORKSPACE)
    constant const float2 *linear [[buffer(19)]],
#endif
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    uint2 position [[thread_position_in_grid]],
    uint2 grid_group [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]],
    uint group [[simdgroup_index_in_threadgroup]],
    uint2 local [[thread_position_in_threadgroup]],
    uint2 threads [[threads_per_threadgroup]])
#else
    uint gid [[thread_position_in_grid]])
#endif
{
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    threadgroup uchar candidates[BLOCKCULL_FP32_DIFFUSION_GROUPS][256];
    uint gid = position.x;
    uint second = params.pixels;
    if (params.colors > 32u) {
        uint2 xy = blockcull_fp32_position(grid_group, local.x, threads.x);
        gid = xy.x < params.width && xy.y < params.height
            ? xy.y * params.width + xy.x : params.pixels;
        xy.y += 4u;
        if (xy.x < params.width && xy.y < params.height)
            second = xy.y * params.width + xy.x;
    }
#endif
#if defined(SIXEL_OKLAB_WORKSPACE) || defined(SIXEL_NATIVE_WORKSPACE)
#if defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    float3 ignored;
#endif
#if defined(SIXEL_RGBF32_TILE_LOOKUP)
    float3 q = float3(INFINITY), r = float3(INFINITY);
    float3 source_q = q, source_r = r;
    if (gid < params.pixels) {
        source_q = float3(pixels[gid]);
        q = RETAINED_OKLAB_QUERY(source_q, gid % params.width,
            gid / params.width);
    }
    if (second < params.pixels) {
        source_r = float3(pixels[second]);
        r = RETAINED_OKLAB_QUERY(source_r, second % params.width,
            second / params.width);
    }
    // Padded lanes participate in the signed tile's candidate reduction.
    uint2 index = lookup_rgbf32_tile_pair(q, 0.0f, r, 0.0f, palette,
        params.colors, candidates[group], lane, false);
    if (gid < params.pixels)
        retained_oklab_publish(gid, index.x,
            params.compare_query ? q : source_q,
            params, indexes, skip, history, valid, wire, levels, uncertain,
            thresholds, activity, levels_low, linear);
    if (second < params.pixels)
        retained_oklab_publish(second, index.y,
            params.compare_query ? r : source_r,
            params, indexes, skip, history, valid, wire, levels, uncertain,
            thresholds, activity, levels_low, linear);
#else
    if (gid >= params.pixels) return;
    float3 source = float3(pixels[gid]);
    float3 query = RETAINED_OKLAB_QUERY(source, gid % params.width,
        gid / params.width);
#if defined(RGBF32_DELTA_PREINDEXED)
    uint chosen = solved[gid];
    // Compare the residual-adjusted sample captured by the phase recorder.
    float3 compare = query;
#elif defined(RGBF32_DELTA_LOOKUP)
    uint chosen = lookup_rgbf32(query, palette, params.colors, workspace);
    float3 compare = params.compare_query ? query : source;
#else
    uint chosen = retained_oklab_exhaustive(query, palette, params.colors);
    float3 compare = params.compare_query ? query : source;
#endif
    retained_oklab_publish(gid, chosen, compare, params, indexes, skip,
        history, valid, wire, levels, uncertain, thresholds, activity,
        levels_low, linear);
#endif
#elif defined(SIXEL_RGBF32_TILE_LOOKUP)
    rgbf32_delta_sample a = RETAINED_SAMPLE(gid);
    rgbf32_delta_sample b = RETAINED_SAMPLE(second);
    // Padded and early-keep lanes still participate in the tile reduction.
    uint2 index = lookup_rgbf32_tile_pair(a.query,
        rgbf32_delta_query_bound(a.error), b.query,
        rgbf32_delta_query_bound(b.error), palette, params.colors,
        candidates[group], lane);
    if (gid < params.pixels)
        rgbf32_delta_publish(gid, index.x, a, params, indexes, skip,
            uncertain, wire, levels);
    if (second < params.pixels)
        rgbf32_delta_publish(second, index.y, b, params, indexes, skip,
            uncertain, wire, levels);
#else
    if (gid >= params.pixels) return;
#if defined(RGBF32_DELTA_PREINDEXED)
    uint index = solved[gid];
    if (params.separate_indexes) indexes[gid] = uchar(index);
    if (!params.enabled && index < params.colors) {
        skip[gid] = 0;
        return;
    }
#endif
    rgbf32_delta_sample sample = RETAINED_SAMPLE(gid);
    if (params.allow_omission &&
            (sample.decision == 1 || sample.decision == 3)) {
        indexes[gid] = 0;
        skip[gid] = sample.decision;
        return;
    }
#if defined(RGBF32_DELTA_PREINDEXED)
    // The phase recorder already selected the final register.
#elif defined(RGBF32_DELTA_LOOKUP)
    uint index = lookup_rgbf32_certified(sample.query, palette, params.colors,
        workspace, rgbf32_delta_query_bound(sample.error));
#elif defined(SIXEL_RGBF32_RETAINED_POSITIONAL)
    uint index = rgbf32_retained_exhaustive(sample.query, palette,
        params.colors, rgbf32_delta_query_bound(sample.error));
#else
    uint index = rgbf32_none_index(sample.query, palette, params.colors);
#endif
    rgbf32_delta_publish(gid, index, sample, params, indexes, skip,
        uncertain, wire, levels);
#endif
}
