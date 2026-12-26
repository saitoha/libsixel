/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2021-2025 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2016 Hayaki Saito
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#include "simd-config.h"
#endif

/* STDC_HEADERS */
#include <stdlib.h>
#include <float.h>

#if HAVE_ERRNO_H
# include <errno.h>
#endif  /* HAVE_ERRNO_H */
#if HAVE_LIMITS_H
# include <limits.h>
#endif  /* HAVE_LIMITS_H */
#if HAVE_STRING_H
# include <string.h>
#endif  /* HAVE_STRING_H */
#if HAVE_STDINT_H
# include <stdint.h>
#endif  /* HAVE_STDINT_H */

#if HAVE_MATH_H
# define _USE_MATH_DEFINES  /* for MSVC */
# include <math.h>
#endif  /* HAVE_MATH_H */
#ifndef M_PI
# define M_PI 3.14159265358979323846
#endif

#include <sixel.h>
#include "pixelformat.h"

#include "cpu.h"
#include "timeline-logger.h"
#include "compat_stub.h"
#include "scale.h"
#include "gpu-ycbcr.h"
#include "threading.h"
#include "options.h"

#if SIXEL_ENABLE_THREADS
# include <6cells.h>
#endif

#if defined(__GNUC__) && defined(__i386__)
/*
 * i386 callers may enter with only 4- or 8-byte stack alignment. Force
 * realignment for SSE2-heavy routines to avoid movaps spills to unaligned
 * stack slots when SIMD is enabled via SIXEL_SIMD_LEVEL. Mark affected
 * functions noinline so the prologue that performs realignment is not
 * dropped by inlining.
 */
# define SIXEL_ALIGN_STACK __attribute__((force_align_arg_pointer))
# define SIXEL_NO_INLINE __attribute__((noinline))
#else
# define SIXEL_ALIGN_STACK
# define SIXEL_NO_INLINE
#endif

#if defined(HAVE_IMMINTRIN_H) && \
    (defined(__x86_64__) || defined(_M_X64) || defined(__i386) || \
     defined(_M_IX86))
# define SIXEL_HAS_X86_INTRIN 1
# include <immintrin.h>
#endif

#if SIXEL_SIMD_SSE2
# include <emmintrin.h>
# define SIXEL_USE_SSE2 1
#endif

#if defined(SIXEL_HAS_X86_INTRIN)
/* Reset ISA target macros in case another compilation unit defined them */
/* earlier in a unity or amalgamation build. */
# if defined(SIXEL_TARGET_AVX)
#  undef SIXEL_TARGET_AVX
# endif
# if defined(__GNUC__)
#  if !defined(__clang__)
#   define SIXEL_TARGET_AVX __attribute__((target("avx")))
#   define SIXEL_USE_AVX 1
#  else
/*
 * clang rejects returning AVX vectors when the translation unit target
 * does not already include the corresponding ISA.  Guard runtime AVX
 * helpers with compile-time ISA availability to keep non-AVX builds
 * warning-free while still using AVX when the compiler enables it.
 */
#   define SIXEL_TARGET_AVX
#   if defined(__AVX__)
#    define SIXEL_USE_AVX 1
#   endif
#  endif
# else
#  define SIXEL_TARGET_AVX
#  if defined(__AVX__)
#   define SIXEL_USE_AVX 1
#  endif
# endif
#endif

#if defined(__GNUC__) && !defined(__clang__) && !defined(__PCC__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wpsabi"
# undef SIXEL_USE_AVX
#endif

#if SIXEL_SIMD_NEON
# include <arm_neon.h>
# define SIXEL_USE_NEON 1

/* Use lane intrinsics with both vector and aggregate NEON typedefs. An
 * RGB pixel has only three readable bytes, even at the end of a row. */
/* Accel: SCALE-RESAMPLE neon */
static inline uint32x4_t
sixel_neon_load_rgb_u32(unsigned char const *pixel)
{
    uint32x4_t lanes;

    lanes = vdupq_n_u32(0);
    lanes = vsetq_lane_u32(pixel[0], lanes, 0);
    lanes = vsetq_lane_u32(pixel[1], lanes, 1);
    return vsetq_lane_u32(pixel[2], lanes, 2);
}
#endif

#if !defined(MAX)
# define MAX(l, r) ((l) > (r) ? (l) : (r))
#endif
#if !defined(MIN)
#define MIN(l, r) ((l) < (r) ? (l) : (r))
#endif


#if 0
/* function Nearest Neighbor */
static double
nearest_neighbor(double const d)
{
    if (d <= 0.5) {
        return 1.0;
    }
    return 0.0;
}
#endif


/* function Bi-linear */
static double
bilinear(double const d)
{
    if (d < 1.0) {
        return 1.0 - d;
    }
    return 0.0;
}


/* function Welsh */
static double
welsh(double const d)
{
    if (d < 1.0) {
        return 1.0 - d * d;
    }
    return 0.0;
}


/* function Bi-cubic */
static double
bicubic(double const d)
{
    if (d <= 1.0) {
        return 1.0 + (d - 2.0) * d * d;
    }
    if (d <= 2.0) {
        return 4.0 + d * (-8.0 + d * (5.0 - d));
    }
    return 0.0;
}


/* function sinc
 * sinc(x) = sin(PI * x) / (PI * x)
 */
static double
sinc(double const x)
{
    return sin(M_PI * x) / (M_PI * x);
}


/* function Lanczos-2
 * Lanczos(x) = sinc(x) * sinc(x / 2) , |x| <= 2
 *            = 0, |x| > 2
 */
static double
lanczos2(double const d)
{
    if (d == 0.0) {
        return 1.0;
    }
    if (d < 2.0) {
        return sinc(d) * sinc(d / 2.0);
    }
    return 0.0;
}


/* function Lanczos-3
 * Lanczos(x) = sinc(x) * sinc(x / 3) , |x| <= 3
 *            = 0, |x| > 3
 */
static double
lanczos3(double const d)
{
    if (d == 0.0) {
        return 1.0;
    }
    if (d < 3.0) {
        return sinc(d) * sinc(d / 3.0);
    }
    return 0.0;
}

/* function Lanczos-4
 * Lanczos(x) = sinc(x) * sinc(x / 4) , |x| <= 4
 *            = 0, |x| > 4
 */
static double
lanczos4(double const d)
{
    if (d == 0.0) {
        return 1.0;
    }
    if (d < 4.0) {
        return sinc(d) * sinc(d / 4.0);
    }
    return 0.0;
}


static double
gaussian(double const d)
{
    return exp(-2.0 * d * d) * sqrt(2.0 / M_PI);
}


static double
hanning(double const d)
{
    return 0.5 + 0.5 * cos(d * M_PI);
}


static double
hamming(const double d)
{
    return 0.54 + 0.46 * cos(d * M_PI);
}


static unsigned char
normalize(double x, double total)
{
    int result;

    result = (int)floor(x / total);
    if (result > 255) {
        return 0xff;
    }
    if (result < 0) {
        return 0x00;
    }
    return (unsigned char)result;
}

static int
sixel_scale_simd_level(void)
{
    static int simd_level = -2;

    if (simd_level == -2) {
        simd_level = sixel_cpu_simd_level();
#if defined(__i386__)
        /*
         * AVX and later widen the alignment requirement for stack spills to
         * 32 bytes. i386 stack realignment from force_align_arg_pointer only
         * guarantees 16-byte boundaries, so keep the runtime level capped at
         * SSE2 to avoid vmovaps faults when YMM locals spill.
         */
        if (simd_level > SIXEL_SIMD_LEVEL_SSE2) {
            simd_level = SIXEL_SIMD_LEVEL_SSE2;
        }
#endif
    }

    return simd_level;
}

static float
sixel_clamp_unit_f32(float value)
{
    /*
     * The bounded helper also resizes transparent-mask coverage. Keep its
     * unit-interval policy separate from extended float color components;
     * negative filter lobes are valid intermediate color values.
     */
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 1.0f) {
        return 1.0f;
    }

    return value;
}

