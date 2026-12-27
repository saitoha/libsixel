/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#include "simd-config.h"
#endif
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "refresh-spatial.h"
#include "refresh-horizontal8.h"
#include "colorspace.h"
#include "frame.h"
#include "pixelformat.h"
#if defined(HAVE_METAL)
#include "gpu-palette.h"
#include "refresh-spatial-metal-float32.h"
#elif defined(HAVE_VULKAN)
#include "gpu-palette.h"
#include "filter-colors-vulkan-float32.h"
#endif
#include "threading.h"
#include "bluenoise_64x64.h"
#include "loader-common.h"
#include "cpu.h"
#include "options.h"

#if SIXEL_SIMD_NEON_A64
#define SIXEL_REFRESH_SPATIAL_NEON 1
#include <arm_neon.h>
#else
#define SIXEL_REFRESH_SPATIAL_NEON 0
#endif
/* GCC and Clang compile the AVX2 passes for their own functions only; the
 * CPU check at run time decides whether they are called. */
#if SIXEL_SIMD_AVX2
#define SIXEL_REFRESH_SPATIAL_AVX2 1
#define SIXEL_REFRESH_SPATIAL_TARGET_AVX2 SIXEL_TARGET_AVX2
#include <immintrin.h>
#else
#define SIXEL_REFRESH_SPATIAL_AVX2 0
#endif

struct sixel_refresh_spatial {
    sixel_allocator_t *allocator;
    sixel_mutex_t mutex;
    sixel_cond_t cond;
    sixel_thread_t thread;
    int width, height, stop, pending, deterministic, queued_valid;
    unsigned char *input, *work, *scratch, *gamma;
    int format;
    sixel_frame_t *input_frame;
#if defined(HAVE_METAL)
    sixel_refresh_spatial_metal_float32_t *metal;
    int metal_disabled;
#endif
    uint64_t queued_frame, completed_frame, cached_frame;
    int completed, cached;
    sixel_refresh_spatial_hooks_t const *hooks;
    uint32_t result[128], snapshot[128];
};

static inline unsigned char
sixel_refresh_spatial_sobel(unsigned char const *above,
    unsigned char const *row, unsigned char const *below,
    int xm, int x, int xp)
{
    int dx, dy, sum;

    dx = -above[xm] - 2 * row[xm] - below[xm]
        + above[xp] + 2 * row[xp] + below[xp];
    dy = above[xm] + 2 * above[x] + above[xp]
        - below[xm] - 2 * below[x] - below[xp];
    sum = (abs(dx) + abs(dy) + 4) / 8;
    return (unsigned char)(sum > 255 ? 255 : sum);
}

#if SIXEL_REFRESH_SPATIAL_NEON
/* Eight interior outputs of the scalar operator: both weighted sums of a
 * derivative are nonnegative, so |dx| is their absolute difference and the
 * total (at most 2040) stays in 16-bit lanes. A rounding shift by 3 is the
 * scalar (sum + 4) / 8, which never exceeds 255. */
/* Accel: REFRESH-SOBEL neon */
static inline uint16x8_t
sixel_refresh_spatial_sobel8(uint8x8_t am, uint8x8_t a, uint8x8_t ap,
    uint8x8_t rm, uint8x8_t rp, uint8x8_t bm, uint8x8_t b, uint8x8_t bp)
{
    uint16x8_t left, right, top, bottom;

    left = vaddq_u16(vaddl_u8(am, bm), vshll_n_u8(rm, 1));
    right = vaddq_u16(vaddl_u8(ap, bp), vshll_n_u8(rp, 1));
    top = vaddq_u16(vaddl_u8(am, ap), vshll_n_u8(a, 1));
    bottom = vaddq_u16(vaddl_u8(bm, bp), vshll_n_u8(b, 1));
    return vaddq_u16(vabdq_u16(right, left), vabdq_u16(top, bottom));
}

/* Accel: REFRESH-SOBEL neon */
static int
sixel_refresh_spatial_sobel_neon(unsigned char const *above,
    unsigned char const *row, unsigned char const *below,
    unsigned char *out, int x, int end)
{
    uint8x16_t am, a, ap, rm, rp, bm, b, bp;
    uint16x8_t low, high;

    for (; x + 16 <= end; x += 16) {
        am = vld1q_u8(above + x - 1);
        a = vld1q_u8(above + x);
        ap = vld1q_u8(above + x + 1);
        rm = vld1q_u8(row + x - 1);
        rp = vld1q_u8(row + x + 1);
        bm = vld1q_u8(below + x - 1);
        b = vld1q_u8(below + x);
        bp = vld1q_u8(below + x + 1);
        low = sixel_refresh_spatial_sobel8(vget_low_u8(am), vget_low_u8(a),
            vget_low_u8(ap), vget_low_u8(rm), vget_low_u8(rp),
            vget_low_u8(bm), vget_low_u8(b), vget_low_u8(bp));
        high = sixel_refresh_spatial_sobel8(vget_high_u8(am),
            vget_high_u8(a), vget_high_u8(ap), vget_high_u8(rm),
            vget_high_u8(rp), vget_high_u8(bm), vget_high_u8(b),
            vget_high_u8(bp));
        vst1q_u8(out + x, vcombine_u8(vrshrn_n_u16(low, 3),
            vrshrn_n_u16(high, 3)));
    }
    return x;
}
#endif

