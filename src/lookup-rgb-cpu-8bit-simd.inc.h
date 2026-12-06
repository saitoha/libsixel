/* SPDX-License-Identifier: MIT */

#ifndef LIBSIXEL_LOOKUP_RGB_CPU_8BIT_SIMD_INC_H
#define LIBSIXEL_LOOKUP_RGB_CPU_8BIT_SIMD_INC_H

#include <stddef.h>
#include <stdint.h>

#include <sixel.h>

#include "simd-config.h"

#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
# include <arm_neon.h>
#endif

enum { SIXEL_LOOKUP_RGB8_RUN = 32 };

#if SIXEL_SIMD_NEON_DOTPROD || SIXEL_SIMD_NEON_I8MM
static uint32_t
sixel_lookup_rgb8_pack(unsigned char const *rgb)
{
    return (uint32_t)rgb[0] | ((uint32_t)rgb[1] << 8)
        | ((uint32_t)rgb[2] << 16);
}
#endif

#if SIXEL_SIMD_NEON_DOTPROD
/* Accel: LOOKUP-BLOCKCULL neon */
/* Accel: LOOKUP-NONE neon */
SIXEL_TARGET_NEON_DOTPROD
static void
sixel_lookup_rgb8_dotprod(unsigned char const *pixels, size_t n,
                          int pixel_stride, uint32_t const *colors,
                          int ncandidates, sixel_index_t *indexes,
                          int result_stride)
{
    uint32_t words[SIXEL_LOOKUP_RGB8_RUN];
    uint32_t best[4];
    uint8x16_t query, color, delta;
    uint32x4_t minimum, distance, score;
    size_t i, lane, tail;
    int j;

    for (i = 0; i < n; ++i) {
        words[i] = sixel_lookup_rgb8_pack(pixels);
        if (i + 1 < n) {
            pixels += pixel_stride;
        }
    }
    for (; (i & 3U) != 0U; ++i) {
        words[i] = words[n - 1];
    }
    for (i = 0; i < n; i += 4) {
        query = vreinterpretq_u8_u32(vld1q_u32(words + i));
        minimum = vdupq_n_u32(UINT32_MAX);
        for (j = 0; j < ncandidates; ++j) {
            color = vreinterpretq_u8_u32(vdupq_n_u32(colors[j] & 0xffffffU));
            delta = vabdq_u8(query, color);
            distance = vdotq_u32(vdupq_n_u32(0), delta, delta);
            score = vsliq_n_u32(vdupq_n_u32(colors[j] >> 24), distance, 8);
            minimum = vminq_u32(minimum, score);
        }
        vst1q_u32(best, minimum);
        tail = n - i < 4 ? n - i : 4;
        for (lane = 0; lane < tail; ++lane) {
            indexes[(ptrdiff_t)(i + lane) * result_stride] =
                (sixel_index_t)(best[lane] & 255U);
        }
    }
}
#endif

#if SIXEL_SIMD_NEON_I8MM
static uint64_t
sixel_lookup_rgb8_pair(uint32_t left, uint32_t right)
{
    return (uint64_t)left | ((uint64_t)right << 32);
}

static uint32_t
sixel_lookup_rgb8_bias(unsigned char const *rgb)
{
    return (uint32_t)(3 * 255 * 255
        + rgb[0] * rgb[0] + rgb[1] * rgb[1] + rgb[2] * rgb[2]) << 8;
}

/* Accel: LOOKUP-BLOCKCULL neon */
/* Accel: LOOKUP-NONE neon */
SIXEL_TARGET_NEON_I8MM
static void
sixel_lookup_rgb8_i8mm(unsigned char const *pixels, size_t n,
                       int pixel_stride, uint64_t const *colors,
                       uint64_t const *bias, int pairs, sixel_index_t *indexes,
                       int result_stride)
{
    uint64_t words[SIXEL_LOOKUP_RGB8_RUN];
    uint32_t best[4];
    uint8x16_t query_lo, query_hi, color;
    uint32x4_t minimum_lo, minimum_hi, dot_lo, dot_hi, offset;
    size_t i, lane, tail;
    int j;

    for (i = 0; i < n; ++i) {
        words[i] = sixel_lookup_rgb8_pack(pixels);
        if (i + 1 < n) {
            pixels += pixel_stride;
        }
    }
    for (; (i & 3U) != 0U; ++i) {
        words[i] = words[n - 1];
    }
    for (i = 0; i < n; i += 4) {
        /* Each UMMLA scores two queries against two colors. Both query
         * pairs reuse the same packed colors and biases. */
        query_lo = vreinterpretq_u8_u64(vld1q_u64(words + i));
        query_hi = vreinterpretq_u8_u64(vld1q_u64(words + i + 2));
        minimum_lo = minimum_hi = vdupq_n_u32(UINT32_MAX);
        for (j = 0; j < pairs; ++j) {
            color = vreinterpretq_u8_u64(vld1q_u64(colors + j * 2));
            dot_lo = vmmlaq_u32(vdupq_n_u32(0), query_lo, color);
            dot_hi = vmmlaq_u32(vdupq_n_u32(0), query_hi, color);
            /* The query norm is common across colors. Add the largest
             * possible RGB norm to keep the packed score unsigned. */
            offset = vreinterpretq_u32_u64(vld1q_dup_u64(bias + j));
            minimum_lo = vminq_u32(minimum_lo,
                vsubq_u32(offset, vshlq_n_u32(dot_lo, 9)));
            minimum_hi = vminq_u32(minimum_hi,
                vsubq_u32(offset, vshlq_n_u32(dot_hi, 9)));
        }
        vst1q_u32(best, vpminq_u32(minimum_lo, minimum_hi));
        tail = n - i < 4 ? n - i : 4;
        for (lane = 0; lane < tail; ++lane) {
            indexes[(ptrdiff_t)(i + lane) * result_stride] =
                (sixel_index_t)(best[lane] & 255U);
        }
    }
}
#endif


#endif /* LIBSIXEL_LOOKUP_RGB_CPU_8BIT_SIMD_INC_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