#if defined(HAVE_IMMINTRIN_H)
#if defined(SIXEL_USE_AVX)
/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX __m256
sixel_avx_load_rgb_ps(unsigned char const *psrc)
{
    __m128i pixi128;
    __m128 pixf128;
    __m256 pixf256;

    /*
     * Build the byte vector explicitly so the AVX path never accumulates
     * garbage data when widening to 32-bit lanes.
     */
    pixi128 = _mm_setr_epi8((char)psrc[0],
                            (char)psrc[1],
                            (char)psrc[2],
                            0,
                            0, 0, 0, 0,
                            0, 0, 0, 0,
                            0, 0, 0, 0);
    pixf128 = _mm_cvtepi32_ps(pixi128);
    pixf256 = _mm256_castps128_ps256(pixf128);
    pixf256 = _mm256_insertf128_ps(pixf256, _mm_setzero_ps(), 1);
    return pixf256;
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX void
sixel_avx_store_rgb_u8(__m256 acc, double total, unsigned char *dst)
{
    __m256 scalev;
    __m256 minv;
    __m256 maxv;
    __m256i acci;
    int out[8];

    scalev = _mm256_set1_ps((float)(1.0 / total));
    acc = _mm256_mul_ps(acc, scalev);
    minv = _mm256_set1_ps(0.0f);
    maxv = _mm256_set1_ps(255.0f);
    acc = _mm256_max_ps(minv, _mm256_min_ps(acc, maxv));
    acci = _mm256_cvtps_epi32(acc);
    _mm256_storeu_si256((__m256i *)out, acci);
    dst[0] = (unsigned char)out[0];
    dst[1] = (unsigned char)out[1];
    dst[2] = (unsigned char)out[2];
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX __m256
sixel_avx_zero_ps(void)
{
    return _mm256_setzero_ps();
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX __m256
sixel_avx_muladd_ps(__m256 acc, __m256 pix, float weight)
{
    __m256 wv;

    wv = _mm256_set1_ps(weight);
    return _mm256_add_ps(acc, _mm256_mul_ps(pix, wv));
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX __m256
sixel_avx_abs_ps(__m256 value)
{
    return _mm256_andnot_ps(_mm256_set1_ps(-0.0f), value);
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX __m256
sixel_avx_max_ps(__m256 left, __m256 right)
{
    return _mm256_max_ps(left, right);
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX void
sixel_avx_read_sum(__m256 sum, __m256 absolute, __m256 peak,
                   float *out, float *abs_out, float *peak_out)
{
    _mm256_storeu_ps(out, sum);
    _mm256_storeu_ps(abs_out, absolute);
    _mm256_storeu_ps(peak_out, peak);
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX __m256
sixel_avx_load_rgb_f32(float const *psrc)
{
    __m256 pixf;

    /* Store consumes lanes 0..2; do not shift RGB by one lane. */
    pixf = _mm256_setr_ps(psrc[0], psrc[1], psrc[2], 0.0f,
                          0.0f, 0.0f, 0.0f, 0.0f);
    return pixf;
}

/* Accel: SCALE-RESAMPLE avx2 */
static SIXEL_ALIGN_STACK SIXEL_TARGET_AVX void
sixel_avx_store_rgb_f32(__m256 acc, double total, float *dst, int bounded)
{
    __m256 scalev;
    __m256 minv;
    __m256 maxv;
    float out[8];

    scalev = _mm256_set1_ps((float)(1.0 / total));
    acc = _mm256_mul_ps(acc, scalev);
    minv = _mm256_set1_ps(0.0f);
    maxv = _mm256_set1_ps(1.0f);
    if (bounded) {
        acc = _mm256_max_ps(minv, _mm256_min_ps(acc, maxv));
    }
    _mm256_storeu_ps(out, acc);
    dst[0] = out[0];
    dst[1] = out[1];
    dst[2] = out[2];
}
#endif  /* SIXEL_USE_AVX */

#endif /* HAVE_IMMINTRIN_H */


static void
scale_without_resampling(
    unsigned char *dst,
    unsigned char const *src,
    int const srcw,
    int const srch,
    int const dstw,
    int const dsth,
    int const depth)
{
    int w;
    int h;
    int x;
    int y;
    int i;
    int pos;

    for (h = 0; h < dsth; h++) {
        for (w = 0; w < dstw; w++) {
            /* On Windows long is 32 bits. Widen the products before
             * division; the resulting coordinates fit the source axes. */
            x = (int)((int64_t)w * srcw / dstw);
            y = (int)((int64_t)h * srch / dsth);
            for (i = 0; i < depth; i++) {
                pos = (y * srcw + x) * depth + i;
                dst[(h * dstw + w) * depth + i] = src[pos];
            }
        }
    }
}

static void
scale_without_resampling_float32(
    float *dst,
    float const *src,
    int const srcw,
    int const srch,
    int const dstw,
    int const dsth,
    int const depth)
{
    int w;
    int h;
    int x;
    int y;
    int i;
    int pos;

    for (h = 0; h < dsth; h++) {
        for (w = 0; w < dstw; w++) {
            /* On Windows long is 32 bits. Widen the products before
             * division; the resulting coordinates fit the source axes. */
            x = (int)((int64_t)w * srcw / dstw);
            y = (int)((int64_t)h * srch / dsth);
            for (i = 0; i < depth; i++) {
                pos = (y * srcw + x) * depth + i;
                dst[(h * dstw + w) * depth + i] = src[pos];
            }
        }
    }
}


typedef double (*resample_fn_t)(double const d);

/*
 * Two-pass separable filter helpers. Each function processes a single row so
 * the caller may invoke them serially or from a threadpool worker. On i386 we
 * also mark the functions noinline to ensure the stack-realigning prologue
 * from SIXEL_ALIGN_STACK is preserved under optimization.
 */
/* Accel: SCALE-RESAMPLE avx2 sse2 neon */
static SIXEL_ALIGN_STACK SIXEL_NO_INLINE void
scale_horizontal_row(
    unsigned char *tmp,
    unsigned char const *src,
    int const srcw,
    int const dstw,
    int const depth,
    int const y,
    resample_fn_t const f_resample,
    double const n,
    int const simd_level)
{
    int w;
    int x;
    int i;
    int pos;
    int x_first;
    int x_last;
    double center_x;
    double diff_x;
    double weight;
    double total;
    double offsets[8];
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
    unsigned char const *psrc;
#endif
#if defined(SIXEL_USE_AVX)
    __m256 acc256;
#endif
#if defined(SIXEL_USE_SSE2)
    /*
     * __m128 locals remain on the stack. On i386 callers may arrive with
     * only 4- or 8-byte alignment, so movaps spills can fault when SSE2 is
     * forced. SIXEL_ALIGN_STACK realigns the frame on entry to keep the
     * SSE2 path consistent with the 16-byte guarantee on x86_64.
     */
    __m128 acc128;
    __m128 minv128;
    __m128 maxv128;
    __m128 scalev128;
    __m128 wv128;
    __m128 pixf128;
    __m128i pixi128;
    __m128i acci128;
    __m128i acc16_128;
    unsigned int pixel128;
#endif
#if defined(SIXEL_USE_NEON)
    float32x4_t acc_neon;
    float32x4_t minv_neon;
    float32x4_t maxv_neon;
    float32x4_t scalev_neon;
    float32x4_t wv_neon;
    float32x4_t pixf_neon;
    uint32x4_t pix32_neon;
    uint32x4_t acci_neon;
    uint16x4_t acc16_neon;
    uint8x8_t acc8_neon;
    uint8_t outb_neon[8];
#endif

#if !defined(SIXEL_USE_AVX) && !defined(SIXEL_USE_SSE2) && \
    !defined(SIXEL_USE_NEON)
    /*
     * No SIMD backends are compiled for this target, so the SIMD level gate
     * becomes a dead parameter. Silence -Wunused-parameter on 32-bit GCC
     * builds while keeping the signature identical across configurations.
     */
    (void)simd_level;
#endif
    for (w = 0; w < dstw; w++) {
        total = 0.0;
        for (i = 0; i < depth; i++) {
            offsets[i] = 0;
        }

        if (dstw >= srcw) {
            center_x = (w + 0.5) * srcw / dstw;
            x_first = MAX((int)(center_x - n), 0);
            x_last = MIN((int)(center_x + n), srcw - 1);
        } else {
            center_x = w + 0.5;
            x_first = MAX((int)floor((center_x - n) * srcw / dstw), 0);
            x_last = MIN((int)floor((center_x + n) * srcw / dstw),
                         srcw - 1);
        }

#if defined(SIXEL_USE_AVX)
        if (depth == 3 && simd_level >= SIXEL_SIMD_LEVEL_AVX) {
            acc256 = sixel_avx_zero_ps();

            for (x = x_first; x <= x_last; x++) {
                diff_x = (dstw >= srcw)
                             ? (x + 0.5) - center_x
                             : (x + 0.5) * dstw / srcw - center_x;
                weight = f_resample(fabs(diff_x));
                pos = (y * srcw + x) * depth;
                acc256 = sixel_avx_muladd_ps(
                    acc256,
                    sixel_avx_load_rgb_ps(src + pos),
                    (float)weight);
                total += weight;
            }
            if (total > 0.0) {
                pos = (y * dstw + w) * depth;
                sixel_avx_store_rgb_u8(acc256, total, tmp + pos);
            }
            continue;
        }
#endif
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
        if (depth == 3
# if defined(SIXEL_USE_SSE2)
            && simd_level >= SIXEL_SIMD_LEVEL_SSE2
# elif defined(SIXEL_USE_NEON)
            && simd_level >= SIXEL_SIMD_LEVEL_NEON
# endif
            ) {
#if defined(SIXEL_USE_SSE2)
            acc128 = _mm_setzero_ps();
#elif defined(SIXEL_USE_NEON)
            acc_neon = vdupq_n_f32(0.0f);
#endif
            for (x = x_first; x <= x_last; x++) {
                diff_x = (dstw >= srcw)
                             ? (x + 0.5) - center_x
                             : (x + 0.5) * dstw / srcw - center_x;
                weight = f_resample(fabs(diff_x));
                pos = (y * srcw + x) * depth;
                psrc = src + pos;
#if defined(SIXEL_USE_SSE2)
                pixel128 = psrc[0] | (psrc[1] << 8) | (psrc[2] << 16);
                pixi128 = _mm_cvtsi32_si128((int)pixel128);
                pixi128 = _mm_unpacklo_epi8(pixi128, _mm_setzero_si128());
                pixi128 = _mm_unpacklo_epi16(pixi128, _mm_setzero_si128());
                pixf128 = _mm_cvtepi32_ps(pixi128);
                wv128 = _mm_set1_ps((float)weight);
                acc128 = _mm_add_ps(acc128, _mm_mul_ps(pixf128, wv128));
#else /* NEON */
                pix32_neon = sixel_neon_load_rgb_u32(psrc);
                pixf_neon = vcvtq_f32_u32(pix32_neon);
                wv_neon = vdupq_n_f32((float)weight);
                acc_neon = vmlaq_f32(acc_neon, pixf_neon, wv_neon);
#endif
                total += weight;
            }
            if (total > 0.0) {
#if defined(SIXEL_USE_SSE2)
                scalev128 = _mm_set1_ps((float)(1.0 / total));
                acc128 = _mm_mul_ps(acc128, scalev128);
                minv128 = _mm_set1_ps(0.0f);
                maxv128 = _mm_set1_ps(255.0f);
                acc128 = _mm_max_ps(minv128, _mm_min_ps(acc128, maxv128));
                acci128 = _mm_cvtps_epi32(acc128);
                acc16_128 = _mm_packs_epi32(acci128, _mm_setzero_si128());
                acc16_128 = _mm_packus_epi16(acc16_128, _mm_setzero_si128());
                pos = (y * dstw + w) * depth;
                pixel128 = (unsigned int)_mm_cvtsi128_si32(acc16_128);
                tmp[pos + 0] = (unsigned char)pixel128;
                tmp[pos + 1] = (unsigned char)(pixel128 >> 8);
                tmp[pos + 2] = (unsigned char)(pixel128 >> 16);
#else /* NEON */
                scalev_neon = vdupq_n_f32((float)(1.0 / total));
                acc_neon = vmulq_f32(acc_neon, scalev_neon);
                minv_neon = vdupq_n_f32(0.0f);
                maxv_neon = vdupq_n_f32(255.0f);
                acc_neon = vmaxq_f32(minv_neon,
                                     vminq_f32(acc_neon, maxv_neon));
                acci_neon = vcvtq_u32_f32(acc_neon);
                acc16_neon = vmovn_u32(acci_neon);
                acc8_neon = vmovn_u16(vcombine_u16(acc16_neon, acc16_neon));

                vst1_u8(outb_neon, acc8_neon);
                pos = (y * dstw + w) * depth;
                tmp[pos + 0] = outb_neon[0];
                tmp[pos + 1] = outb_neon[1];
                tmp[pos + 2] = outb_neon[2];
#endif
            }
            continue;
        }
#endif /* SIMD paths */

        for (x = x_first; x <= x_last; x++) {
            diff_x = (dstw >= srcw)
                         ? (x + 0.5) - center_x
                         : (x + 0.5) * dstw / srcw - center_x;
            weight = f_resample(fabs(diff_x));
            for (i = 0; i < depth; i++) {
                pos = (y * srcw + x) * depth + i;
                offsets[i] += src[pos] * weight;
            }
            total += weight;
        }

        if (total > 0.0) {
            for (i = 0; i < depth; i++) {
                pos = (y * dstw + w) * depth + i;
                tmp[pos] = normalize(offsets[i], total);
            }
        }
    }
}

/* Accel: SCALE-RESAMPLE avx2 sse2 neon */
static SIXEL_ALIGN_STACK SIXEL_NO_INLINE void
scale_vertical_row(
    unsigned char *dst,
    unsigned char const *tmp,
    int const dstw,
    int const dsth,
    int const depth,
    int const srch,
    int const h,
    resample_fn_t const f_resample,
    double const n,
    int const simd_level)
{
    int w;
    int y;
    int i;
    int pos;
    int y_first;
    int y_last;
    double center_y;
    double diff_y;
    double weight;
    double total;
    double offsets[8];
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
    unsigned char const *psrc;
#endif
#if defined(SIXEL_USE_AVX)
    __m256 acc256;
#endif
#if defined(SIXEL_USE_SSE2)
    __m128 acc128;
    __m128 minv128;
    __m128 maxv128;
    __m128 scalev128;
    __m128 wv128;
    __m128 pixf128;
    __m128i pixi128;
    __m128i acci128;
    __m128i acc16_128;
    unsigned int pixel128;
#endif
#if defined(SIXEL_USE_NEON)
    float32x4_t acc_neon;
    float32x4_t minv_neon;
    float32x4_t maxv_neon;
    float32x4_t scalev_neon;
    float32x4_t wv_neon;
    float32x4_t pixf_neon;
    uint32x4_t pix32_neon;
    uint32x4_t acci_neon;
    uint16x4_t acc16_neon;
    uint8x8_t acc8_neon;
    uint8_t outb_neon[8];
#endif

#if !defined(SIXEL_USE_AVX) && !defined(SIXEL_USE_SSE2) && \
    !defined(SIXEL_USE_NEON)
    /*
     * When no SIMD implementations are present the runtime SIMD level does
     * not influence the algorithm. Mark it unused to keep 32-bit GCC quiet
     * without altering the interface shared with SIMD-enabled builds.
     */
    (void)simd_level;
#endif
    for (w = 0; w < dstw; w++) {
        total = 0.0;
        for (i = 0; i < depth; i++) {
            offsets[i] = 0;
        }

        if (dsth >= srch) {
            center_y = (h + 0.5) * srch / dsth;
            y_first = MAX((int)(center_y - n), 0);
            y_last = MIN((int)(center_y + n), srch - 1);
        } else {
            center_y = h + 0.5;
            y_first = MAX((int)floor((center_y - n) * srch / dsth), 0);
            y_last = MIN((int)floor((center_y + n) * srch / dsth),
                         srch - 1);
        }

#if defined(SIXEL_USE_AVX)
        if (depth == 3 && simd_level >= SIXEL_SIMD_LEVEL_AVX) {
            acc256 = sixel_avx_zero_ps();

            for (y = y_first; y <= y_last; y++) {
                diff_y = (dsth >= srch)
                             ? (y + 0.5) - center_y
                             : (y + 0.5) * dsth / srch - center_y;
                weight = f_resample(fabs(diff_y));
                pos = (y * dstw + w) * depth;
                acc256 = sixel_avx_muladd_ps(
                    acc256,
                    sixel_avx_load_rgb_ps(tmp + pos),
                    (float)weight);
                total += weight;
            }
            if (total > 0.0) {
                pos = (h * dstw + w) * depth;
                sixel_avx_store_rgb_u8(acc256, total, dst + pos);
            }
            continue;
        }
#endif
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
        if (depth == 3
# if defined(SIXEL_USE_SSE2)
            && simd_level >= SIXEL_SIMD_LEVEL_SSE2
# elif defined(SIXEL_USE_NEON)
            && simd_level >= SIXEL_SIMD_LEVEL_NEON
# endif
            ) {
#if defined(SIXEL_USE_SSE2)
            acc128 = _mm_setzero_ps();
#elif defined(SIXEL_USE_NEON)
            acc_neon = vdupq_n_f32(0.0f);
#endif
            for (y = y_first; y <= y_last; y++) {
                diff_y = (dsth >= srch)
                             ? (y + 0.5) - center_y
                             : (y + 0.5) * dsth / srch - center_y;
                weight = f_resample(fabs(diff_y));
                pos = (y * dstw + w) * depth;
                psrc = tmp + pos;
#if defined(SIXEL_USE_SSE2)
                pixel128 = psrc[0] | (psrc[1] << 8) | (psrc[2] << 16);
                pixi128 = _mm_cvtsi32_si128((int)pixel128);
                pixi128 = _mm_unpacklo_epi8(pixi128, _mm_setzero_si128());
                pixi128 = _mm_unpacklo_epi16(pixi128, _mm_setzero_si128());
                pixf128 = _mm_cvtepi32_ps(pixi128);
                wv128 = _mm_set1_ps((float)weight);
                acc128 = _mm_add_ps(acc128, _mm_mul_ps(pixf128, wv128));
#else /* NEON */
                pix32_neon = sixel_neon_load_rgb_u32(psrc);
                pixf_neon = vcvtq_f32_u32(pix32_neon);
                wv_neon = vdupq_n_f32((float)weight);
                acc_neon = vmlaq_f32(acc_neon, pixf_neon, wv_neon);
#endif
                total += weight;
            }
            if (total > 0.0) {
#if defined(SIXEL_USE_SSE2)
                scalev128 = _mm_set1_ps((float)(1.0 / total));
                acc128 = _mm_mul_ps(acc128, scalev128);
                minv128 = _mm_set1_ps(0.0f);
                maxv128 = _mm_set1_ps(255.0f);
                acc128 = _mm_max_ps(minv128, _mm_min_ps(acc128, maxv128));
                acci128 = _mm_cvtps_epi32(acc128);
                acc16_128 = _mm_packs_epi32(acci128, _mm_setzero_si128());
                acc16_128 = _mm_packus_epi16(acc16_128, _mm_setzero_si128());
                pos = (h * dstw + w) * depth;
                pixel128 = (unsigned int)_mm_cvtsi128_si32(acc16_128);
                dst[pos + 0] = (unsigned char)pixel128;
                dst[pos + 1] = (unsigned char)(pixel128 >> 8);
                dst[pos + 2] = (unsigned char)(pixel128 >> 16);
#else /* NEON */
                scalev_neon = vdupq_n_f32((float)(1.0 / total));
                acc_neon = vmulq_f32(acc_neon, scalev_neon);
                minv_neon = vdupq_n_f32(0.0f);
                maxv_neon = vdupq_n_f32(255.0f);
                acc_neon = vmaxq_f32(minv_neon,
                                     vminq_f32(acc_neon, maxv_neon));
                acci_neon = vcvtq_u32_f32(acc_neon);
                acc16_neon = vmovn_u32(acci_neon);
                acc8_neon = vmovn_u16(vcombine_u16(acc16_neon, acc16_neon));

                vst1_u8(outb_neon, acc8_neon);
                pos = (h * dstw + w) * depth;
                dst[pos + 0] = outb_neon[0];
                dst[pos + 1] = outb_neon[1];
                dst[pos + 2] = outb_neon[2];
#endif
            }
            continue;
        }
#endif /* SIMD paths */
        for (y = y_first; y <= y_last; y++) {
            diff_y = (dsth >= srch)
                         ? (y + 0.5) - center_y
                         : (y + 0.5) * dsth / srch - center_y;
            weight = f_resample(fabs(diff_y));
            for (i = 0; i < depth; i++) {
                pos = (y * dstw + w) * depth + i;
                offsets[i] += tmp[pos] * weight;
            }
            total += weight;
        }

        if (total > 0.0) {
            for (i = 0; i < depth; i++) {
                pos = (h * dstw + w) * depth + i;
                dst[pos] = normalize(offsets[i], total);
            }
        }
    }
}

static void
scale_with_resampling_serial(
    unsigned char *dst,
    unsigned char const *src,
    int const srcw,
    int const srch,
    int const dstw,
    int const dsth,
    int const depth,
    resample_fn_t const f_resample,
    double const n,
    unsigned char *tmp,
    sixel_timeline_logger_t *logger)
{
    int y;
    int h;
    int simd_level;
    int logger_ready;

    simd_level = sixel_scale_simd_level();
    logger_ready = logger != NULL;
#if !defined(SIXEL_USE_AVX) && !defined(SIXEL_USE_SSE2) && \
    !defined(SIXEL_USE_NEON)
    /*
     * GCC i686 builds can compile this function without any SIMD backends
     * enabled; consume the detection result to keep the signature stable
     * while avoiding an unused-but-set-variable warning.
     */
    (void)simd_level;
#endif

    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "start",
                          -1);
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_start",
                          -1);
    }

    for (y = 0; y < srch; y++) {
        scale_horizontal_row(tmp,
                             src,
                             srcw,
                             dstw,
                             depth,
                             y,
                             f_resample,
                             n,
                             simd_level);
    }

    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_finish",
                          -1);
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_start",
                          -1);
    }

    for (h = 0; h < dsth; h++) {
        scale_vertical_row(dst,
                           tmp,
                           dstw,
                           dsth,
                           depth,
                           srch,
                           h,
                           f_resample,
                           n,
                           simd_level);
    }

    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_finish",
                          -1);
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "finish",
                          -1);
    }
}