#if SIXEL_REFRESH_SPATIAL_AVX2
/* Y' of 32 pixels at a time, as the scalar loop: the weighted sum plus 128
 * is at most 65408, so it stays in 16-bit lanes. Each 128-bit lane holds 16
 * pixels; shuffles split their 48 bytes into channel planes, and the final
 * pack restores pixel order lane by lane. Returns the pixels done. */
/* Accel: REFRESH-LUMA avx2 */
static SIXEL_REFRESH_SPATIAL_TARGET_AVX2 size_t
sixel_refresh_spatial_luma_avx2(unsigned char const *rgb,
    unsigned char *luma, size_t n)
{
    signed char shuffle[3][3][16];
    __m256i mask[3][3];
    __m256i weight[3];
    __m256i zero, round, v[3], plane[3], low, high;
    size_t p;
    int c, k, i;

    /* Byte i of block k goes to lane (3k*16 + i - c) / 3 of plane c. */
    memset(shuffle, 0x80, sizeof(shuffle));
    for (c = 0; c < 3; ++c) {
        for (k = 0; k < 3; ++k) {
            for (i = 0; i < 16; ++i) {
                if ((k * 16 + i) % 3 == c) {
                    shuffle[c][k][(k * 16 + i) / 3] = (signed char)i;
                }
            }
            mask[c][k] = _mm256_broadcastsi128_si256(
                _mm_loadu_si128((__m128i const *)shuffle[c][k]));
        }
    }
    weight[0] = _mm256_set1_epi16(54);
    weight[1] = _mm256_set1_epi16(183);
    weight[2] = _mm256_set1_epi16(19);
    round = _mm256_set1_epi16(128);
    zero = _mm256_setzero_si256();
    for (p = 0; p + 32 <= n; p += 32) {
        for (k = 0; k < 3; ++k) {
            v[k] = _mm256_inserti128_si256(_mm256_castsi128_si256(
                _mm_loadu_si128((__m128i const *)(rgb + p * 3 + k * 16))),
                _mm_loadu_si128((__m128i const *)(rgb + p * 3 + 48
                                                  + k * 16)), 1);
        }
        for (c = 0; c < 3; ++c) {
            plane[c] = _mm256_or_si256(_mm256_or_si256(
                _mm256_shuffle_epi8(v[0], mask[c][0]),
                _mm256_shuffle_epi8(v[1], mask[c][1])),
                _mm256_shuffle_epi8(v[2], mask[c][2]));
        }
        low = round;
        high = round;
        for (c = 0; c < 3; ++c) {
            low = _mm256_add_epi16(low, _mm256_mullo_epi16(
                _mm256_unpacklo_epi8(plane[c], zero), weight[c]));
            high = _mm256_add_epi16(high, _mm256_mullo_epi16(
                _mm256_unpackhi_epi8(plane[c], zero), weight[c]));
        }
        _mm256_storeu_si256((__m256i *)(luma + p), _mm256_packus_epi16(
            _mm256_srli_epi16(low, 8), _mm256_srli_epi16(high, 8)));
    }
    return p;
}

/* Sixteen interior outputs of the scalar operator in 16-bit lanes; both
 * weighted sums of a derivative are nonnegative, so |dx| is their larger
 * minus their smaller, and the total is at most 2040. Store bytes directly:
 * MinGW GCC can use an aligned AVX store to a 256-bit return slot that the
 * caller aligned to only 16 bytes. */
/* Accel: REFRESH-SOBEL avx2 */
static SIXEL_REFRESH_SPATIAL_TARGET_AVX2 void
sixel_refresh_spatial_sobel16_avx2(unsigned char const *above,
    unsigned char const *row, unsigned char const *below, unsigned char *out)
{
    __m256i am, a, ap, rm, rp, bm, b, bp;
    __m256i left, right, top, bottom, sum;

    am = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(above - 1)));
    a = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(above)));
    ap = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(above + 1)));
    rm = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(row - 1)));
    rp = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(row + 1)));
    bm = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(below - 1)));
    b = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(below)));
    bp = _mm256_cvtepu8_epi16(
        _mm_loadu_si128((__m128i const *)(below + 1)));
    left = _mm256_add_epi16(_mm256_add_epi16(am, bm),
        _mm256_slli_epi16(rm, 1));
    right = _mm256_add_epi16(_mm256_add_epi16(ap, bp),
        _mm256_slli_epi16(rp, 1));
    top = _mm256_add_epi16(_mm256_add_epi16(am, ap),
        _mm256_slli_epi16(a, 1));
    bottom = _mm256_add_epi16(_mm256_add_epi16(bm, bp),
        _mm256_slli_epi16(b, 1));
    sum = _mm256_add_epi16(
        _mm256_sub_epi16(_mm256_max_epu16(left, right),
                         _mm256_min_epu16(left, right)),
        _mm256_sub_epi16(_mm256_max_epu16(top, bottom),
                         _mm256_min_epu16(top, bottom)));
    /* (sum + 4) / 8 never exceeds 255. */
    sum = _mm256_srli_epi16(_mm256_add_epi16(sum, _mm256_set1_epi16(4)), 3);
    _mm_storeu_si128((__m128i *)out, _mm_packus_epi16(
        _mm256_castsi256_si128(sum), _mm256_extracti128_si256(sum, 1)));
}