#if SIXEL_ENABLE_THREADS
typedef enum scale_parallel_pass {
    SCALE_PASS_HORIZONTAL = 0,
    SCALE_PASS_VERTICAL = 1
} scale_parallel_pass_t;

typedef struct scale_parallel_context {
    unsigned char *dst;
    unsigned char const *src;
    unsigned char *tmp;
    int srcw;
    int srch;
    int dstw;
    int dsth;
    int depth;
    resample_fn_t f_resample;
    double n;
    scale_parallel_pass_t pass;
    int simd_level;
    int band_span;
    sixel_timeline_logger_t *logger;
} scale_parallel_context_t;

/*
 * Emit timeline entries for every band so downstream aggregation can compute
 * first/last activity windows per thread without losing information.
 */
static int
scale_parallel_should_log(scale_parallel_context_t const *ctx, int index)
{
    int span;

    if (ctx == NULL ||
            ctx->logger == NULL) {
        return 0;
    }

    if (index < 0) {
        return 0;
    }

    if (ctx->pass == SCALE_PASS_HORIZONTAL) {
        span = ctx->srch;
    } else {
        span = ctx->dsth;
    }

    if (span <= 0 || index >= span) {
        return 0;
    }

    return 1;
}
#endif /* SIXEL_ENABLE_THREADS */

/*
 * Allow callers to raise the floor for parallel execution using
 * SIXEL_SCALE_PARALLEL_MIN_BYTES. The default of zero preserves the previous
 * eager behavior while permitting deployments to defer threading on tiny
 * inputs.
 */
size_t
sixel_scale_parallel_min_bytes(void)
{
    static int initialized = 0;
    static size_t threshold = 0;

    if (sixel_threading_policy_mode() == SIXEL_THREADING_POLICY_GREEDY) {
        return 0u;
    }
    if (initialized) {
        return threshold;
    }

    initialized = 1;
    threshold = sixel_runtime_policy_scale_min_bytes(threshold);
    return threshold;
}

/*
 * Choose the number of rows handled per threadpool job. We prefer an
 * environment override via SIXEL_PARALLEL_FACTOR so deployments can tune
 * queueing overhead. Otherwise derive a span from rows/threads and clamp to
 * [1, rows]. The value is cached after the first lookup.
 */
int
sixel_scale_parallel_band_span(int rows, int threads)
{
    static int initialized = 0;
    static int env_span = 0;
    int span;

    if (rows <= 0) {
        return 1;
    }

    if (!initialized) {
        initialized = 1;
        env_span = (int)sixel_runtime_policy_parallel_factor(0u);
    }

    if (env_span > 0) {
        span = env_span;
    } else {
        span = rows / threads;
    }

    if (span < 1) {
        span = 1;
    }
    if (span > rows) {
        span = rows;
    }
    return span;
}

#if SIXEL_ENABLE_THREADS
static int
sixel_scale_parallel_worker(sixel_thread_pool_job_t job,
                            void *userdata,
                            void *workspace)
{
    scale_parallel_context_t *ctx;
    int index;
    char const *role;
    int y0;
    int y1;
    int limit;
    int y;

    (void)workspace;
    ctx = (scale_parallel_context_t *)userdata;
    if (ctx == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    role = "horizontal";
    y0 = 0;
    y1 = 0;
    index = job.band_index;
    limit = ctx->srch;
    if (ctx->pass == SCALE_PASS_HORIZONTAL) {
        limit = ctx->srch;
    } else {
        limit = ctx->dsth;
    }

    if (index < 0 || index >= limit) {
        return SIXEL_BAD_ARGUMENT;
    }

    y0 = index;
    y1 = index + ctx->band_span;
    if (y1 > limit) {
        y1 = limit;
    }

    if (ctx->pass == SCALE_PASS_HORIZONTAL) {
        if (scale_parallel_should_log(ctx, index)) {
            sixel_timeline_logger_logf(ctx->logger,
                              role,
                              "scale",
                              "start",
                              index);
        }
        for (y = y0; y < y1; y++) {
            scale_horizontal_row(ctx->tmp,
                                 ctx->src,
                                 ctx->srcw,
                                 ctx->dstw,
                                 ctx->depth,
                                 y,
                                 ctx->f_resample,
                                 ctx->n,
                                 ctx->simd_level);
        }
    } else {
        role = "vertical";
        if (scale_parallel_should_log(ctx, index)) {
            sixel_timeline_logger_logf(ctx->logger,
                              role,
                              "scale",
                              "start",
                              index);
        }
        for (y = y0; y < y1; y++) {
            scale_vertical_row(ctx->dst,
                               ctx->tmp,
                               ctx->dstw,
                               ctx->dsth,
                               ctx->depth,
                               ctx->srch,
                               y,
                               ctx->f_resample,
                               ctx->n,
                               ctx->simd_level);
        }
    }

    if (scale_parallel_should_log(ctx, index)) {
        sixel_timeline_logger_logf(ctx->logger,
                          role,
                          "scale",
                          "finish",
                          index);
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_scale_create_pool(sixel_thread_pool_t **pool,
                        int threads,
                        int queue_depth,
                        sixel_thread_pool_worker_function_t worker,
                        void *userdata)
{
    sixel_threadpool_service_t *service;
    sixel_thread_pool_create_request_t request;
    void *service_object;
    SIXELSTATUS status;

    if (pool != NULL) {
        *pool = NULL;
    }
    if (pool == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    service = NULL;
    service_object = NULL;
    status = sixel_components_getservice("services/threadpool",
                                         &service_object);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    service = (sixel_threadpool_service_t *)service_object;
    if (service == NULL || service->vtbl == NULL ||
        service->vtbl->create_pool == NULL) {
        if (service != NULL && service->vtbl != NULL &&
            service->vtbl->unref != NULL) {
            service->vtbl->unref(service);
        }
        return SIXEL_BAD_ARGUMENT;
    }

    request.threads = threads;
    request.queue_size = queue_depth;
    request.workspace_size = 0u;
    request.worker = worker;
    request.userdata = userdata;
    request.workspace_cleanup = NULL;
    status = service->vtbl->create_pool(service, &request, pool);
    if (service->vtbl->unref != NULL) {
        service->vtbl->unref(service);
    }

    return status;
}

/*
 * Parallel path mirrors the encoder and dither thread selection through
 * sixel_threads_resolve_fanout(). Rows are batched into jobs for both
 * passes so the caller can saturate the pool without altering the filtering
 * math, while reducing queue overhead.
 */
static int
scale_with_resampling_parallel(
    unsigned char *dst,
    unsigned char const *src,
    int const srcw,
    int const srch,
    int const dstw,
    int const dsth,
    int const depth,
    resample_fn_t const f_resample,
    double const n,
    unsigned char *tmp,
    sixel_timeline_logger_t *logger)
{
    scale_parallel_context_t ctx;
    sixel_thread_pool_t *pool;
    sixel_thread_pool_job_t job;
    size_t image_bytes;
    int threads;
    int queue_depth;
    int y;
    int rc;
    int logger_ready;
    int horizontal_span;
    int vertical_span;

    image_bytes = (size_t)srcw * (size_t)srch * (size_t)depth;
    if (image_bytes < sixel_scale_parallel_min_bytes()) {
        if (logger != NULL) {
            sixel_timeline_logger_logf(logger,
                              "controller",
                              "scale",
                              "skip",
                              -1);
        }
        return SIXEL_BAD_ARGUMENT;
    }

    threads = sixel_threads_resolve_fanout();
    if (threads < 2) {
        if (logger != NULL) {
            sixel_timeline_logger_logf(logger,
                              "controller",
                              "scale",
                              "skip",
                              -1);
        }
        return SIXEL_BAD_ARGUMENT;
    }

    logger_ready = logger != NULL;
    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "start",
                          -1);
    }

    ctx.dst = dst;
    ctx.src = src;
    ctx.tmp = tmp;
    ctx.srcw = srcw;
    ctx.srch = srch;
    ctx.dstw = dstw;
    ctx.dsth = dsth;
    ctx.depth = depth;
    ctx.f_resample = f_resample;
    ctx.n = n;
    ctx.simd_level = sixel_scale_simd_level();
    ctx.logger = logger_ready ? logger : NULL;

    /*
     * Batch rows to reduce queue churn. Prefer the environment override so
     * deployments can pin a consistent span; otherwise derive a default from
     * rows per thread.
     */
    horizontal_span = sixel_scale_parallel_band_span(srch, threads);
    vertical_span = sixel_scale_parallel_band_span(dsth, threads);

    queue_depth = threads * 3;
    if (queue_depth > srch) {
        queue_depth = srch;
    }
    if (queue_depth < 1) {
        queue_depth = 1;
    }

    ctx.pass = SCALE_PASS_HORIZONTAL;
    ctx.band_span = horizontal_span;
    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_start",
                          -1);
    }
    rc = sixel_scale_create_pool(&pool,
                                 threads,
                                 queue_depth,
                                 sixel_scale_parallel_worker,
                                 &ctx);
    if (rc != SIXEL_OK) {
        return rc;
    }

    for (y = 0; y < srch; y += horizontal_span) {
        job.band_index = y;
        rc = pool->vtbl->push(pool, job);
        if (rc != SIXEL_OK) {
            break;
        }
    }
    pool->vtbl->finish(pool);
    if (rc == SIXEL_OK) {
        rc = pool->vtbl->get_error(pool);
    }
    pool->vtbl->unref(pool);
    if (rc != SIXEL_OK) {
        return rc;
    }

    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_finish",
                          -1);
    }

    queue_depth = threads * 3;
    if (queue_depth > dsth) {
        queue_depth = dsth;
    }
    if (queue_depth < 1) {
        queue_depth = 1;
    }

    ctx.pass = SCALE_PASS_VERTICAL;
    ctx.band_span = vertical_span;
    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_start",
                          -1);
    }
    rc = sixel_scale_create_pool(&pool,
                                 threads,
                                 queue_depth,
                                 sixel_scale_parallel_worker,
                                 &ctx);
    if (rc != SIXEL_OK) {
        return rc;
    }

    for (y = 0; y < dsth; y += vertical_span) {
        job.band_index = y;
        rc = pool->vtbl->push(pool, job);
        if (rc != SIXEL_OK) {
            break;
        }
    }
    pool->vtbl->finish(pool);
    if (rc == SIXEL_OK) {
        rc = pool->vtbl->get_error(pool);
    }
    pool->vtbl->unref(pool);

    if (logger_ready) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "pass_finish",
                          -1);
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "finish",
                          -1);
    }

    return rc;
}
#endif /* SIXEL_ENABLE_THREADS */