static SIXEL_REFRESH_SPATIAL_TARGET_AVX2 int
sixel_refresh_spatial_sobel_avx2(unsigned char const *above,
    unsigned char const *row, unsigned char const *below,
    unsigned char *out, int x, int end)
{
    for (; x + 16 <= end; x += 16) {
        sixel_refresh_spatial_sobel16_avx2(above + x, row + x, below + x,
            out + x);
    }
    return x;
}

/* Full 4x4 tiles of one tile row, eight at a time: (sum + 8) / 16 as the
 * scalar loop computes for a count of 16. Returns the tiles done. */
/* Accel: REFRESH-COARSE avx2 */
static SIXEL_REFRESH_SPATIAL_TARGET_AVX2 int
sixel_refresh_spatial_coarse_avx2(unsigned char const *fine, int w,
    unsigned char *out, int tiles)
{
    __m256i ones8, ones16, round, pairs, sums;
    __m128i packed;
    int x, j;

    ones8 = _mm256_set1_epi8(1);
    ones16 = _mm256_set1_epi16(1);
    round = _mm256_set1_epi32(8);
    for (x = 0; x + 8 <= tiles; x += 8) {
        pairs = _mm256_setzero_si256();
        for (j = 0; j < 4; ++j) {
            pairs = _mm256_add_epi16(pairs, _mm256_maddubs_epi16(
                _mm256_loadu_si256((__m256i const *)(fine
                    + (size_t)j * w + (size_t)x * 4)), ones8));
        }
        sums = _mm256_srli_epi32(_mm256_add_epi32(
            _mm256_madd_epi16(pairs, ones16), round), 4);
        /* Lane 0 holds tiles 0-3, lane 1 tiles 4-7. */
        sums = _mm256_packus_epi16(_mm256_packus_epi32(sums, sums),
            _mm256_setzero_si256());
        packed = _mm_unpacklo_epi32(_mm256_castsi256_si128(sums),
            _mm256_extracti128_si256(sums, 1));
        _mm_storel_epi64((__m128i *)(out + x), packed);
    }
    return x;
}
#endif

/* Average magnitudes, not signed derivatives: opposite edges must not
 * cancel. Y' uses integer Rec.709 weights and is not physical luminance.
 * The separable 9-tap box at quarter resolution covers about 36 pixels. */
void
sixel_refresh_spatial_build(unsigned char const *rgb, int w, int h,
    unsigned char *scratch, uint32_t activity[128])
{
    unsigned char *luma, *fine, *coarse, *blur, *out;
    unsigned char const *above, *row, *below;
    size_t n, p, q;
    int sw, sh, x, y, xx, yy, ym, yp;
    int i, j, sum, count, gx, gy, x0, x1, y0, y1;
#if SIXEL_REFRESH_SPATIAL_NEON
    int neon;
#endif
#if SIXEL_REFRESH_SPATIAL_AVX2
    int avx2;
#endif

#if SIXEL_REFRESH_SPATIAL_NEON
    neon = sixel_cpu_simd_level() == SIXEL_SIMD_LEVEL_NEON;
#endif
#if SIXEL_REFRESH_SPATIAL_AVX2
    avx2 = sixel_cpu_simd_level() == SIXEL_SIMD_LEVEL_AVX2;
#endif

    n = (size_t)w * h;
    sw = (w + 3) / 4;
    sh = (h + 3) / 4;
    luma = scratch;
    fine = luma + n;
    coarse = fine + n;
    blur = coarse + (size_t)sw * sh;
    p = 0;
#if SIXEL_REFRESH_SPATIAL_AVX2
    if (avx2)
        p = sixel_refresh_spatial_luma_avx2(rgb, luma, n);
#endif
    for (; p < n; ++p)
        luma[p] = (unsigned char)((54u * rgb[p * 3] +
            183u * rgb[p * 3 + 1] + 19u * rgb[p * 3 + 2] + 128u) >> 8);
    /* Edge columns clamp their neighbours; the interior needs no clamp,
     * so its loop is straight-line and vectorizes. */
    for (y = 0; y < h; ++y) {
        ym = y ? y - 1 : y;
        yp = y + 1 < h ? y + 1 : y;
        above = luma + (size_t)ym * w;
        row = luma + (size_t)y * w;
        below = luma + (size_t)yp * w;
        out = fine + (size_t)y * w;
        out[0] = sixel_refresh_spatial_sobel(above, row, below, 0, 0,
            w > 1 ? 1 : 0);
        x = 1;
#if SIXEL_REFRESH_SPATIAL_NEON
        if (neon)
            x = sixel_refresh_spatial_sobel_neon(above, row, below, out, x,
                w - 1);
#endif
#if SIXEL_REFRESH_SPATIAL_AVX2
        if (avx2)
            x = sixel_refresh_spatial_sobel_avx2(above, row, below, out, x,
                w - 1);
#endif
        for (; x < w - 1; ++x)
            out[x] = sixel_refresh_spatial_sobel(above, row, below,
                x - 1, x, x + 1);
        if (w > 1)
            out[w - 1] = sixel_refresh_spatial_sobel(above, row, below,
                w - 2, w - 1, w - 1);
    }
    /* The origin of every tile is inside the image, even at an edge. */
    for (y = 0; y < sh; ++y) {
        x = 0;
#if SIXEL_REFRESH_SPATIAL_AVX2
        /* Tiles whose four rows and columns are all inside the image. */
        if (avx2 && y * 4 + 3 < h)
            x = sixel_refresh_spatial_coarse_avx2(fine + (size_t)y * 4 * w,
                w, coarse + (size_t)y * sw, w / 4);
#endif
        for (; x < sw; ++x) {
            sum = 0;
            count = 0;
            j = 0;
            do {
                i = 0;
                do {
                    sum += fine[(size_t)(y * 4 + j)*w + x * 4 + i];
                    ++count;
                } while (++i < 4 && x * 4 + i < w);
            } while (++j < 4 && y * 4 + j < h);
            coarse[(size_t)y * sw + x] = (unsigned char)
                ((sum + count / 2) / count);
        }
    }
    /* Only taps within four samples of an edge clamp; the interior of
     * each pass is straight-line and vectorizes, as above. */
    for (y = 0; y < sh; ++y) {
        row = coarse + (size_t)y * sw;
        out = blur + (size_t)y * sw;
        for (x = 0; x < sw; ++x) {
            if (x == 4 && sw > 8) {
                for (; x < sw - 4; ++x)
                    out[x] = (unsigned char)((row[x - 4] + row[x - 3] +
                        row[x - 2] + row[x - 1] + row[x] + row[x + 1] +
                        row[x + 2] + row[x + 3] + row[x + 4] + 4) / 9);
            }
            sum = 0;
            for (i = -4; i <= 4; ++i) {
                xx = x + i < 0 ? 0 : x + i >= sw ? sw - 1 : x + i;
                sum += row[xx];
            }
            out[x] = (unsigned char)((sum + 4)/9);
        }
    }
    for (y = 0; y < sh; ++y) {
        out = coarse + (size_t)y * sw;
        if (y >= 4 && y + 4 < sh) {
            row = blur + (size_t)(y - 4) * sw;
            for (x = 0; x < sw; ++x)
                out[x] = (unsigned char)((row[x] + row[x + sw] +
                    row[x + 2 * (size_t)sw] + row[x + 3 * (size_t)sw] +
                    row[x + 4 * (size_t)sw] + row[x + 5 * (size_t)sw] +
                    row[x + 6 * (size_t)sw] + row[x + 7 * (size_t)sw] +
                    row[x + 8 * (size_t)sw] + 4) / 9);
            continue;
        }
        for (x = 0; x < sw; ++x) {
            sum = 0;
            for (j = -4; j <= 4; ++j) {
                yy = y + j < 0 ? 0 : y + j >= sh ? sh - 1 : y + j;
                sum += blur[(size_t)yy * sw + x];
            }
            out[x] = (unsigned char)((sum + 4)/9);
        }
    }
    /* A fixed 64x64 classification bounds publication/upload to 512 bytes.
     * Take the minimum over each cell, so one busy corner cannot classify
     * its entire cell as textured. Blur can still spread across boundaries. */
    memset(activity, 0, 128u * sizeof(*activity));
    for (gy = 0; gy < 64; ++gy) {
        y0 = (int)((size_t)gy * sh / 64);
        y1 = (int)((size_t)(gy + 1)*sh / 64);
        if (y1 == y0) y1 = y0 + 1;
        for (gx = 0; gx < 64; ++gx) {
            x0 = (int)((size_t)gx * sw / 64);
            x1 = (int)((size_t)(gx + 1)*sw / 64);
            if (x1 == x0) x1 = x0 + 1;
            sum = 255;
            for (y = y0; y < y1; ++y) {
                for (x = x0; x < x1; ++x) {
                    q = (size_t)y * sw + x;
                    if (coarse[q] < sum) sum = coarse[q];
                }
            }
            p = (size_t)gy * 64 + gx;
            if (sum >= 8) activity[p / 32] |= (uint32_t)1 << (p % 32);
        }
    }
}