/*
 * Allocate shared scratch storage and attempt the parallel pipeline first so
 * larger inputs benefit from threading while smaller ones retain the serial
 * behavior.
 */
static SIXELSTATUS
scale_with_resampling(
    unsigned char *dst,
    unsigned char const *src,
    int const srcw,
    int const srch,
    int const dstw,
    int const dsth,
    int const depth,
    resample_fn_t const f_resample,
    double n,
    sixel_allocator_t *allocator)
{
    unsigned char *tmp;
    size_t tmp_size;
    size_t dst_size;
    sixel_timeline_logger_t *logger;
    int logger_prepared;
#if SIXEL_ENABLE_THREADS
    int rc;
#endif

    logger = NULL;
    logger_prepared = 0;
    (void)sixel_timeline_logger_prepare_env(allocator, &logger);
    logger_prepared = logger != NULL;

    tmp_size = (size_t)dstw * (size_t)srch * (size_t)depth;
    dst_size = (size_t)dstw * (size_t)dsth * (size_t)depth;
    tmp = (unsigned char *)sixel_allocator_malloc(allocator, tmp_size);
    if (tmp == NULL) {
        sixel_helper_set_additional_message(
            "scale_with_resampling: scratch allocation failed.");
        if (logger_prepared) {
            sixel_timeline_logger_unref(logger);
        }
        return SIXEL_BAD_ALLOCATION;
    }
    /*
     * Zero the intermediate and destination buffers so any resample taps
     * that yield no contribution still emit deterministic pixels. This also
     * prevents MSan from flagging reads of untouched output bytes.
     */
    memset(tmp, 0, tmp_size);
    memset(dst, 0, dst_size);

#if SIXEL_ENABLE_THREADS
    rc = scale_with_resampling_parallel(dst,
                                        src,
                                        srcw,
                                        srch,
                                        dstw,
                                        dsth,
                                        depth,
                                        f_resample,
                                        n,
                                        tmp,
                                        logger_prepared ? logger : NULL);
    if (rc == SIXEL_OK) {
        sixel_allocator_free(allocator, tmp);
        if (logger_prepared) {
            sixel_timeline_logger_unref(logger);
        }
        return SIXEL_OK;
    }

    if (logger_prepared) {
        sixel_timeline_logger_logf(logger,
                          "controller",
                          "scale",
                          "fallback",
                          -1);
    }
#endif

    scale_with_resampling_serial(dst,
                                 src,
                                 srcw,
                                 srch,
                                 dstw,
                                 dsth,
                                 depth,
                                 f_resample,
                                 n,
                                 tmp,
                                 logger_prepared ? logger : NULL);

    sixel_allocator_free(allocator, tmp);
    if (logger_prepared) {
        sixel_timeline_logger_unref(logger);
    }
    return SIXEL_OK;
}

/* Validate arithmetic storage, without imposing a color gamut. */
static SIXELSTATUS
sixel_scale_float_range(float const *pixels, size_t count, double *maximum)
{
    size_t i;
    double value;

    *maximum = 0.0;
    for (i = 0; i < count; ++i) {
        value = pixels[i];
        if (!isfinite(value)) {
            sixel_helper_set_additional_message(
                "float resize: nonfinite color component.");
            return SIXEL_BAD_INPUT;
        }
        if (fabs(value) > *maximum) {
            *maximum = fabs(value);
        }
    }
    return SIXEL_OK;
}

/*
 * Neumaier's correction retains small terms between cancelling large terms.
 * Subtracting an arbitrary source origin instead would erase small values
 * even when that origin has zero weight. Products fit in double because the
 * inputs are finite float32 and the supported filter weights are bounded.
 */
static void
sixel_scale_sum_add(double term, double *sum, double *correction)
{
    double combined;

    combined = *sum + term;
    if (fabs(*sum) >= fabs(term)) {
        *correction += (*sum - combined) + term;
    } else {
        *correction += (term - combined) + *sum;
    }
    *sum = combined;
}

#if defined(SIXEL_USE_AVX) || defined(SIXEL_USE_SSE2) || \
    defined(SIXEL_USE_NEON)
/*
 * SIMD float accumulation is unsuitable when cancellation consumes its
 * precision. Re-evaluate only that footprint with compensated double sums.
 * Compare before normalization so a large total cannot hide cancellation.
 *
 * For n terms, k=2*n+1 bounds the weight rounding and multiply/add operations.
 * With u=FLT_EPSILON/2, gamma=k*u/(1-k*u) bounds relative roundoff of normal
 * products. The absolute sum is also rounded, so gamma/(1-gamma), equivalent
 * to k*u/(1-2*k*u), bounds cancellation uncertainty using that computed sum.
 * Gradual underflow adds an absolute error: conservatively k times the
 * smallest subnormal, divided by the same denominator for both accumulators.
 * The unweighted source peak distinguishes products rounded to zero from an
 * exactly zero channel, which needs no recovery. If the combined estimate
 * cannot resolve the result, scalar must decide its value; this dispatch
 * decision never relaxes the finite/storage checks below.
 */
static int
sixel_scale_sum_unstable(float const *sum, float const *absolute,
                         float const *peak, int count)
{
    double steps;
    double roundoff;
    double underflow;
    int i;

    steps = 2.0 * count + 1.0;
    roundoff = steps * (0.5 * FLT_EPSILON);
    if (roundoff >= 0.5) {
        return 1;
    }
    underflow = steps * ((double)FLT_MIN * FLT_EPSILON)
        / (1.0 - 2.0 * roundoff);
    roundoff /= 1.0 - 2.0 * roundoff;
    for (i = 0; i < 3; ++i) {
        if (!isfinite(sum[i]) || !isfinite(absolute[i])
                || (peak[i] > 0.0f && fabs(sum[i])
                    <= roundoff * absolute[i] + underflow)) {
            return 1;
        }
    }
    return 0;
}
#endif

/*
 * Floating-point scaler mirrors the byte-path SSE2 usage. Keep it noinline
 * on i386 so the SIXEL_ALIGN_STACK prologue stays in place when SSE2 locals
 * need to spill to the stack.
 */