void
sixel_refresh_spatial_apply(sixel_delta_residual_t *schedule,
    uint32_t const activity[128], unsigned int period, unsigned int strength,
    unsigned int const *band_periods)
{
    unsigned int x, y, cycle, low_cycles, mid_cycles, level, flags;
    unsigned int low_due, mid_due;
    int extend_middle;
    size_t cell;
    uint64_t frame, cycle_index;

    frame = schedule->refresh_next_frame;
    if (!frame || !period || !strength || strength > 4) return;
    extend_middle = strength >= 3;
    low_cycles = band_periods != NULL ? band_periods[0] / period : 8u;
    mid_cycles = band_periods != NULL ? band_periods[1] / period : 4u;
    low_cycles *= strength == 2 ? 4u : 2u;
    mid_cycles *= 2u;
    /* Deadlines share their phase within the shortest band period.
     * Extend the coarse cycle without moving that spatial phase. */
    cycle_index = (frame - 1u) / period;
    low_due = (unsigned int)(cycle_index % low_cycles);
    mid_due = (unsigned int)(cycle_index % mid_cycles);
    schedule->mask.tiled = strength == 4 ? 3u : 2u;
    memcpy(schedule->mask.cells, activity, sizeof(schedule->mask.cells));
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            cell = (size_t)y * 64 + x;
            level = schedule->mask.levels[cell];
            if (level != 4u && (!extend_middle || level != 8u)) continue;
            /* Extend deadlines on the same cycle used by A1. A separate
             * cycle can shorten deadlines or split a horizontal8 group. */
            if (schedule->refresh_mask == SIXEL_REFRESH_MASK_HORIZONTAL8) {
                cycle = sixel_refresh_h8_cycle[sixel_refresh_h8_cell(x, y,
                    schedule->refresh_next_origin_x,
                    schedule->refresh_next_origin_y)];
            } else {
                cycle = sixel_bn64[
                    ((y + (unsigned)schedule->refresh_next_origin_y + 43u)
                        & 63u)*64u +
                    ((x + (unsigned)schedule->refresh_next_origin_x + 11u)
                        & 63u)] >> 2;
            }
            flags = 0;
            if (level == 4u && low_due != cycle % low_cycles)
                flags = 128u;
            /* A due 5..8 deadline must stay at 4. Otherwise the 9..16
             * deadline can be deferred on alternate middle-band cycles. */
            if (extend_middle && (level == 8u || flags != 0u) &&
                    mid_due != cycle % mid_cycles)
                flags |= 64u;
            schedule->mask.levels[cell] = (unsigned char)(level | flags);
        }
    }
}

static void
sixel_refresh_spatial_copy(unsigned char *, void const *, size_t, int);

static void
sixel_refresh_spatial_named_rgb(unsigned char *dest, float const *source,
    size_t pixels, int space)
{
    double in[3], out[3], value;
    size_t i;
    int c;

    for (i = 0; i < pixels; ++i) {
        for (c = 0; c < 3; ++c) in[c] = source[3u * i + c];
        if (!sixel_color_convert(out, in, space, SIXEL_COLORSPACE_SRGB)) {
            memset(dest + 3u * i, 0, 3);
            continue;
        }
        for (c = 0; c < 3; ++c) {
            value = out[c] * 255.0;
            dest[3u * i + c] = !(value > 0.0) ? 0u :
                value >= 255.0 ? 255u : (unsigned char)(value + 0.5);
        }
    }
}

static void
sixel_refresh_spatial_work(sixel_refresh_spatial_t *state,
    sixel_frame_t *frame, uint32_t result[128])
{
    void const *pixels;
    int space;
#if defined(HAVE_METAL)
    SIXELSTATUS status;
#endif

    if (frame != NULL) {
#if defined(HAVE_METAL)
        if (!state->metal_disabled) {
            status = sixel_refresh_spatial_metal_float32_build(&state->metal,
                frame, result);
            if (status == SIXEL_OK) return;
            state->metal_disabled = status == SIXEL_FEATURE_ERROR;
        }
#endif
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
        pixels = state->work;
        space = sixel_pixelformat_get_colorspace(state->format);
        if (sixel_refresh_vulkan_float32(pixels, state->width,
                state->height, space, result) == SIXEL_OK) return;
#else
        pixels = sixel_frame_get_pixels(frame);
#endif
    } else {
        pixels = state->work;
    }
    if (state->format != SIXEL_PIXELFORMAT_RGB888 &&
            state->format != SIXEL_PIXELFORMAT_RGBFLOAT32) {
        space = sixel_pixelformat_get_colorspace(state->format);
        sixel_refresh_spatial_named_rgb(state->gamma, pixels,
            (size_t)state->width * state->height, space);
        pixels = state->gamma;
    } else if (frame != NULL) {
        sixel_refresh_spatial_copy(state->gamma, pixels,
            (size_t)state->width * state->height * 3u, 1);
        pixels = state->gamma;
    }
    sixel_refresh_spatial_build(pixels, state->width, state->height,
        state->scratch, result);
}

static int
sixel_refresh_spatial_worker(void *opaque)
{
    sixel_refresh_spatial_t *state;
    sixel_frame_t *input_frame;
    unsigned char *swap;
    uint32_t result[128];
    uint64_t frame;

    state = opaque;
    sixel_mutex_lock(&state->mutex);
    for (;;) {
        while (!state->pending && !state->stop)
            sixel_cond_wait(&state->cond, &state->mutex);
        if (state->stop) break;
        swap = state->work;
        state->work = state->input;
        state->input = swap;
        frame = state->queued_frame;
        input_frame = state->input_frame;
        state->input_frame = NULL;
        state->pending = 0;
        sixel_mutex_unlock(&state->mutex);
        if (state->hooks && state->hooks->before)
            state->hooks->before(state->hooks->context, frame);
        sixel_refresh_spatial_work(state, input_frame, result);
        sixel_frame_unref(input_frame);
        sixel_mutex_lock(&state->mutex);
        memcpy(state->result, result, sizeof(result));
        state->completed_frame = frame;
        state->completed = 1;
        if (state->deterministic)
            sixel_cond_broadcast(&state->cond);
        sixel_mutex_unlock(&state->mutex);
        if (state->hooks && state->hooks->published)
            state->hooks->published(state->hooks->context, frame);
        sixel_mutex_lock(&state->mutex);
    }
    sixel_mutex_unlock(&state->mutex);
    return 0;
}

void
sixel_refresh_spatial_free(sixel_refresh_spatial_t *state)
{
    if (state == NULL) return;
    sixel_mutex_lock(&state->mutex);
    state->stop = 1;
    sixel_cond_signal(&state->cond);
    sixel_mutex_unlock(&state->mutex);
    sixel_thread_join(&state->thread);
    sixel_frame_unref(state->input_frame);
#if defined(HAVE_METAL)
    sixel_refresh_spatial_metal_float32_free(state->metal);
#endif
    sixel_allocator_free(state->allocator, state->gamma);
    sixel_cond_destroy(&state->cond);
    sixel_mutex_destroy(&state->mutex);
    sixel_allocator_free(state->allocator, state->input);
    sixel_allocator_free(state->allocator, state->work);
    sixel_allocator_free(state->allocator, state->scratch);
    sixel_allocator_free(state->allocator, state);
}

#if SIXEL_REFRESH_SPATIAL_NEON
/* Accel: REFRESH-SNAPSHOT neon */
static uint32x4_t
sixel_refresh_spatial_round_float_neon(float32x4_t sample)
{
    float64x2_t a, b, zero, ceiling;

    zero = vdupq_n_f64(0.0);
    ceiling = vdupq_n_f64(255.0);
    a = vmulq_n_f64(vcvt_f64_f32(vget_low_f32(sample)), 255.0);
    b = vmulq_n_f64(vcvt_high_f64_f32(sample), 255.0);
    /* A failed positive comparison also maps NaNs to zero, as in scalar. */
    a = vminq_f64(vbslq_f64(vcgtq_f64(a, zero), a, zero), ceiling);
    b = vminq_f64(vbslq_f64(vcgtq_f64(b, zero), b, zero), ceiling);
    return vcombine_u32(vmovn_u64(vcvtaq_u64_f64(a)),
                        vmovn_u64(vcvtaq_u64_f64(b)));
}
#endif

/* Quantize only the activity snapshot to the Sobel operator's RGB8
 * contract. The comparison and palette lookup keep their FP32 samples. */
/* Accel: REFRESH-SNAPSHOT neon */
static void
sixel_refresh_spatial_copy(unsigned char *dest, void const *source,
    size_t bytes, int float32)
{
    float const *rgb;
    double value;
    size_t i;

    if (!float32) {
        memcpy(dest, source, bytes);
        return;
    }
    rgb = source;
    i = 0;
#if SIXEL_REFRESH_SPATIAL_NEON
    /* Round in binary64 so conversion matches the scalar snapshot, even
     * for FP32 values immediately above or below a half-code boundary. */
    for (; bytes - i >= 8; i += 8) {
        vst1_u8(dest + i, vmovn_u16(vcombine_u16(
            vmovn_u32(sixel_refresh_spatial_round_float_neon(
                vld1q_f32(rgb + i))),
            vmovn_u32(sixel_refresh_spatial_round_float_neon(
                vld1q_f32(rgb + i + 4))))));
    }
#endif
    for (; i < bytes; ++i) {
        value = (double)rgb[i] * 255.0;
        dest[i] = !(value > 0.0) ? 0u : value >= 255.0 ? 255u
            : (unsigned char)(value + 0.5);
    }
}