/* Accel: SCALE-RESAMPLE avx2 sse2 neon */
static SIXEL_ALIGN_STACK SIXEL_NO_INLINE SIXELSTATUS
scale_with_resampling_float32(
    float *dst,
    float const *src,
    int const srcw,
    int const srch,
    int const dstw,
    int const dsth,
    int const depth,
    resample_fn_t const f_resample,
    double n,
    sixel_allocator_t *allocator,
    int bounded)
{
    int w;
    int h;
    int x;
    int y;
    int i;
    int pos;
    int x_first;
    int x_last;
    int y_first;
    int y_last;
    double center_x;
    double center_y;
    double diff_x;
    double diff_y;
    double weight;
    double total;
    double value;
    double maximum;
    double vector_limit;
    double offsets[8];
    double correction[8];
    double reference[8];
    int constant[8];
    int contributors;
    SIXELSTATUS status;
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
    float const *psrc;
#endif
    size_t tmp_bytes;
    size_t dst_bytes;
    float *tmp;
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
    float vecbuf[4];
#endif
#if defined(SIXEL_USE_AVX) || defined(SIXEL_USE_SSE2) || \
    defined(SIXEL_USE_NEON)
    float sum_buf[8];
    float abs_buf[8];
    float peak_buf[8];
    int last_pos;
#endif
    int simd_level;
#if defined(SIXEL_USE_AVX)
    __m256 acc256;
    __m256 abs256;
    __m256 peak256;
    __m256 pix256;
#endif
#if defined(SIXEL_USE_SSE2)
    __m128 acc128;
    __m128 abs128;
    __m128 peak128;
    __m128 pixf128;
    __m128 wv128;
    __m128 scalev128;
    __m128 minv128;
    __m128 maxv128;
#elif defined(SIXEL_USE_NEON)
    float32x4_t acc_neon;
    float32x4_t abs_neon;
    float32x4_t peak_neon;
    float32x4_t pixf_neon;
    float32x4_t wv_neon;
    float32x4_t scalev_neon;
    float32x4_t minv_neon;
    float32x4_t maxv_neon;
#endif

    status = SIXEL_OK;
    maximum = 0.0;
    vector_limit = (double)FLT_MAX / (16.0 * MAX(srcw, srch));
    if (!bounded) {
        status = sixel_scale_float_range(src,
            (size_t)srcw * (size_t)srch * (size_t)depth, &maximum);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }
    tmp_bytes = (size_t)dstw * (size_t)srch * (size_t)depth
        * sizeof(float);
    dst_bytes = (size_t)dstw * (size_t)dsth * (size_t)depth
        * sizeof(float);
    tmp = (float *)sixel_allocator_malloc(allocator, tmp_bytes);
    if (tmp == NULL) {
        sixel_helper_set_additional_message(
            "scale_with_resampling_float32: scratch allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    /*
     * Initialize the intermediate and destination buffers so pixels without
     * contributing samples still have deterministic values. This avoids
     * propagating uninitialized floats into later normalization passes.
     */
    memset(tmp, 0, tmp_bytes);
    memset(dst, 0, dst_bytes);

    simd_level = sixel_scale_simd_level();
    /*
     * A finite mean can have a nonrepresentable float weighted sum. Keep
     * ordinary color values on SIMD, and accumulate extreme magnitudes in
     * double. The margin covers all current unit-bounded filter weights.
     */
    if (!bounded && maximum > vector_limit) {
        simd_level = SIXEL_SIMD_LEVEL_SCALAR;
    }
#if !defined(SIXEL_USE_AVX) && !defined(SIXEL_USE_SSE2) && \
    !defined(SIXEL_USE_NEON)
    /*
     * GCC i686 builds can reach this function with every SIMD backend
     * compiled out; acknowledge the detection result to avoid an unused
     * write while keeping the signature intact.
     */
    (void)simd_level;
#endif

    /*
     * For extended colors, form filter distances with one final division.
     * Mirrored half-integer numerators then have exactly opposite signs;
     * rounding the two divided coordinates separately would make symmetric
     * weights differ and destroy tiny residuals between extreme values.
     * The coverage path retains its original coordinates and operation order.
     */
    for (y = 0; y < srch; y++) {
        for (w = 0; w < dstw; w++) {
            total = 0.0;
            for (i = 0; i < depth; i++) {
                offsets[i] = 0.0;
            }

        if (dstw >= srcw) {
            center_x = (w + 0.5) * srcw / dstw;
            x_first = MAX((int)(center_x - n), 0);
            x_last = MIN((int)(center_x + n), srcw - 1);
        } else {
            center_x = w + 0.5;
            x_first = MAX((int)floor((center_x - n) * srcw / dstw), 0);
            x_last = MIN((int)floor((center_x + n) * srcw / dstw),
                         srcw - 1);
        }

#if defined(SIXEL_USE_AVX)
            if (depth == 3 && simd_level >= SIXEL_SIMD_LEVEL_AVX) {
                contributors = 0;
                last_pos = 0;
                acc256 = sixel_avx_zero_ps();
                abs256 = sixel_avx_zero_ps();
                peak256 = sixel_avx_zero_ps();

                for (x = x_first; x <= x_last; x++) {
                    diff_x = bounded
                        ? ((dstw >= srcw)
                            ? (x + 0.5) - center_x
                            : (x + 0.5) * dstw / srcw - center_x)
                        : ((x + 0.5) * dstw - (w + 0.5) * srcw)
                            / MAX(srcw, dstw);
                    weight = f_resample(fabs(diff_x));
                    if (!bounded && weight == 0.0) {
                        continue;
                    }
                    pos = (y * srcw + x) * depth;
                    if (weight != 0.0) {
                        ++contributors;
                        last_pos = pos;
                    }
                    pix256 = sixel_avx_load_rgb_f32(src + pos);
                    acc256 = sixel_avx_muladd_ps(acc256, pix256,
                        (float)weight);
                    if (!bounded) {
                        pix256 = sixel_avx_abs_ps(pix256);
                        abs256 = sixel_avx_muladd_ps(abs256, pix256,
                            (float)fabs(weight));
                        peak256 = sixel_avx_max_ps(peak256, pix256);
                    }
                    total += weight;
                }
                if (total > 0.0) {
                    pos = (y * dstw + w) * depth;
                    if (!bounded && contributors == 1) {
                        memcpy(tmp + pos, src + last_pos,
                            3 * sizeof(float));
                    } else {
                        if (!bounded) {
                            sixel_avx_read_sum(acc256, abs256, peak256,
                                sum_buf, abs_buf, peak_buf);
                            if (sixel_scale_sum_unstable(
                                    sum_buf, abs_buf, peak_buf, contributors)) {
                                goto float_x_scalar;
                            }
                        }
                        sixel_avx_store_rgb_f32(acc256, total,
                            tmp + pos, bounded);
                    }
                }
            } else
#endif
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
            if (depth == 3
# if defined(SIXEL_USE_SSE2)
                && simd_level >= SIXEL_SIMD_LEVEL_SSE2
# elif defined(SIXEL_USE_NEON)
                && simd_level >= SIXEL_SIMD_LEVEL_NEON
# endif
                ) {
                contributors = 0;
                last_pos = 0;
#if defined(SIXEL_USE_SSE2)
                acc128 = _mm_setzero_ps();
                abs128 = _mm_setzero_ps();
                peak128 = _mm_setzero_ps();
                minv128 = _mm_set1_ps(0.0f);
                maxv128 = _mm_set1_ps(1.0f);
#elif defined(SIXEL_USE_NEON)
                acc_neon = vdupq_n_f32(0.0f);
                abs_neon = vdupq_n_f32(0.0f);
                peak_neon = vdupq_n_f32(0.0f);
                minv_neon = vdupq_n_f32(0.0f);
                maxv_neon = vdupq_n_f32(1.0f);
#endif
                for (x = x_first; x <= x_last; x++) {
                    diff_x = bounded
                        ? ((dstw >= srcw)
                            ? (x + 0.5) - center_x
                            : (x + 0.5) * dstw / srcw - center_x)
                        : ((x + 0.5) * dstw - (w + 0.5) * srcw)
                            / MAX(srcw, dstw);
                    weight = f_resample(fabs(diff_x));
                    if (!bounded && weight == 0.0) {
                        continue;
                    }
                    pos = (y * srcw + x) * depth;
                    if (weight != 0.0) {
                        ++contributors;
                        last_pos = pos;
                    }
                    psrc = src + pos;
#if defined(SIXEL_USE_SSE2)
                    pixf128 = _mm_set_ps(
                        0.0f, psrc[2], psrc[1], psrc[0]);
                    wv128 = _mm_set1_ps((float)weight);
                    acc128 = _mm_add_ps(acc128,
                                        _mm_mul_ps(pixf128, wv128));
                    if (!bounded) {
                        pixf128 = _mm_andnot_ps(_mm_set1_ps(-0.0f),
                            pixf128);
                        abs128 = _mm_add_ps(abs128, _mm_mul_ps(pixf128,
                            _mm_set1_ps((float)fabs(weight))));
                        peak128 = _mm_max_ps(peak128, pixf128);
                    }
#else /* NEON */
                    /*
                     * Expand the RGB triple into a NEON vector without
                     * brace initialization to keep older toolchains
                     * happy.
                     */
                    pixf_neon = vdupq_n_f32(0.0f);
                    pixf_neon = vsetq_lane_f32(psrc[0], pixf_neon, 0);
                    pixf_neon = vsetq_lane_f32(psrc[1], pixf_neon, 1);
                    pixf_neon = vsetq_lane_f32(psrc[2], pixf_neon, 2);
                    wv_neon = vdupq_n_f32((float)weight);
                    acc_neon = vmlaq_f32(acc_neon, pixf_neon, wv_neon);
                    if (!bounded) {
                        pixf_neon = vabsq_f32(pixf_neon);
                        abs_neon = vmlaq_f32(abs_neon, pixf_neon,
                            vdupq_n_f32((float)fabs(weight)));
                        peak_neon = vmaxq_f32(peak_neon, pixf_neon);
                    }
#endif
                    total += weight;
                }
                if (total > 0.0) {
                    if (!bounded && contributors == 1) {
                        pos = (y * dstw + w) * depth;
                        memcpy(tmp + pos, src + last_pos,
                            3 * sizeof(float));
                        continue;
                    }
                    if (!bounded) {
#if defined(SIXEL_USE_SSE2)
                        _mm_storeu_ps(sum_buf, acc128);
                        _mm_storeu_ps(abs_buf, abs128);
                        _mm_storeu_ps(peak_buf, peak128);
#else
                        vst1q_f32(sum_buf, acc_neon);
                        vst1q_f32(abs_buf, abs_neon);
                        vst1q_f32(peak_buf, peak_neon);
#endif
                        if (sixel_scale_sum_unstable(
                                sum_buf, abs_buf, peak_buf, contributors)) {
                            goto float_x_scalar;
                        }
                    }
#if defined(SIXEL_USE_SSE2)
                    scalev128 = _mm_set1_ps((float)(1.0 / total));
                    acc128 = _mm_mul_ps(acc128, scalev128);
                    if (bounded) {
                        acc128 = _mm_max_ps(minv128,
                            _mm_min_ps(acc128, maxv128));
                    }
                    _mm_storeu_ps(vecbuf, acc128);
#else /* NEON */
                    scalev_neon = vdupq_n_f32(
                        (float)(1.0 / total));
                    acc_neon = vmulq_f32(acc_neon, scalev_neon);
                    if (bounded) {
                        acc_neon = vmaxq_f32(minv_neon,
                            vminq_f32(acc_neon, maxv_neon));
                    }
                    vst1q_f32(vecbuf, acc_neon);
#endif
                    pos = (y * dstw + w) * depth;
                    tmp[pos + 0] = vecbuf[0];
                    tmp[pos + 1] = vecbuf[1];
                    tmp[pos + 2] = vecbuf[2];
                }
            } else
#endif
            {
#if defined(SIXEL_USE_AVX) || defined(SIXEL_USE_SSE2) || \
    defined(SIXEL_USE_NEON)
float_x_scalar:
#endif
                total = 0.0;
                contributors = 0;
                for (i = 0; i < depth; i++) {
                    offsets[i] = 0.0;
                    correction[i] = 0.0;
                    reference[i] = 0.0;
                    constant[i] = 1;
                }
                for (x = x_first; x <= x_last; x++) {
                    diff_x = bounded
                        ? ((dstw >= srcw)
                            ? (x + 0.5) - center_x
                            : (x + 0.5) * dstw / srcw - center_x)
                        : ((x + 0.5) * dstw - (w + 0.5) * srcw)
                            / MAX(srcw, dstw);
                    weight = f_resample(fabs(diff_x));
                    if (!bounded && weight == 0.0) {
                        continue;
                    }
                    for (i = 0; i < depth; i++) {
                        pos = (y * srcw + x) * depth + i;
                        if (bounded) {
                            offsets[i] += src[pos] * weight;
                        } else {
                            if (contributors == 0) {
                                reference[i] = src[pos];
                            } else if (src[pos] != reference[i]) {
                                constant[i] = 0;
                            }
                            sixel_scale_sum_add(src[pos] * weight,
                                &offsets[i], &correction[i]);
                        }
                    }
                    ++contributors;
                    total += weight;
                }

                if (total > 0.0) {
                    for (i = 0; i < depth; i++) {
                        pos = (y * dstw + w) * depth + i;
                        value = offsets[i] / total;
                        if (!bounded) {
                            /*
                             * Constant and unary means are exact, even at
                             * FLT_MAX or at subnormal magnitudes.
                             */
                            value = constant[i] ? reference[i]
                                : (offsets[i] + correction[i]) / total;
                        }
                        if (!bounded && (!isfinite(value)
                                || fabs(value) > FLT_MAX)) {
                            goto bad_numeric;
                        }
                        tmp[pos] = bounded
                            ? sixel_clamp_unit_f32((float)value)
                            : (float)value;
                    }
                }
            }
        }
    }

    if (!bounded) {
        status = sixel_scale_float_range(tmp,
            tmp_bytes / sizeof(float), &maximum);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        /* Negative lobes can increase the intermediate peak magnitude. */
        simd_level = sixel_scale_simd_level();
        if (maximum > vector_limit) {
            simd_level = SIXEL_SIMD_LEVEL_SCALAR;
        }
    }

    for (h = 0; h < dsth; h++) {
        for (w = 0; w < dstw; w++) {
            total = 0.0;
            for (i = 0; i < depth; i++) {
                offsets[i] = 0.0;
            }

            if (dsth >= srch) {
                center_y = (h + 0.5) * srch / dsth;
                y_first = MAX((int)(center_y - n), 0);
                y_last = MIN((int)(center_y + n), srch - 1);
            } else {
                center_y = h + 0.5;
                y_first = MAX((int)floor((center_y - n) * srch / dsth), 0);
                y_last = MIN((int)floor((center_y + n) * srch / dsth),
                             srch - 1);
            }

#if defined(SIXEL_USE_AVX)
            if (depth == 3 && simd_level >= SIXEL_SIMD_LEVEL_AVX) {
                contributors = 0;
                last_pos = 0;
                acc256 = sixel_avx_zero_ps();
                abs256 = sixel_avx_zero_ps();
                peak256 = sixel_avx_zero_ps();

                for (y = y_first; y <= y_last; y++) {
                    diff_y = bounded
                        ? ((dsth >= srch)
                            ? (y + 0.5) - center_y
                            : (y + 0.5) * dsth / srch - center_y)
                        : ((y + 0.5) * dsth - (h + 0.5) * srch)
                            / MAX(srch, dsth);
                    weight = f_resample(fabs(diff_y));
                    if (!bounded && weight == 0.0) {
                        continue;
                    }
                    pos = (y * dstw + w) * depth;
                    if (weight != 0.0) {
                        ++contributors;
                        last_pos = pos;
                    }
                    pix256 = sixel_avx_load_rgb_f32(tmp + pos);
                    acc256 = sixel_avx_muladd_ps(acc256, pix256,
                        (float)weight);
                    if (!bounded) {
                        pix256 = sixel_avx_abs_ps(pix256);
                        abs256 = sixel_avx_muladd_ps(abs256, pix256,
                            (float)fabs(weight));
                        peak256 = sixel_avx_max_ps(peak256, pix256);
                    }
                    total += weight;
                }
                if (total > 0.0) {
                    pos = (h * dstw + w) * depth;
                    if (!bounded && contributors == 1) {
                        memcpy(dst + pos, tmp + last_pos,
                            3 * sizeof(float));
                    } else {
                        if (!bounded) {
                            sixel_avx_read_sum(acc256, abs256, peak256,
                                sum_buf, abs_buf, peak_buf);
                            if (sixel_scale_sum_unstable(
                                    sum_buf, abs_buf, peak_buf, contributors)) {
                                goto float_y_scalar;
                            }
                        }
                        sixel_avx_store_rgb_f32(acc256, total,
                            dst + pos, bounded);
                    }
                }
            } else
#endif
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
            if (depth == 3
# if defined(SIXEL_USE_SSE2)
                && simd_level >= SIXEL_SIMD_LEVEL_SSE2
# elif defined(SIXEL_USE_NEON)
                && simd_level >= SIXEL_SIMD_LEVEL_NEON
# endif
                ) {
                contributors = 0;
                last_pos = 0;
#if defined(SIXEL_USE_SSE2)
                acc128 = _mm_setzero_ps();
                abs128 = _mm_setzero_ps();
                peak128 = _mm_setzero_ps();
                minv128 = _mm_set1_ps(0.0f);
                maxv128 = _mm_set1_ps(1.0f);
#elif defined(SIXEL_USE_NEON)
                acc_neon = vdupq_n_f32(0.0f);
                abs_neon = vdupq_n_f32(0.0f);
                peak_neon = vdupq_n_f32(0.0f);
                minv_neon = vdupq_n_f32(0.0f);
                maxv_neon = vdupq_n_f32(1.0f);
#endif
                for (y = y_first; y <= y_last; y++) {
                    diff_y = bounded
                        ? ((dsth >= srch)
                            ? (y + 0.5) - center_y
                            : (y + 0.5) * dsth / srch - center_y)
                        : ((y + 0.5) * dsth - (h + 0.5) * srch)
                            / MAX(srch, dsth);
                    weight = f_resample(fabs(diff_y));
                    if (!bounded && weight == 0.0) {
                        continue;
                    }
                    pos = (y * dstw + w) * depth;
                    if (weight != 0.0) {
                        ++contributors;
                        last_pos = pos;
                    }
                    psrc = tmp + pos;
#if defined(SIXEL_USE_SSE2)
                    pixf128 = _mm_set_ps(
                        0.0f, psrc[2], psrc[1], psrc[0]);
                    wv128 = _mm_set1_ps((float)weight);
                    acc128 = _mm_add_ps(acc128,
                                        _mm_mul_ps(pixf128, wv128));
                    if (!bounded) {
                        pixf128 = _mm_andnot_ps(_mm_set1_ps(-0.0f),
                            pixf128);
                        abs128 = _mm_add_ps(abs128, _mm_mul_ps(pixf128,
                            _mm_set1_ps((float)fabs(weight))));
                        peak128 = _mm_max_ps(peak128, pixf128);
                    }
#else /* NEON */
                    /*
                     * Expand the RGB triple into a NEON vector without
                     * brace initialization to keep older toolchains
                     * happy.
                     */
                    pixf_neon = vdupq_n_f32(0.0f);
                    pixf_neon = vsetq_lane_f32(psrc[0], pixf_neon, 0);
                    pixf_neon = vsetq_lane_f32(psrc[1], pixf_neon, 1);
                    pixf_neon = vsetq_lane_f32(psrc[2], pixf_neon, 2);
                    wv_neon = vdupq_n_f32((float)weight);
                    acc_neon = vmlaq_f32(acc_neon, pixf_neon, wv_neon);
                    if (!bounded) {
                        pixf_neon = vabsq_f32(pixf_neon);
                        abs_neon = vmlaq_f32(abs_neon, pixf_neon,
                            vdupq_n_f32((float)fabs(weight)));
                        peak_neon = vmaxq_f32(peak_neon, pixf_neon);
                    }
#endif
                    total += weight;
                }
                if (total > 0.0) {
                    if (!bounded && contributors == 1) {
                        pos = (h * dstw + w) * depth;
                        memcpy(dst + pos, tmp + last_pos,
                            3 * sizeof(float));
                        continue;
                    }
                    if (!bounded) {
#if defined(SIXEL_USE_SSE2)
                        _mm_storeu_ps(sum_buf, acc128);
                        _mm_storeu_ps(abs_buf, abs128);
                        _mm_storeu_ps(peak_buf, peak128);
#else
                        vst1q_f32(sum_buf, acc_neon);
                        vst1q_f32(abs_buf, abs_neon);
                        vst1q_f32(peak_buf, peak_neon);
#endif
                        if (sixel_scale_sum_unstable(
                                sum_buf, abs_buf, peak_buf, contributors)) {
                            goto float_y_scalar;
                        }
                    }
#if defined(SIXEL_USE_SSE2)
                    scalev128 = _mm_set1_ps((float)(1.0 / total));
                    acc128 = _mm_mul_ps(acc128, scalev128);
                    if (bounded) {
                        acc128 = _mm_max_ps(minv128,
                            _mm_min_ps(acc128, maxv128));
                    }
                    _mm_storeu_ps(vecbuf, acc128);
#else /* NEON */
                    scalev_neon = vdupq_n_f32(
                        (float)(1.0 / total));
                    acc_neon = vmulq_f32(acc_neon, scalev_neon);
                    if (bounded) {
                        acc_neon = vmaxq_f32(minv_neon,
                            vminq_f32(acc_neon, maxv_neon));
                    }
                    vst1q_f32(vecbuf, acc_neon);
#endif
                    pos = (h * dstw + w) * depth;
                    dst[pos + 0] = vecbuf[0];
                    dst[pos + 1] = vecbuf[1];
                    dst[pos + 2] = vecbuf[2];
                }
            } else
#endif
            {
#if defined(SIXEL_USE_AVX) || defined(SIXEL_USE_SSE2) || \
    defined(SIXEL_USE_NEON)
float_y_scalar:
#endif
                total = 0.0;
                contributors = 0;
                for (i = 0; i < depth; i++) {
                    offsets[i] = 0.0;
                    correction[i] = 0.0;
                    reference[i] = 0.0;
                    constant[i] = 1;
                }
                for (y = y_first; y <= y_last; y++) {
                    diff_y = bounded
                        ? ((dsth >= srch)
                            ? (y + 0.5) - center_y
                            : (y + 0.5) * dsth / srch - center_y)
                        : ((y + 0.5) * dsth - (h + 0.5) * srch)
                            / MAX(srch, dsth);
                    weight = f_resample(fabs(diff_y));
                    if (!bounded && weight == 0.0) {
                        continue;
                    }
                    for (i = 0; i < depth; i++) {
                        pos = (y * dstw + w) * depth + i;
                        if (bounded) {
                            offsets[i] += tmp[pos] * weight;
                        } else {
                            if (contributors == 0) {
                                reference[i] = tmp[pos];
                            } else if (tmp[pos] != reference[i]) {
                                constant[i] = 0;
                            }
                            sixel_scale_sum_add(tmp[pos] * weight,
                                &offsets[i], &correction[i]);
                        }
                    }
                    ++contributors;
                    total += weight;
                }

                if (total > 0.0) {
                    for (i = 0; i < depth; i++) {
                        pos = (h * dstw + w) * depth + i;
                        value = offsets[i] / total;
                        if (!bounded) {
                            /*
                             * Constant and unary means are exact, even at
                             * FLT_MAX or at subnormal magnitudes.
                             */
                            value = constant[i] ? reference[i]
                                : (offsets[i] + correction[i]) / total;
                        }
                        if (!bounded && (!isfinite(value)
                                || fabs(value) > FLT_MAX)) {
                            goto bad_numeric;
                        }
                        dst[pos] = bounded
                            ? sixel_clamp_unit_f32((float)value)
                            : (float)value;
                    }
                }
            }
        }
    }

    if (!bounded) {
        status = sixel_scale_float_range(dst,
            dst_bytes / sizeof(float), &maximum);
    }
    goto end;

bad_numeric:
    sixel_helper_set_additional_message(
        "float resize: color result exceeds finite float32 storage.");
    status = SIXEL_BAD_INPUT;
end:
    sixel_allocator_free(allocator, tmp);
    return status;
}


SIXELAPI int
sixel_helper_scale_image(
    unsigned char       /* out */ *dst,
    unsigned char const /* in */  *src,                   /* source image data */
    int                 /* in */  srcw,                   /* source image width */
    int                 /* in */  srch,                   /* source image height */
    int                 /* in */  pixelformat,            /* one of enum pixelFormat */
    int                 /* in */  dstw,                   /* destination image width */
    int                 /* in */  dsth,                   /* destination image height */
    int                 /* in */  method_for_resampling,  /* one of methodForResampling */
    sixel_allocator_t   /* in */  *allocator)             /* allocator object */
{
    /*
     * Normalize layouts that are not three bytes per pixel, then scale to
     * the requested destination size.  The caller supplies an allocator
     * used for any temporary buffers required during conversion or filtering.
     */
    int depth;
    unsigned char *new_src = NULL;  /* optional converted source buffer */
    int nret;
    int new_pixelformat;

    depth = sixel_helper_compute_depth(pixelformat);

    /* Normalize layouts that are not already three bytes per pixel. */
    if (depth != 3) {
        new_src = (unsigned char *)sixel_allocator_malloc(allocator,
                                                          (size_t)(srcw * srch * 3));
        if (new_src == NULL) {
            return (-1);
        }
        nret = sixel_helper_normalize_pixelformat(new_src,
                                                  &new_pixelformat,
                                                  src, pixelformat,
                                                  srcw, srch);
        if (nret != 0) {
            sixel_allocator_free(allocator, new_src);
            return (-1);
        }

        src = new_src;  /* use converted buffer from here on */
    } else {
        new_pixelformat = pixelformat;
    }

    /*
     * Normalization can change the component count.  The scale loops must
     * therefore use the normalized layout for both source and destination.
     */
    depth = sixel_helper_compute_depth(new_pixelformat);

    /* choose re-sampling strategy */
    switch (method_for_resampling) {
    case SIXEL_RES_NEAREST:
        scale_without_resampling(dst, src, srcw, srch, dstw, dsth, depth);
        nret = SIXEL_OK;
        break;
    case SIXEL_RES_GAUSSIAN:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, gaussian, 1.0, allocator);
        break;
    case SIXEL_RES_HANNING:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, hanning, 1.0, allocator);
        break;
    case SIXEL_RES_HAMMING:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, hamming, 1.0, allocator);
        break;
    case SIXEL_RES_WELSH:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, welsh, 1.0, allocator);
        break;
    case SIXEL_RES_BICUBIC:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, bicubic, 2.0, allocator);
        break;
    case SIXEL_RES_LANCZOS2:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, lanczos2, 2.0, allocator);
        break;
    case SIXEL_RES_LANCZOS3:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, lanczos3, 3.0, allocator);
        break;
    case SIXEL_RES_LANCZOS4:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, lanczos4, 4.0, allocator);
        break;
    case SIXEL_RES_BILINEAR:
    default:
        nret = scale_with_resampling(dst, src, srcw, srch, dstw, dsth,
                                     depth, bilinear, 1.0, allocator);
        break;
    }

    /* release temporary copy created for pixel-format normalization */
    sixel_allocator_free(allocator, new_src);
    return nret;
}