/* Borrow an immutable resident frame through the worker's completion.
 * Nonresident native frames carry their FP32 snapshot to the worker so
 * conversion into gamma sRGB never blocks the presentation worker. */
static int
sixel_refresh_spatial_submit(sixel_refresh_spatial_t *state,
    void const *pixels, sixel_frame_t *frame, uint64_t sequence)
{
    size_t bytes;
    int named;

#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    /* The caller may reuse borrowed pixels as soon as playback drains.
     * Keep both worker slots large enough for a later policy switch. */
    bytes = (size_t)state->width * state->height * 3u;
    named = state->format != SIXEL_PIXELFORMAT_RGB888;
    if (!state->input) {
        state->input = sixel_allocator_malloc(state->allocator,
            named ? bytes * sizeof(float) : bytes);
        if (!state->input) return 0;
    }
    if (!frame && state->format == SIXEL_PIXELFORMAT_RGBFLOAT32)
        sixel_refresh_spatial_copy(state->input, pixels, bytes, 1);
    else
        memcpy(state->input, pixels, named ? bytes * sizeof(float) : bytes);
#else
    if (frame == NULL) {
        named = state->format != SIXEL_PIXELFORMAT_RGB888 &&
            state->format != SIXEL_PIXELFORMAT_RGBFLOAT32;
        bytes = (size_t)state->width * state->height * 3u;
        if (state->input == NULL) {
            state->input = sixel_allocator_malloc(state->allocator,
                named ? bytes * sizeof(float) : bytes);
            if (state->input == NULL) return 0;
        }
        if (named)
            memcpy(state->input, pixels, bytes * sizeof(float));
        else
            sixel_refresh_spatial_copy(state->input, pixels, bytes,
                state->format == SIXEL_PIXELFORMAT_RGBFLOAT32);
    }
#endif
    if (frame != NULL) sixel_frame_ref(frame);
    sixel_frame_unref(state->input_frame);
    state->input_frame = frame;
    state->queued_frame = sequence;
    state->queued_valid = 1;
    state->pending = 1;
    return 1;
}

static SIXELSTATUS
sixel_refresh_spatial_new(sixel_refresh_spatial_t **out,
    sixel_allocator_t *allocator, void const *rgb, int format,
    sixel_frame_t *native, int w, int h, uint64_t frame,
    sixel_refresh_spatial_hooks_t const *hooks)
{
    sixel_refresh_spatial_t *state;
    size_t n, coarse_pixels;
    SIXELSTATUS status;

    *out = NULL;
    if (w <= 0 || h <= 0 || w > 100000 || h > 100000 ||
            (size_t)w > SIZE_MAX / (size_t)h / 12u) return SIXEL_BAD_ARGUMENT;
    n = (size_t)w * h;
    coarse_pixels = (size_t)((w + 3)/4)*((h + 3)/4);
    state = sixel_allocator_calloc(allocator, 1, sizeof(*state));
    if (state == NULL) return SIXEL_BAD_ALLOCATION;
    state->allocator = allocator;
    state->hooks = hooks;
    /* Test-only reproducibility is sampled once per producer lifetime. */
    state->deterministic =
        sixel_test_environment_refresh_spatial_deterministic();
    state->width = w;
    state->height = h;
    state->format = format;
    status = sixel_mutex_init(&state->mutex);
    if (status != SIXEL_OK) goto fail_state;
    status = sixel_cond_init(&state->cond);
    if (status != SIXEL_OK) goto fail_mutex;
    if (format != SIXEL_PIXELFORMAT_RGB888)
        state->gamma = sixel_allocator_malloc(allocator, n * 3u);
    state->scratch = sixel_allocator_malloc(allocator,
        n * 2 + coarse_pixels * 2);
    if (state->scratch == NULL ||
            (format != SIXEL_PIXELFORMAT_RGB888 && state->gamma == NULL)) {
        status = SIXEL_BAD_ALLOCATION;
        goto fail_buffers;
    }
    /* Queue the first due frame before the worker can take the mutex.
     * The worker checks pending on entry, so no wakeup is needed. */
    if (frame % 4u == 0u &&
            !sixel_refresh_spatial_submit(state, rgb, native, frame)) {
        status = SIXEL_BAD_ALLOCATION;
        goto fail_buffers;
    }
    status = sixel_thread_create(&state->thread,
        sixel_refresh_spatial_worker, state);
    if (status != SIXEL_OK) goto fail_buffers;
    *out = state;
    return SIXEL_OK;
fail_buffers:
    sixel_frame_unref(state->input_frame);
    sixel_allocator_free(allocator, state->gamma);
    sixel_allocator_free(allocator, state->input);
    sixel_allocator_free(allocator, state->work);
    sixel_allocator_free(allocator, state->scratch);
    sixel_cond_destroy(&state->cond);
fail_mutex:
    sixel_mutex_destroy(&state->mutex);
fail_state:
    sixel_allocator_free(allocator, state);
    return status;
}