typedef struct sixel_bilinear_taps {
    int first, count;
    double weights[17];
    double total;
} sixel_bilinear_taps_t;

int
sixel_scale_sdr_valid(sixel_ycbcr_sdr_t const *sdr)
{
    return sdr != NULL && sdr->struct_size >= sizeof(*sdr) &&
        sdr->eotf >= SIXEL_YCBCR_SDR_BT1886 &&
        sdr->eotf <= SIXEL_YCBCR_SDR_POWER &&
        isfinite(sdr->tone_gamma) && sdr->tone_gamma > 0.0 &&
        isfinite(1.0 / sdr->tone_gamma) && isfinite(sdr->exposure) &&
        exp2(sdr->exposure) > 0.0 && isfinite(exp2(sdr->exposure)) &&
        (sdr->eotf != SIXEL_YCBCR_SDR_POWER ||
         (isfinite(sdr->exponent) && sdr->exponent > 0.0));
}

double
sixel_scale_sdr_linear(sixel_ycbcr_sdr_t const *sdr, double signal)
{
    double light;

    if (sdr->eotf == SIXEL_YCBCR_SDR_LINEAR) {
        light = signal;
    } else {
        signal = fmax(signal, 0.0);
        switch (sdr->eotf) {
        case SIXEL_YCBCR_SDR_SRGB:
            light = signal <= 0.04045 ? signal / 12.92 :
                pow((signal + 0.055) / 1.055, 2.4);
            break;
        case SIXEL_YCBCR_SDR_BT709_INVERSE:
            light = signal < 4.5 * 0.018053968510807 ? signal / 4.5 :
                pow((signal + 0.099296826809442) / 1.099296826809442,
                    1.0 / 0.45);
            break;
        default:
            light = pow(signal, sdr->eotf == SIXEL_YCBCR_SDR_POWER ?
                        sdr->exponent : 2.4);
            break;
        }
    }
    if (sdr->tone_gamma == 1.0 && sdr->exposure == 0.0) return light;
    return copysign(pow(fabs(light), 1.0 / sdr->tone_gamma) *
                    exp2(sdr->exposure), light);
}

/* Same centers, support and edge normalization as the float RGB scaler.
 * With a shrink factor of at most eight the triangle spans at most 17 taps. */