static SIXELSTATUS
sixel_refresh_spatial_prepare_input(sixel_refresh_spatial_t **owner,
    sixel_allocator_t *allocator, void const *rgb, int format,
    sixel_frame_t *native,
    sixel_delta_residual_t *schedule, unsigned int period,
    unsigned int strength, unsigned int const *band_periods,
    sixel_refresh_spatial_hooks_t const *hooks)
{
    sixel_refresh_spatial_t *state;
    uint64_t frame;
    int used, queued;
    SIXELSTATUS status;

    frame = schedule->refresh_next_frame;
    state = *owner;
    /* Drain only at lifecycle boundaries. This prevents any old geometry,
     * seek epoch or in-flight result from being published in the new epoch. */
    if (state != NULL && (frame == 0 || state->format != format ||
            state->width != schedule->mask.width ||
            state->height != schedule->mask.height)) {
        sixel_refresh_spatial_free(state);
        state = NULL;
        *owner = NULL;
    }
    queued = 0;
    if (state == NULL) {
        status = sixel_refresh_spatial_new(owner, allocator, rgb, format,
            native, schedule->mask.width, schedule->mask.height, frame, hooks);
        if (status != SIXEL_OK) return status;
        state = *owner;
        queued = frame % 4u == 0u;
    } else if (state->deterministic) {
        /* Consume each submitted map at the following frame boundary.
         * Waiting releases the mutex so the producer can publish it. */
        sixel_mutex_lock(&state->mutex);
        while (state->queued_valid && frame > state->queued_frame &&
                (!state->completed ||
                 state->completed_frame != state->queued_frame))
            sixel_cond_wait(&state->cond, &state->mutex);
        if (state->completed) {
            memcpy(state->snapshot, state->result, sizeof(state->snapshot));
            state->cached_frame = state->completed_frame;
            state->cached = 1;
        }
        if (frame % 4u == 0u &&
                sixel_refresh_spatial_submit(state, rgb, native, frame)) {
            queued = 1;
            sixel_cond_signal(&state->cond);
        }
        sixel_mutex_unlock(&state->mutex);
    } else if (sixel_mutex_trylock(&state->mutex)) {
        /* Ongoing submission and snapshot publication are opportunistic.
         * The worker releases the lock while computing from its input. */
        if (state->completed) {
            memcpy(state->snapshot, state->result, sizeof(state->snapshot));
            state->cached_frame = state->completed_frame;
            state->cached = 1;
        }
        if (frame % 4u == 0u &&
                sixel_refresh_spatial_submit(state, rgb, native, frame)) {
            queued = 1;
            sixel_cond_signal(&state->cond);
        }
        sixel_mutex_unlock(&state->mutex);
    }
    used = frame && state->cached && frame > state->cached_frame &&
        frame - state->cached_frame <= 8u;
    if (used)
        sixel_refresh_spatial_apply(schedule, state->snapshot, period,
            strength, band_periods);
    sixel_trace_topic_message("delta_refresh",
        "LSXGRAD1|frame=%llu|map=%llu|used=%d|queued=%d|strength=%u",
        (unsigned long long)frame,
        (unsigned long long)(state->cached ? state->cached_frame : 0u),
        used, queued, strength);
    return SIXEL_OK;
}

SIXELSTATUS
sixel_refresh_spatial_prepare(sixel_refresh_spatial_t **state,
    sixel_allocator_t *allocator, void const *rgb, int float32,
    sixel_delta_residual_t *schedule, unsigned int period,
    unsigned int strength, unsigned int const *band_periods,
    sixel_refresh_spatial_hooks_t const *hooks)
{
    return sixel_refresh_spatial_prepare_input(state, allocator, rgb,
        float32 ? SIXEL_PIXELFORMAT_RGBFLOAT32 : SIXEL_PIXELFORMAT_RGB888,
        NULL, schedule, period, strength, band_periods, hooks);
}

SIXELSTATUS
sixel_refresh_spatial_prepare_frame(sixel_refresh_spatial_t **state,
    sixel_allocator_t *allocator, sixel_frame_t *frame, int gpu_policy,
    sixel_delta_residual_t *schedule, unsigned int period,
    unsigned int strength, unsigned int const *band_periods)
{
    sixel_frame_t *native;
    void const *pixels;
    int format;

    native = NULL;
    pixels = sixel_frame_get_pixels(frame);
    format = sixel_frame_format(frame);
#if defined(HAVE_METAL)
    if ((gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            SIXEL_WORKFORMAT_IS_FLOAT32(format) &&
            sixel_frame_metal_pixels(frame, pixels) != NULL)
        native = frame;
#elif defined(HAVE_VULKAN)
    if ((gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            SIXEL_WORKFORMAT_IS_FLOAT32(format))
        native = frame;
#else
    (void)gpu_policy;
#endif
    return sixel_refresh_spatial_prepare_input(state, allocator, pixels,
        format, native, schedule, period, strength, band_periods, NULL);
}