static void
sixel_scale_bilinear_taps(sixel_bilinear_taps_t *taps, int pos,
                         int src, int dst)
{
    int i, last;
    double position, fraction;

    if (dst > src) {
        /* Magnification has a two-sample footprint in source coordinates.
         * Clamp the center before interpolating the outermost samples. */
        position = ((pos + 0.5) * src) / dst - 0.5;
        position = fmin(fmax(position, 0.0), src - 1.0);
        taps->first = (int)position;
        taps->count = taps->first < src - 1 ? 2 : 1;
        fraction = position - taps->first;
        taps->weights[0] = 1.0 - fraction;
        taps->weights[1] = fraction;
        taps->total = 1.0;
        return;
    }
    taps->first = MAX((int)floor(((pos - 0.5) * src) / dst), 0);
    last = MIN((int)floor(((pos + 1.5) * src) / dst), src - 1);
    taps->count = last - taps->first + 1;
    taps->total = 0.0;
    for (i = 0; i < taps->count; ++i) {
        taps->weights[i] = bilinear(fabs(
            ((taps->first + i + 0.5) * dst - (pos + 0.5) * src) / src));
        taps->total += taps->weights[i];
    }
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_scale_bilinear_rgbf32_rows(float *dst, int srcw, int srch,
    int dstw, int dsth, void (*read_row)(void *, int, float *),
    void *source, sixel_allocator_t *allocator)
{
    sixel_bilinear_taps_t *horizontal, vertical;
    sixel_bilinear_taps_t const *taps;
    float *scratch, *row, *ring, *out;
    float const *sample;
    double r, g, b, weight;
    size_t stride, ring_rows, offset;
    int x, y, k, next_row = 0;

    if (dstw < 1 || dsth < 1 || dstw > srcw || dsth > srch ||
            srcw > 8 * dstw || srch > 8 * dsth) {
        return SIXEL_NOT_IMPLEMENTED;
    }
    stride = (size_t)dstw * 3u;
    ring_rows = (2u * srch + dsth - 1u) / dsth + 1u;
    horizontal = sixel_allocator_malloc(allocator, dstw * sizeof(*horizontal));
    scratch = sixel_allocator_malloc(allocator,
        ((size_t)srcw * 3u + ring_rows * stride) * sizeof(float));
    if (horizontal == NULL || scratch == NULL) {
        sixel_allocator_free(allocator, horizontal);
        sixel_allocator_free(allocator, scratch);
        return SIXEL_BAD_ALLOCATION;
    }
    row = scratch;
    ring = scratch + (size_t)srcw * 3u;
    for (x = 0; x < dstw; ++x) {
        sixel_scale_bilinear_taps(&horizontal[x], x, srcw, dstw);
    }

    /* Successive vertical footprints share rows. Store only the rows
     * intersecting the current footprint and read each source row once. */
    for (y = 0; y < dsth; ++y) {
        sixel_scale_bilinear_taps(&vertical, y, srch, dsth);
        while (next_row < vertical.first + vertical.count) {
            read_row(source, next_row, row);
            out = ring + (next_row % ring_rows) * stride;
            for (x = 0; x < dstw; ++x, out += 3) {
                taps = &horizontal[x];
                sample = row + (size_t)taps->first * 3u;
                r = g = b = 0.0;
                for (k = 0; k < taps->count; ++k, sample += 3) {
                    weight = taps->weights[k];
                    r += sample[0] * weight;
                    g += sample[1] * weight;
                    b += sample[2] * weight;
                }
                out[0] = (float)(r / taps->total);
                out[1] = (float)(g / taps->total);
                out[2] = (float)(b / taps->total);
            }
            ++next_row;
        }
        offset = (size_t)vertical.first % ring_rows;
        for (x = 0; x < dstw; ++x, dst += 3) {
            r = g = b = 0.0;
            for (k = 0; k < vertical.count; ++k) {
                sample = ring + ((offset + k) % ring_rows) * stride + x * 3u;
                weight = vertical.weights[k];
                r += sample[0] * weight;
                g += sample[1] * weight;
                b += sample[2] * weight;
            }
            dst[0] = (float)(r / vertical.total);
            dst[1] = (float)(g / vertical.total);
            dst[2] = (float)(b / vertical.total);
        }
    }
    sixel_allocator_free(allocator, horizontal);
    sixel_allocator_free(allocator, scratch);
    return SIXEL_OK;
}

/* Compose the RGB raster's bilinear footprint with chroma reconstruction.
 * Keep the original footprint's normalization, including truncated edges. */
static void
sixel_scale_chroma_taps(sixel_bilinear_taps_t *taps, int src,
                       int phase, int nearest)
{
    sixel_bilinear_taps_t chroma = {0};
    int count = (src + 1) / 2;
    int first, second = 0, i;
    float fraction;

    chroma.total = taps->total;
    for (i = 0; i < taps->count; ++i) {
        sixel_scale_ycbcr_axis(taps->first + i, phase, 1, count, nearest,
                              &first, &second, &fraction);
        if (i == 0) {
            chroma.first = first;
        }
        chroma.weights[first - chroma.first] +=
            taps->weights[i] * (1.0 - fraction);
        chroma.weights[second - chroma.first] += taps->weights[i] * fraction;
    }
    chroma.count = second - chroma.first + 1;
    *taps = chroma;
}

/* Cache only horizontally filtered rows in the current vertical footprint.
 * NV12 uses the original interleaved storage with a two-byte sample step. */
static void
sixel_scale_ycbcr_plane(float *dst, int dstw, int dsth,
    sixel_frame_plane_view_t const *plane, int offset, int spacing,
    int srcw, int srch, int xphase, int yphase, int nearest,
    sixel_bilinear_taps_t *horizontal, float *ring, size_t ring_rows)
{
    sixel_bilinear_taps_t vertical;
    sixel_bilinear_taps_t const *taps;
    float const *rows[17];
    float *line;
    unsigned char const *row, *sample;
    double sum;
    int x, y, k, next_row = 0;

    for (x = 0; x < dstw; ++x) {
        sixel_scale_bilinear_taps(&horizontal[x], x, srcw, dstw);
        if (xphase >= 0) {
            sixel_scale_chroma_taps(&horizontal[x], srcw, xphase, nearest);
        }
    }
    for (y = 0; y < dsth; ++y) {
        sixel_scale_bilinear_taps(&vertical, y, srch, dsth);
        if (yphase >= 0) {
            sixel_scale_chroma_taps(&vertical, srch, yphase, nearest);
        }
        while (next_row < vertical.first + vertical.count) {
            row = (unsigned char const *)plane->base + plane->row0_offset +
                  next_row * plane->stride_bytes + offset;
            line = ring + (next_row % ring_rows) * dstw;
            for (x = 0; x < dstw; ++x) {
                taps = &horizontal[x];
                sample = row + taps->first * spacing;
                sum = 0.0;
                for (k = 0; k < taps->count; ++k) {
                    sum += sample[k * spacing] * taps->weights[k];
                }
                line[x] = (float)(sum / taps->total);
            }
            ++next_row;
        }
        for (k = 0; k < vertical.count; ++k) {
            rows[k] = ring + ((vertical.first + k) % ring_rows) * dstw;
        }
        for (x = 0; x < dstw; ++x, dst += 3) {
            sum = 0.0;
            for (k = 0; k < vertical.count; ++k) {
                sum += rows[k][x] * vertical.weights[k];
            }
            *dst = (float)(sum / vertical.total);
        }
    }
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_scale_bilinear_ycbcr420(float *dst, sixel_ycbcr_frame_view_t const *view,
    int dstw, int dsth, int xphase, int yphase, int nearest,
    sixel_allocator_t *allocator)
{
    sixel_bilinear_taps_t *taps;
    float *ring;
    size_t ring_rows;
    int nv12 = view->plane_count == 2;

    if (dstw < 1 || dsth < 1 || dstw > view->width || dsth > view->height ||
        view->width > 8 * dstw || view->height > 8 * dsth) {
        return SIXEL_NOT_IMPLEMENTED;
    }
    ring_rows = (2u * view->height + dsth - 1u) / dsth + 1u;
    taps = sixel_allocator_malloc(allocator, dstw * sizeof(*taps));
    ring = sixel_allocator_malloc(allocator, ring_rows * dstw * sizeof(float));
    if (taps == NULL || ring == NULL) {
        sixel_allocator_free(allocator, taps);
        sixel_allocator_free(allocator, ring);
        return SIXEL_BAD_ALLOCATION;
    }
    sixel_scale_ycbcr_plane(dst, dstw, dsth, &view->planes[0], 0, 1,
        view->width, view->height, -1, -1, 0, taps, ring, ring_rows);
    sixel_scale_ycbcr_plane(dst + 1, dstw, dsth, &view->planes[1], 0, 1 + nv12,
        view->width, view->height, xphase, yphase, nearest,
        taps, ring, ring_rows);
    sixel_scale_ycbcr_plane(dst + 2, dstw, dsth, &view->planes[2 - nv12],
        nv12, 1 + nv12, view->width, view->height, xphase, yphase, nearest,
        taps, ring, ring_rows);
    sixel_allocator_free(allocator, taps);
    sixel_allocator_free(allocator, ring);
    return SIXEL_OK;
}

void
sixel_scale_ycbcr_gpu_axis(sixel_ycbcr_gpu_taps_t *out, int src, int dst,
                          int phase, int nearest)
{
    sixel_bilinear_taps_t taps;
    int x, i, n;

    for (x = 0; x < dst; ++x) {
        sixel_scale_bilinear_taps(&taps, x, src, dst);
        if (phase >= 0) {
            sixel_scale_chroma_taps(&taps, src, phase, nearest);
        }
        i = 0;
        while (taps.weights[i] == 0.0) {
            ++i;
        }
        while (taps.weights[taps.count - 1] == 0.0) {
            --taps.count;
        }
        out[x].first = taps.first + i;
        out[x].count = taps.count - i;
        for (n = 0; n < out[x].count; ++n) {
            out[x].weights[n] = (float)(taps.weights[i + n] / taps.total);
        }
    }
}

struct sixel_scale_host_filter {
    sixel_bilinear_taps_t *horizontal, *vertical;
    float *ring, *input, *output;
    int width, channels, ring_rows, next, luma_ratio;
};

void
sixel_scale_host_filter_free(sixel_scale_host_filter_t *filter,
                            sixel_allocator_t *allocator)
{
    if (filter != NULL) {
        sixel_allocator_free(allocator, filter->horizontal);
        sixel_allocator_free(allocator, filter->vertical);
        sixel_allocator_free(allocator, filter->ring);
        sixel_allocator_free(allocator, filter);
    }
}

sixel_scale_host_filter_t *
sixel_scale_host_filter_new(int sw, int sh, int dw, int dh, int channels,
    int xphase, int yphase, int nearest, sixel_allocator_t *allocator)
{
    sixel_scale_host_filter_t *filter;
    int i, k, skip, axis, src[2], dst[2], phase[2];
    size_t row_samples, samples;
    sixel_bilinear_taps_t *taps[2], *t;

    filter = sixel_allocator_calloc(allocator, 1, sizeof(*filter));
    if (filter == NULL) {
        return NULL;
    }
    filter->width = dw;
    filter->channels = channels;
    if (channels == 1 && xphase < 0 && sw % dw == 0) {
        filter->luma_ratio = sw / dw;
    }
    filter->ring_rows = (2 * sh + dh - 1) / dh + 1;
    row_samples = (size_t)dw * channels;
    samples = (filter->ring_rows + 1u) * row_samples;
    filter->horizontal = sixel_allocator_malloc(allocator,
                                                dw * sizeof(*t));
    filter->vertical = sixel_allocator_malloc(allocator, dh * sizeof(*t));
    filter->ring = sixel_allocator_malloc(allocator,
        (samples + (size_t)sw * channels) * sizeof(float));
    if (!filter->horizontal || !filter->vertical || !filter->ring) {
        sixel_scale_host_filter_free(filter, allocator);
        return NULL;
    }
    filter->output = filter->ring + filter->ring_rows * row_samples;
    filter->input = filter->ring + samples;
    src[0] = sw;
    src[1] = sh;
    dst[0] = dw;
    dst[1] = dh;
    phase[0] = xphase;
    phase[1] = yphase;
    taps[0] = filter->horizontal;
    taps[1] = filter->vertical;
    for (axis = 0; axis < 2; ++axis) {
        for (i = 0; i < dst[axis]; ++i) {
            t = &taps[axis][i];
            sixel_scale_bilinear_taps(t, i, src[axis], dst[axis]);
            if (phase[axis] >= 0) {
                sixel_scale_chroma_taps(t, src[axis], phase[axis], nearest);
            }
            /* Trim zero-weight endpoints while retaining at least one tap. */
            while (channels == 1 && t->count > 1 &&
                    t->weights[t->count - 1] == 0.0) {
                --t->count;
            }
            skip = 0;
            while (channels == 1 && skip + 1 < t->count &&
                    t->weights[skip] == 0.0) {
                ++skip;
            }
            t->first += skip;
            t->count -= skip;
            for (k = 0; k < t->count; ++k) {
                t->weights[k] = t->weights[k + skip] / t->total;
            }
        }
    }
    return filter;
}

/* The one-to-three tap cases cover equal-size chroma, and most taps at
 * common video shrink factors. Keep a compact loop for wide footprints. */
static double
sixel_scale_host_byte_dot(unsigned char const *p, int spacing,
                          sixel_bilinear_taps_t const *taps)
{
    double const *w = taps->weights;
    double sum;
    int k;

    switch (taps->count) {
    case 1:
        return p[0];
    case 2:
        return p[0] * w[0] + p[spacing] * w[1];
    case 3:
        return p[0] * w[0] + p[spacing] * w[1] + p[2 * spacing] * w[2];
    case 4:
        return p[0] * w[0] + p[spacing] * w[1] +
               p[2 * spacing] * w[2] + p[3 * spacing] * w[3];
    default:
        sum = 0.0;
        for (k = 0; k < taps->count; ++k) {
            sum += p[k * spacing] * w[k];
        }
        return sum;
    }
}

#ifdef SIXEL_USE_NEON
/* Accel: SCALE-RESAMPLE neon */
static void
sixel_scale_host_luma_neon(float *out, unsigned char const *src,
                           int ratio, int first, int end)
{
    uint8x8x2_t left2, right2;
    uint8x8x3_t left3, right3;
    uint16x8_t sum;
    unsigned char const *p;
    int x;
#if !SIXEL_SIMD_NEON_A64
    uint16_t codes[8];
    int i;
#endif

    for (x = first; x < end; x += 8) {
        p = src + ratio * x - 1;
        if (ratio == 2) {
            /* Two luma pixels per step and the inner [1, 3, 3, 1] taps. */
            left2 = vld2_u8(p);
            right2 = vld2_u8(p + 2);
            sum = vmull_u8(left2.val[1], vdup_n_u8(3));
            sum = vmlal_u8(sum, right2.val[0], vdup_n_u8(3));
            sum = vaddw_u8(vaddw_u8(sum, left2.val[0]), right2.val[1]);
            vst1q_f32(out + x, vmulq_n_f32(vcvtq_f32_u32(
                vmovl_u16(vget_low_u16(sum))), 0.125f));
            vst1q_f32(out + x + 4, vmulq_n_f32(vcvtq_f32_u32(
                vmovl_u16(vget_high_u16(sum))), 0.125f));
        } else {
            /* Three luma pixels per step and the inner [1, 2, 3, 2, 1] taps.
             * Divide exactly as on the scalar path before rounding to float. */
            left3 = vld3_u8(p);
            right3 = vld3_u8(p + 3);
            sum = vmull_u8(left3.val[2], vdup_n_u8(3));
            sum = vmlal_u8(sum, left3.val[1], vdup_n_u8(2));
            sum = vmlal_u8(sum, right3.val[0], vdup_n_u8(2));
            sum = vaddw_u8(vaddw_u8(sum, left3.val[0]), right3.val[1]);
#if SIXEL_SIMD_NEON_A64
            vst1q_f32(out + x, vdivq_f32(vcvtq_f32_u32(
                vmovl_u16(vget_low_u16(sum))), vdupq_n_f32(9.0f)));
            vst1q_f32(out + x + 4, vdivq_f32(vcvtq_f32_u32(
                vmovl_u16(vget_high_u16(sum))), vdupq_n_f32(9.0f)));
#else
            vst1q_u16(codes, sum);
            for (i = 0; i < 8; ++i) {
                out[x + i] = (float)(codes[i] / 9.0);
            }
#endif
        }
    }
}
#endif

static void
sixel_scale_host_byte_row(sixel_scale_host_filter_t const *filter,
    float *out, unsigned char const *bytes, int spacing, int simd_level)
{
    sixel_bilinear_taps_t const *taps;
    int x = 0;
#ifdef SIXEL_USE_NEON
    int end;
#endif

    if (filter->luma_ratio == 1) {
        for (x = 0; x < filter->width; ++x) {
            out[x] = (float)bytes[x];
        }
        return;
    }
#ifdef SIXEL_USE_NEON
    if (simd_level >= SIXEL_SIMD_LEVEL_NEON && filter->width >= 10 &&
        (filter->luma_ratio == 2 || filter->luma_ratio == 3)) {
        /* Leave the first and last pixels and any short tail to the exact
         * edge footprints, including the unused lanes read by vld3_u8. */
        end = 1 + ((filter->width - 2) / 8) * 8;
        out[0] = (float)sixel_scale_host_byte_dot(bytes, 1,
                                                filter->horizontal);
        sixel_scale_host_luma_neon(out, bytes, filter->luma_ratio, 1, end);
        x = end;
    }
#else
    (void)simd_level;
#endif
    for (; x < filter->width; ++x) {
        taps = &filter->horizontal[x];
        out[x] = (float)sixel_scale_host_byte_dot(
            bytes + taps->first * spacing, spacing, taps);
    }
}

float *
sixel_scale_host_filter_row(sixel_scale_host_filter_t *filter, int y,
    unsigned char const *row0, ptrdiff_t stride, int spacing,
    void (*read_row)(void *, int, float *), void *context, int simd_level)
{
    sixel_bilinear_taps_t const *vertical, *taps;
    unsigned char const *bytes;
    float *line;
    float const *rows[17];
    double sum;
    int channels, samples, x, c, k, base;
    double const *w;

    if (y == 0) {
        filter->next = 0;
    }
    channels = filter->channels;
    samples = filter->width * channels;
    vertical = &filter->vertical[y];
    while (filter->next < vertical->first + vertical->count) {
        line = filter->ring + (filter->next % filter->ring_rows) * samples;
        if (read_row != NULL) {
            read_row(context, filter->next, filter->input);
            for (x = 0; x < filter->width; ++x) {
                taps = &filter->horizontal[x];
                base = taps->first * channels;
                for (c = 0; c < channels; ++c) {
                    sum = 0.0;
                    for (k = 0; k < taps->count; ++k) {
                        sum += filter->input[base + k * channels + c] *
                               taps->weights[k];
                    }
                    *line++ = (float)sum;
                }
            }
        } else {
            bytes = row0 + filter->next * stride;
            sixel_scale_host_byte_row(filter, line, bytes, spacing,
                                      simd_level);
        }
        ++filter->next;
    }
    for (k = 0; k < vertical->count; ++k) {
        rows[k] = filter->ring + samples *
            ((vertical->first + k) % filter->ring_rows);
    }
    w = vertical->weights;
    switch (vertical->count) {
    case 1:
        /* Only the RGB caller is allowed to edit its output row. */
        if (read_row == NULL) {
            return (float *)rows[0];
        }
        memcpy(filter->output, rows[0], (size_t)samples * sizeof(float));
        break;
    case 2:
        for (x = 0; x < samples; ++x) {
            filter->output[x] = (float)(rows[0][x] * w[0] + rows[1][x] * w[1]);
        }
        break;
    case 3:
        for (x = 0; x < samples; ++x) {
            filter->output[x] = (float)(rows[0][x] * w[0] + rows[1][x] * w[1] +
                                        rows[2][x] * w[2]);
        }
        break;
    case 4:
        for (x = 0; x < samples; ++x) {
            filter->output[x] = (float)(rows[0][x] * w[0] + rows[1][x] * w[1] +
                                        rows[2][x] * w[2] + rows[3][x] * w[3]);
        }
        break;
    default:
        for (x = 0; x < samples; ++x) {
            sum = 0.0;
            for (k = 0; k < vertical->count; ++k) {
                sum += rows[k][x] * w[k];
            }
            filter->output[x] = (float)sum;
        }
        break;
    }
    return filter->output;
}

/* Accel: SCALE-YCBCR-RGB8 scalar */
static unsigned char
sixel_scale_sat_rgb8(float value)
{
    float saturated = value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value;

#if SIXEL_SIMD_NEON_A64
    return (unsigned char)fmaf(saturated, 255.0f, 0.5f);
#else
    return (unsigned char)(saturated * 255.0f + 0.5f);
#endif
}

#ifdef SIXEL_USE_NEON
/* Accel: SCALE-YCBCR-RGB8 neon */
static inline uint16x4_t
sixel_scale_sat_rgb8_neon(float32x4_t value)
{
    value = vmaxq_f32(vdupq_n_f32(0.0f),
                     vminq_f32(vdupq_n_f32(1.0f), value));
#if SIXEL_SIMD_NEON_A64
    value = vfmaq_n_f32(vdupq_n_f32(0.5f), value, 255.0f);
#else
    value = vaddq_f32(vmulq_n_f32(value, 255.0f), vdupq_n_f32(0.5f));
#endif
    return vmovn_u32(vcvtq_u32_f32(value));
}

/* Accel: SCALE-YCBCR-RGB8 neon */
static inline void
sixel_scale_ycbcr_neon(float const *const planes[3], int x,
    float offset, float scale, float const m[4], uint16x4_t rgb[3])
{
    float32x4_t y, cb, cr, r, g, b;

    y = vmulq_n_f32(vsubq_f32(vld1q_f32(planes[0] + x),
                             vdupq_n_f32(offset)), scale);
    cb = vsubq_f32(vld1q_f32(planes[1] + x), vdupq_n_f32(128.0f));
    cr = vsubq_f32(vld1q_f32(planes[2] + x), vdupq_n_f32(128.0f));
#if SIXEL_SIMD_NEON_A64
    /* Match the scalar rounding at half-byte boundaries on ARM64. */
    r = vfmaq_n_f32(y, cr, m[0]);
    g = vfmsq_n_f32(vfmsq_n_f32(y, cb, m[1]), cr, m[2]);
    b = vfmaq_n_f32(y, cb, m[3]);
#else
    r = vaddq_f32(y, vmulq_n_f32(cr, m[0]));
    g = vsubq_f32(vsubq_f32(y, vmulq_n_f32(cb, m[1])),
                  vmulq_n_f32(cr, m[2]));
    b = vaddq_f32(y, vmulq_n_f32(cb, m[3]));
#endif
    rgb[0] = sixel_scale_sat_rgb8_neon(r);
    rgb[1] = sixel_scale_sat_rgb8_neon(g);
    rgb[2] = sixel_scale_sat_rgb8_neon(b);
}
#endif

/* Accel: SCALE-YCBCR-RGB8 scalar neon */
void
sixel_scale_pack_ycbcr_rgb8(unsigned char *dst, float const *const planes[3],
    int width, float offset, float scale, float const matrix[4],
    int simd_level)
{
    int x = 0;
    float y, cb, cr, r, g, b;
#ifdef SIXEL_USE_NEON
    uint16x4_t lo[3], hi[3];
    uint8x8x3_t rgb;
    int i;

    if (simd_level >= SIXEL_SIMD_LEVEL_NEON) {
        for (; x <= width - 8; x += 8) {
            sixel_scale_ycbcr_neon(planes, x, offset, scale, matrix, lo);
            sixel_scale_ycbcr_neon(planes, x + 4, offset, scale, matrix, hi);
            for (i = 0; i < 3; ++i) {
                rgb.val[i] = vmovn_u16(vcombine_u16(lo[i], hi[i]));
            }
            vst3_u8(dst + 3 * x, rgb);
        }
    }
#else
    (void)simd_level;
#endif
    for (; x < width; ++x) {
        y = (planes[0][x] - offset) * scale;
        cb = planes[1][x] - 128.0f;
        cr = planes[2][x] - 128.0f;
#if SIXEL_SIMD_NEON_A64
        r = fmaf(cr, matrix[0], y);
        g = fmaf(-cr, matrix[2], fmaf(-cb, matrix[1], y));
        b = fmaf(cb, matrix[3], y);
#else
        r = y + matrix[0] * cr;
        g = y - matrix[1] * cb - matrix[2] * cr;
        b = y + matrix[3] * cb;
#endif
        dst[3 * x] = sixel_scale_sat_rgb8(r);
        dst[3 * x + 1] = sixel_scale_sat_rgb8(g);
        dst[3 * x + 2] = sixel_scale_sat_rgb8(b);
    }
}

static int
sixel_scale_image_float32(
    float             /* out */ *dst,
    float const       /* in */  *src,
    int               /* in */  srcw,
    int               /* in */  srch,
    int               /* in */  pixelformat,
    int               /* in */  dstw,
    int               /* in */  dsth,
    int               /* in */  method_for_resampling,
    sixel_allocator_t /* in */  *allocator,
    int bounded)
{
    int depth;
    int depth_bytes;
    double maximum;
    SIXELSTATUS status;

    if (!bounded && (dst == NULL || src == NULL
            || srcw <= 0 || srch <= 0 || dstw <= 0 || dsth <= 0
            || (pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32
                && pixelformat != SIXEL_PIXELFORMAT_LINEARRGBFLOAT32))) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (!bounded
            && ((size_t)MAX(srcw, dstw) > SIZE_MAX
                / (size_t)MAX(srch, dsth) / (3u * sizeof(float)))) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }

    depth_bytes = sixel_helper_compute_depth(pixelformat);
    if (depth_bytes <= 0) {
        return (-1);
    }

    depth = depth_bytes / (int)sizeof(float);
    if (depth * (int)sizeof(float) != depth_bytes) {
        return (-1);
    }

    switch (method_for_resampling) {
    case SIXEL_RES_NEAREST:
        if (!bounded) {
            status = sixel_scale_float_range(src,
                (size_t)srcw * (size_t)srch * (size_t)depth, &maximum);
            if (SIXEL_FAILED(status)) {
                return status;
            }
        }
        scale_without_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth);
        return SIXEL_OK;
    case SIXEL_RES_GAUSSIAN:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            gaussian, 1.0, allocator, bounded);
    case SIXEL_RES_HANNING:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            hanning, 1.0, allocator, bounded);
    case SIXEL_RES_HAMMING:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            hamming, 1.0, allocator, bounded);
    case SIXEL_RES_WELSH:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            welsh, 1.0, allocator, bounded);
    case SIXEL_RES_BICUBIC:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            bicubic, 2.0, allocator, bounded);
    case SIXEL_RES_LANCZOS2:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            lanczos2, 2.0, allocator, bounded);
    case SIXEL_RES_LANCZOS3:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            lanczos3, 3.0, allocator, bounded);
    case SIXEL_RES_LANCZOS4:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            lanczos4, 4.0, allocator, bounded);
    case SIXEL_RES_BILINEAR:
    default:
        return scale_with_resampling_float32(
            dst, src, srcw, srch, dstw, dsth, depth,
            bilinear, 1.0, allocator, bounded);
    }
}


SIXEL_INTERNAL_API int
sixel_helper_scale_image_float32(
    float *dst,
    float const *src,
    int srcw,
    int srch,
    int pixelformat,
    int dstw,
    int dsth,
    int method_for_resampling,
    sixel_allocator_t *allocator)
{
    return sixel_scale_image_float32(dst, src, srcw, srch, pixelformat,
        dstw, dsth, method_for_resampling, allocator, 1);
}

SIXEL_INTERNAL_API int
sixel_scale_image_rgbf32(
    float *dst,
    float const *src,
    int srcw,
    int srch,
    int pixelformat,
    int dstw,
    int dsth,
    int method_for_resampling,
    sixel_allocator_t *allocator)
{
    return sixel_scale_image_float32(dst, src, srcw, srch, pixelformat,
        dstw, dsth, method_for_resampling, allocator, 0);
}

#if defined(__GNUC__) && !defined(__clang__) && !defined(__PCC__)
# pragma GCC diagnostic pop
#endif

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
