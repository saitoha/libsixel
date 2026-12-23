/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#include "simd-config.h"
#endif

#include <math.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <float.h>

#include <sixel.h>
#include "pixelformat.h"

#include "colorspace.h"
#include "cpu.h"
#include "loader-common.h"
#include "pthread-once.h"
#include "timeline-logger.h"
#include "threading.h"
#include "options.h"
#if SIXEL_ENABLE_THREADS
# include <6cells.h>
#endif
#include "compat_stub.h"

#if defined(_MSC_VER)
/*
 * Provide a C99-friendly alignment annotation for stack buffers used by
 * SIMD helpers.  This keeps the build compatible with compilers that do
 * not support C11 alignas.
 */
# define SIXEL_ALIGNAS(bytes) __declspec(align(bytes))
#elif defined(__GNUC__) || defined(__clang__)
# define SIXEL_ALIGNAS(bytes) __attribute__((aligned(bytes)))
#else
# define SIXEL_ALIGNAS(bytes)
#endif

/*
 * pixelformat layout
 */
typedef struct sixel_pixelformat_layout {
    int step;
    int index_r;
    int index_g;
    int index_b;
} sixel_pixelformat_layout_t;

static inline unsigned char
sixel_oklab_encode_L(double L);
static inline unsigned char
sixel_oklab_encode_ab(double value);
static inline double
sixel_oklab_decode_ab(unsigned char v);
static SIXELSTATUS
sixel_convert_pixels_via_linear(unsigned char *pixels,
                                size_t size,
                                int pixelformat,
                                int colorspace_src,
                                int colorspace_dst);

#if SIXEL_ENABLE_THREADS
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) && \
        !defined(WITH_WINPTHREAD)
#  define SIXEL_COLORSPACE_USE_WIN32_ONCE 1
#  include <windows.h>
static INIT_ONCE sixel_colorspace_once = INIT_ONCE_STATIC_INIT;
static INIT_ONCE sixel_colorspace_parallel_min_pixels_once =
    INIT_ONCE_STATIC_INIT;
# else
#  include <pthread.h>
SIXEL_PTHREAD_ONCE_DECLARE(sixel_colorspace_once);
SIXEL_PTHREAD_ONCE_DECLARE(sixel_colorspace_parallel_min_pixels_once);
# endif
#endif

#if SIXEL_SIMD_SSE2
# include <emmintrin.h>
# define SIXEL_USE_SSE2 1
#endif

#if SIXEL_SIMD_NEON
# include <arm_neon.h>
# define SIXEL_USE_NEON 1
#endif

#define SIXEL_COLORSPACE_LUT_SIZE 256
#define SIXEL_OKLAB_AB_OFFSET 0.5
#define SIXEL_OKLAB_AB_SCALE  255.0
#define SIXEL_CIELAB_AB_SCALE 128.0
#define SIXEL_CIELAB_L_SCALE  100.0
#define SIXEL_CIELAB_AB_LIMIT 1.5
/* A common divisor preserves DIN99d Euclidean distance on all three axes. */
#define SIXEL_DIN99D_SCALE   100.0

static const double sixel_linear_srgb_to_smptec_matrix[3][3] = {
    { 1.0651944799343782, -0.05539144537002962, -0.009975616485882548 },
    { -0.019633066659433226,  1.0363870284433383, -0.016731961783904975 },
    { 0.0016324889176928742,  0.004413466273704836,  0.994192644808602 }
};

static const double sixel_linear_smptec_to_srgb_matrix[3][3] = {
    { 0.9397048483892231,  0.05018036042570272,  0.010273409684415205 },
    { 0.01777536262173348, 0.9657705626655305,  0.01643197976410589 },
    { -0.0016219271954016755, -0.00436969856687614,  1.0057514450874723 }
};

#if defined(SIXEL_USE_NEON)
/* Accel: COLORSPACE-GAMMA-LUT neon */
static uint8x16x4_t sixel_neon_gamma_to_linear[4];
/* Accel: COLORSPACE-GAMMA-LUT neon */
static uint8x16x4_t sixel_neon_linear_to_gamma[4];
static int sixel_neon_tables_initialized = 0;
#endif

#if defined(SIXEL_USE_SSE2)
static SIXELSTATUS sixel_colorspace_convert_sse2(unsigned char *pixels,
                                                 size_t size,
                                                 int pixelformat,
                                                 int colorspace_src,
                                                 int colorspace_dst);
#endif

/*
 * Lookup tables keep the per-pixel pow() calls out of the byte conversion
 * hot paths.  The double variants carry normalised values for the general
 * decoder while the byte versions serve the SIMD accelerators.
 */
#define SIXEL_CBR_LUT_SIZE 4096

/*
 * Cube-root lookup flattens repeated cbrt() calls inside OKLab/CIELAB
 * transforms.  SIMD lanes gather from this shared table so pow()-style math
 * stays confined to the one-time initialization.
 */

static unsigned char gamma_to_linear_lut[SIXEL_COLORSPACE_LUT_SIZE];
static unsigned char linear_to_gamma_lut[SIXEL_COLORSPACE_LUT_SIZE];
static double gamma_to_linear_double_lut[SIXEL_COLORSPACE_LUT_SIZE];
/* Float promotion rounds the grid before the double-intermediate TRC. */
static double gamma_float_grid[SIXEL_COLORSPACE_LUT_SIZE];
static double gamma_float_to_linear_lut[SIXEL_COLORSPACE_LUT_SIZE];
static double smptec_to_linear_double_lut[SIXEL_COLORSPACE_LUT_SIZE];
static unsigned char linear_to_smptec_lut[SIXEL_COLORSPACE_LUT_SIZE];
static float sixel_cbrt_lut[SIXEL_CBR_LUT_SIZE];
static double sixel_cbrt_lut_double[SIXEL_CBR_LUT_SIZE];
static int tables_initialized = 0;

static inline double
sixel_clamp_unit(double value)
{
    if (value < 0.0) {
        return 0.0;
    }
    if (value > 1.0) {
        return 1.0;
    }
    return value;
}

static inline double
sixel_colorspace_cbrt_lookup_double(double value)
{
    double scaled;
    int index;

    if (value <= 0.0) {
        return 0.0;
    }
    if (value >= 1.0) {
        return 1.0;
    }

    scaled = value * (double)(SIXEL_CBR_LUT_SIZE - 1);
    index = (int)(scaled + 0.5);
    if (index < 0) {
        index = 0;
    } else if (index >= SIXEL_CBR_LUT_SIZE) {
        index = SIXEL_CBR_LUT_SIZE - 1;
    }

    return (double)sixel_cbrt_lut[index];
}

static inline double
sixel_cielab_clamp_ab(double value)
{
    if (value < -SIXEL_CIELAB_AB_LIMIT) {
        return -SIXEL_CIELAB_AB_LIMIT;
    }
    if (value > SIXEL_CIELAB_AB_LIMIT) {
        return SIXEL_CIELAB_AB_LIMIT;
    }

    return value;
}

static inline double
sixel_din99d_clamp_ab_norm(double value)
{
    if (value < -1.0) {
        return -1.0;
    }
    if (value > 1.0) {
        return 1.0;
    }

    return value;
}

#if 0
static inline double
sixel_din99d_clamp_ab(double value)
{
    if (value < -SIXEL_DIN99D_SCALE) {
        return -SIXEL_DIN99D_SCALE;
    }
    if (value > SIXEL_DIN99D_SCALE) {
        return SIXEL_DIN99D_SCALE;
    }

    return value;
}
#endif

#if defined(SIXEL_USE_NEON)
/*
 * SIMD lookup helpers accelerate the gamma/linear LUT path on NEON.
 * A four-way 64-entry table maps the 256 entry LUT without branches.
 */
/* Accel: COLORSPACE-GAMMA-LUT neon */
static void
sixel_colorspace_fill_neon_table(uint8x16x4_t *table,
                                 const unsigned char *source)
{
    int index;

    for (index = 0; index < 4; ++index) {
        const unsigned char *chunk = source + (index * 16);

        table->val[index] = vld1q_u8(chunk);
    }
}

static void
sixel_colorspace_prepare_neon_tables(void)
{
    int block;

    if (sixel_neon_tables_initialized) {
        return;
    }

    for (block = 0; block < 4; ++block) {
        const unsigned char *gamma_src;
        const unsigned char *linear_src;

        gamma_src = gamma_to_linear_lut + (block * 64);
        linear_src = linear_to_gamma_lut + (block * 64);

        sixel_colorspace_fill_neon_table(
            &sixel_neon_gamma_to_linear[block],
            gamma_src);
        sixel_colorspace_fill_neon_table(
            &sixel_neon_linear_to_gamma[block],
            linear_src);
    }

    sixel_neon_tables_initialized = 1;
}

/* Accel: COLORSPACE-GAMMA-LUT neon */
static inline uint8x16_t
sixel_colorspace_lookup_neon(uint8x16x4_t *table, uint8x16_t index)
{
    uint8x16_t block;
    uint8x16_t block_mask;
    uint8x16_t local_index;
    uint8x16_t result;
    uint8x16_t selection;

    block = vshrq_n_u8(index, 6);
    local_index = vandq_u8(index, vdupq_n_u8(0x3f));

    result = vdupq_n_u8(0);
    selection = vqtbl4q_u8(table[0], local_index);
    block_mask = vceqq_u8(block, vdupq_n_u8(0));
    result = vbslq_u8(block_mask, selection, result);

    selection = vqtbl4q_u8(table[1], local_index);
    block_mask = vceqq_u8(block, vdupq_n_u8(1));
    result = vbslq_u8(block_mask, selection, result);

    selection = vqtbl4q_u8(table[2], local_index);
    block_mask = vceqq_u8(block, vdupq_n_u8(2));
    result = vbslq_u8(block_mask, selection, result);

    selection = vqtbl4q_u8(table[3], local_index);
    block_mask = vceqq_u8(block, vdupq_n_u8(3));
    result = vbslq_u8(block_mask, selection, result);

    return result;
}

/* Accel: COLORSPACE-GAMMA-LUT neon */
static inline uint8x16_t
sixel_colorspace_alpha_mask_neon(int pixelformat)
{
    static const uint8_t mask_rgba[16] = {
        0, 0, 0, 255, 0, 0, 0, 255,
        0, 0, 0, 255, 0, 0, 0, 255
    };
    static const uint8_t mask_bgra[16] = {
        0, 0, 0, 255, 0, 0, 0, 255,
        0, 0, 0, 255, 0, 0, 0, 255
    };
    static const uint8_t mask_argb[16] = {
        255, 0, 0, 0, 255, 0, 0, 0,
        255, 0, 0, 0, 255, 0, 0, 0
    };
    static const uint8_t mask_abgr[16] = {
        255, 0, 0, 0, 255, 0, 0, 0,
        255, 0, 0, 0, 255, 0, 0, 0
    };
    static const uint8_t mask_ga[16] = {
        0, 255, 0, 255, 0, 255, 0, 255,
        0, 255, 0, 255, 0, 255, 0, 255
    };
    static const uint8_t mask_ag[16] = {
        255, 0, 255, 0, 255, 0, 255, 0,
        255, 0, 255, 0, 255, 0, 255, 0
    };

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
        return vld1q_u8(mask_rgba);
    case SIXEL_PIXELFORMAT_BGRA8888:
        return vld1q_u8(mask_bgra);
    case SIXEL_PIXELFORMAT_ARGB8888:
        return vld1q_u8(mask_argb);
    case SIXEL_PIXELFORMAT_ABGR8888:
        return vld1q_u8(mask_abgr);
    case SIXEL_PIXELFORMAT_GA88:
        return vld1q_u8(mask_ga);
    case SIXEL_PIXELFORMAT_AG88:
        return vld1q_u8(mask_ag);
    default:
        return vdupq_n_u8(0);
    }
}

/* Accel: COLORSPACE-GAMMA-LUT neon */
static void
sixel_colorspace_apply_neon(unsigned char *pixels,
                            size_t size,
                            int pixelformat,
                            const unsigned char *lut)
{
    uint8x16x4_t *table;
    uint8x16_t mask;
    size_t offset;
    size_t remaining;
    uint8_t mask_buffer[16];

    sixel_colorspace_prepare_neon_tables();

    if (lut == gamma_to_linear_lut) {
        table = sixel_neon_gamma_to_linear;
    } else {
        table = sixel_neon_linear_to_gamma;
    }

    mask = sixel_colorspace_alpha_mask_neon(pixelformat);
    vst1q_u8(mask_buffer, mask);

    offset = 0;
    remaining = size;
    while (remaining >= 16u) {
        uint8x16_t input = vld1q_u8(pixels + offset);
        uint8x16_t converted;
        uint8x16_t preserved;

        converted = sixel_colorspace_lookup_neon(table, input);
        preserved = vbslq_u8(mask, input, converted);
        vst1q_u8(pixels + offset, preserved);

        offset += 16u;
        remaining -= 16u;
    }

    while (remaining > 0u) {
        unsigned char original;
        unsigned char mapped;
        size_t mask_index;

        mask_index = offset % 16u;
        original = pixels[offset];
        mapped = lut[original];
        if (mask_buffer[mask_index] == 0u) {
            pixels[offset] = mapped;
        }

        ++offset;
        --remaining;
    }
}

#endif

/*
 * SIMD kernels share this LUT selector.  MinGW builds without SIMD support
 * do not reference it, so we hide the definition unless a SIMD path is
 * compiled in to avoid -Werror=unused-function.
 */
#if defined(SIXEL_USE_NEON) || defined(SIXEL_USE_SSE2)
static const unsigned char *
sixel_colorspace_select_lut(int colorspace_src, int colorspace_dst)
{
    if (colorspace_src == SIXEL_COLORSPACE_SRGB &&
            colorspace_dst == SIXEL_COLORSPACE_SRGB_LINEAR) {
        return gamma_to_linear_lut;
    }

    if (colorspace_src == SIXEL_COLORSPACE_SRGB_LINEAR &&
            colorspace_dst == SIXEL_COLORSPACE_SRGB) {
        return linear_to_gamma_lut;
    }

    return NULL;
}
#endif

#if defined(SIXEL_USE_SSE2)
/* Accel: COLORSPACE-GAMMA-LUT sse2 */
static inline __m128i
sixel_colorspace_alpha_mask_sse2(int pixelformat)
{
    static const uint8_t mask_rgba[16] = {
        0, 0, 0, 255, 0, 0, 0, 255,
        0, 0, 0, 255, 0, 0, 0, 255
    };
    static const uint8_t mask_bgra[16] = {
        0, 0, 0, 255, 0, 0, 0, 255,
        0, 0, 0, 255, 0, 0, 0, 255
    };
    static const uint8_t mask_argb[16] = {
        255, 0, 0, 0, 255, 0, 0, 0,
        255, 0, 0, 0, 255, 0, 0, 0
    };
    static const uint8_t mask_abgr[16] = {
        255, 0, 0, 0, 255, 0, 0, 0,
        255, 0, 0, 0, 255, 0, 0, 0
    };
    static const uint8_t mask_ga[16] = {
        0, 255, 0, 255, 0, 255, 0, 255,
        0, 255, 0, 255, 0, 255, 0, 255
    };
    static const uint8_t mask_ag[16] = {
        255, 0, 255, 0, 255, 0, 255, 0,
        255, 0, 255, 0, 255, 0, 255, 0
    };

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
        return _mm_loadu_si128((const __m128i *)mask_rgba);
    case SIXEL_PIXELFORMAT_BGRA8888:
        return _mm_loadu_si128((const __m128i *)mask_bgra);
    case SIXEL_PIXELFORMAT_ARGB8888:
        return _mm_loadu_si128((const __m128i *)mask_argb);
    case SIXEL_PIXELFORMAT_ABGR8888:
        return _mm_loadu_si128((const __m128i *)mask_abgr);
    case SIXEL_PIXELFORMAT_GA88:
        return _mm_loadu_si128((const __m128i *)mask_ga);
    case SIXEL_PIXELFORMAT_AG88:
        return _mm_loadu_si128((const __m128i *)mask_ag);
    default:
        return _mm_setzero_si128();
    }
}

/*
 * SSE2 fallback that still relies on the LUT but performs masking in
 * vectors so alpha bytes are kept intact. The lookup itself expands a
 * 16-byte chunk to a temporary buffer to avoid SSSE3 pshufb usage.
 */
/* Accel: COLORSPACE-GAMMA-LUT sse2 */
static void
sixel_colorspace_apply_sse2(unsigned char *pixels,
                            size_t size,
                            int pixelformat,
                            const unsigned char *lut)
{
    __m128i mask128;
    size_t offset;
    size_t remaining;
    uint8_t mask_buffer[16];
    unsigned char input_bytes[16];
    unsigned char mapped_bytes[16];
    int j;

    mask128 = sixel_colorspace_alpha_mask_sse2(pixelformat);
    _mm_storeu_si128((__m128i *)mask_buffer, mask128);

    offset = 0u;
    remaining = size;
    while (remaining >= 16u) {
        __m128i input;
        __m128i mapped;
        __m128i preserved;

        input = _mm_loadu_si128((const __m128i *)(pixels + offset));
        _mm_storeu_si128((__m128i *)input_bytes, input);

        for (j = 0; j < 16; ++j) {
            mapped_bytes[j] = lut[input_bytes[j]];
        }

        mapped = _mm_loadu_si128((const __m128i *)mapped_bytes);
        preserved = _mm_or_si128(_mm_and_si128(mask128, input),
                                 _mm_andnot_si128(mask128, mapped));

        _mm_storeu_si128((__m128i *)(pixels + offset), preserved);

        offset += 16u;
        remaining -= 16u;
    }

    while (remaining > 0u) {
        unsigned char original;
        unsigned char mapped_scalar;
        size_t mask_index;

        mask_index = offset % 16u;
        original = pixels[offset];
        mapped_scalar = lut[original];
        if (mask_buffer[mask_index] == 0u) {
            pixels[offset] = mapped_scalar;
        }

        ++offset;
        --remaining;
    }
}

static SIXELSTATUS
sixel_colorspace_convert_sse2(unsigned char *pixels,
                              size_t size,
                              int pixelformat,
                              int colorspace_src,
                              int colorspace_dst)
{
    const unsigned char *lut;

    lut = sixel_colorspace_select_lut(colorspace_src, colorspace_dst);
    if (lut == NULL) {
        return SIXEL_BAD_INPUT;
    }

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
    case SIXEL_PIXELFORMAT_BGR888:
        if (size % 3u != 0u) {
            return SIXEL_BAD_INPUT;
        }
        sixel_colorspace_apply_sse2(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
        if (size % 4u != 0u) {
            return SIXEL_BAD_INPUT;
        }
        sixel_colorspace_apply_sse2(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_G8:
        sixel_colorspace_apply_sse2(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        if (size % 2u != 0u) {
            return SIXEL_BAD_INPUT;
        }
        sixel_colorspace_apply_sse2(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    default:
        break;
    }

    return SIXEL_BAD_INPUT;
}
#endif


#if defined(SIXEL_USE_NEON)

static int
sixel_colorspace_neon_supported_format(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
    case SIXEL_PIXELFORMAT_BGR888:
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_G8:
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        return 1;
    default:
        return 0;
    }
}

static SIXELSTATUS
sixel_colorspace_convert_neon(unsigned char *pixels,
                              size_t size,
                              int pixelformat,
                              int colorspace_src,
                              int colorspace_dst)
{
    const unsigned char *lut;

    lut = sixel_colorspace_select_lut(colorspace_src, colorspace_dst);
    if (lut == NULL) {
        return SIXEL_BAD_INPUT;
    }

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
    case SIXEL_PIXELFORMAT_BGR888:
        if (size % 3u != 0u) {
            return SIXEL_BAD_INPUT;
        }
        sixel_colorspace_apply_neon(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
        if (size % 4u != 0u) {
            return SIXEL_BAD_INPUT;
        }
        sixel_colorspace_apply_neon(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_G8:
        sixel_colorspace_apply_neon(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        if (size % 2u != 0u) {
            return SIXEL_BAD_INPUT;
        }
        sixel_colorspace_apply_neon(pixels, size, pixelformat, lut);
        return SIXEL_OK;
    default:
        break;
    }

    return SIXEL_BAD_INPUT;
}
#endif

static unsigned char
sixel_colorspace_clamp(int value)
{
    if (value < 0) {
        return 0;
    }
    if (value > 255) {
        return 255;
    }
    return (unsigned char)value;
}

static inline double
sixel_srgb_to_linear_double(unsigned char v)
{
    return gamma_to_linear_double_lut[(int)v];
}

static inline unsigned char
sixel_linear_double_to_srgb(double v)
{
    int index;

    index = (int)(sixel_clamp_unit(v) * 255.0 + 0.5);
    if (index < 0) {
        index = 0;
    } else if (index >= SIXEL_COLORSPACE_LUT_SIZE) {
        index = SIXEL_COLORSPACE_LUT_SIZE - 1;
    }

    return linear_to_gamma_lut[index];
}

static inline unsigned char
sixel_linear_double_to_byte(double v)
{
    if (v <= 0.0) {
        return 0;
    }
    if (v >= 1.0) {
        return 255;
    }

    return sixel_colorspace_clamp((int)(v * 255.0 + 0.5));
}

static inline double
sixel_smptec_to_linear_double(unsigned char v)
{
    return smptec_to_linear_double_lut[(int)v];
}

static inline unsigned char
sixel_linear_double_to_smptec(double v)
{
    int index;

    index = (int)(sixel_clamp_unit(v) * 255.0 + 0.5);
    if (index < 0) {
        index = 0;
    } else if (index >= SIXEL_COLORSPACE_LUT_SIZE) {
        index = SIXEL_COLORSPACE_LUT_SIZE - 1;
    }

    return linear_to_smptec_lut[index];
}

static inline double
sixel_cielab_f(double t)
{
    double delta;

    delta = 6.0 / 29.0;
    if (t > delta * delta * delta) {
        return sixel_colorspace_cbrt_lookup_double(t);
    }

    return (t / (3.0 * delta * delta)) + (4.0 / 29.0);
}

static inline double
sixel_cielab_f_inv(double t)
{
    double delta;

    delta = 6.0 / 29.0;
    if (t > delta) {
        return t * t * t;
    }

    /* Match the stored double coordinate at the exact black origin. */
    return 3.0 * delta * delta * (t - (double)(4.0 / 29.0));
}

static inline unsigned char
sixel_oklab_encode_L(double L)
{
    if (L < 0.0) {
        L = 0.0;
    } else if (L > 1.0) {
        L = 1.0;
    }

    return sixel_colorspace_clamp((int)(L * 255.0 + 0.5));
}

static inline unsigned char
sixel_oklab_encode_ab(double value)
{
    double encoded = value + SIXEL_OKLAB_AB_OFFSET;

    if (encoded < 0.0) {
        encoded = 0.0;
    } else if (encoded > 1.0) {
        encoded = 1.0;
    }

    return sixel_colorspace_clamp((int)(encoded * SIXEL_OKLAB_AB_SCALE + 0.5));
}

static inline double
sixel_oklab_decode_ab(unsigned char v)
{
    return (double)v / SIXEL_OKLAB_AB_SCALE - SIXEL_OKLAB_AB_OFFSET;
}

static inline unsigned char
sixel_cielab_encode_L(double L)
{
    double clamped;

    clamped = sixel_clamp_unit(L);
    return sixel_colorspace_clamp((int)(clamped * 255.0 + 0.5));
}

static inline unsigned char
sixel_cielab_encode_ab(double value)
{
    double shifted;
    double normalized;

    shifted = sixel_cielab_clamp_ab(value);
    normalized = (shifted / (2.0 * SIXEL_CIELAB_AB_LIMIT)) + 0.5;
    return sixel_colorspace_clamp((int)(normalized * 255.0 + 0.5));
}

static inline double
sixel_cielab_decode_ab(unsigned char v)
{
    double encoded;

    encoded = (double)v / 255.0;
    return (encoded - 0.5) * (2.0 * SIXEL_CIELAB_AB_LIMIT);
}

static inline unsigned char
sixel_din99d_encode_L(double L)
{
    double clamped;

    clamped = sixel_clamp_unit(L);
    return sixel_colorspace_clamp((int)(clamped * 255.0 + 0.5));
}

static inline unsigned char
sixel_din99d_encode_ab(double value)
{
    double normalized;

    normalized = (sixel_din99d_clamp_ab_norm(value) / 2.0) + 0.5;
    return sixel_colorspace_clamp((int)(normalized * 255.0 + 0.5));
}

static inline double
sixel_din99d_decode_ab(unsigned char v)
{
    double encoded;

    encoded = (double)v / 255.0;
    return sixel_din99d_clamp_ab_norm((encoded - 0.5) * 2.0);
}

/* The extended path uses exact cube roots, including beyond the LUT. */
static double
sixel_color_lab_f(double t, int extended)
{
    if (!extended) {
        return sixel_cielab_f(t);
    }
    if (t > 216.0 / 24389.0) {
        return cbrt(t);
    }
    return (24389.0 / 27.0 * t + 16.0) / 116.0;
}

static void
sixel_linear_to_cielab_impl(double r, double g, double b,
                       double *L, double *A, double *B,
                            int extended)
{
    const double Xn = 0.95047;
    const double Yn = 1.00000;
    const double Zn = 1.08883;
    double X;
    double Y;
    double Z;
    double fx;
    double fy;
    double fz;
    double L_component;
    double a_component;
    double b_component;

    X = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
    Y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    Z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;

    fx = sixel_color_lab_f(X / Xn, extended);
    fy = sixel_color_lab_f(Y / Yn, extended);
    fz = sixel_color_lab_f(Z / Zn, extended);

    L_component = 116.0 * fy - 16.0;
    a_component = 500.0 * (fx - fy);
    b_component = 200.0 * (fy - fz);

    *L = L_component / SIXEL_CIELAB_L_SCALE;
    *A = a_component / SIXEL_CIELAB_AB_SCALE;
    *B = b_component / SIXEL_CIELAB_AB_SCALE;
    if (!extended) {
        *L = sixel_clamp_unit(*L);
        *A = sixel_cielab_clamp_ab(*A);
        *B = sixel_cielab_clamp_ab(*B);
    }
}

static void
sixel_linear_to_cielab(double r, double g, double b,
                       double *L, double *A, double *B)
{
    sixel_linear_to_cielab_impl(
        r, g, b, L, A, B, 0);
}

static void
sixel_cielab_to_linear_impl(double L, double A, double B,
                       double *r, double *g, double *b,
                            int extended)
{
    const double Xn = 0.95047;
    const double Yn = 1.00000;
    const double Zn = 1.08883;
    double L_component;
    double a_component;
    double b_component;
    double fx;
    double fy;
    double fz;
    double X;
    double Y;
    double Z;

    L_component = (extended ? L : sixel_clamp_unit(L)) * SIXEL_CIELAB_L_SCALE;
    a_component = (extended ? A : sixel_cielab_clamp_ab(A))
                  * SIXEL_CIELAB_AB_SCALE;
    b_component = (extended ? B : sixel_cielab_clamp_ab(B))
                  * SIXEL_CIELAB_AB_SCALE;

    fy = (L_component + 16.0) / 116.0;
    fx = fy + (a_component / 500.0);
    fz = fy - (b_component / 200.0);

    X = Xn * sixel_cielab_f_inv(fx);
    Y = Yn * sixel_cielab_f_inv(fy);
    Z = Zn * sixel_cielab_f_inv(fz);

    *r = 3.2404542 * X - 1.5371385 * Y - 0.4985314 * Z;
    *g = -0.9692660 * X + 1.8760108 * Y + 0.0415560 * Z;
    *b = 0.0556434 * X - 0.2040259 * Y + 1.0572252 * Z;

    if (!extended) {
        *r = sixel_clamp_unit(*r);
        *g = sixel_clamp_unit(*g);
        *b = sixel_clamp_unit(*b);
    }
}

static void
sixel_cielab_to_linear(double L, double A, double B,
                       double *r, double *g, double *b)
{
    sixel_cielab_to_linear_impl(
        L, A, B, r, g, b, 0);
}

static void
sixel_cielab_to_din99d(double L,
                       double a,
                       double b,
                       double *L99d,
                       double *A99d,
                       double *B99d)
{
    /*
     * Cui et al. (2002), equation (5). The Lab-like input must already
     * include X' = 1.12 X - 0.12 Z, including the reference-white X'.
     * Applying these stages to ordinary CIELAB omits the blue correction.
     */
    const double c1 = 325.22;
    const double c2 = 0.0036;
    const double c3 = 50.0;
    const double c4 = 1.14;
    const double c5 = 22.5;
    const double c6 = 0.06;
    const double c7 = 50.0;
    const double c8 = 1.0;
    const double rad_per_degree = 3.14159265358979323846 / 180.0;
    double radians_c3;
    double radians_c7;
    double e;
    double f;
    double G;
    double h_ef;
    double C99;

    radians_c3 = c3 * rad_per_degree;
    radians_c7 = c7 * rad_per_degree;

    e = cos(radians_c3) * a + sin(radians_c3) * b;
    f = c4 * (-sin(radians_c3) * a + cos(radians_c3) * b);
    G = sqrt(e * e + f * f);
    *L99d = c1 * log1p(c2 * L);
    /* Hue is undefined for a neutral. Some C runtimes return NaN for
     * atan2(0, 0), and multiplying that angle by zero cannot recover it. */
    if (G == 0.0) {
        *A99d = 0.0;
        *B99d = 0.0;
        return;
    }
    h_ef = atan2(f, e) + radians_c7;

    C99 = c5 * (log1p(c6 * G)) / (c8);

    *A99d = C99 * cos(h_ef);
    *B99d = C99 * sin(h_ef);
}

static void
sixel_din99d_to_cielab(double L99d,
                       double A99d,
                       double B99d,
                       double *L,
                       double *a,
                       double *b)
{
    /* Recover Lab-like coordinates in the corrected X' basis. */
    const double c1 = 325.22;
    const double c2 = 0.0036;
    const double c3 = 50.0;
    const double c4 = 1.14;
    const double c5 = 22.5;
    const double c6 = 0.06;
    const double c7 = 50.0;
    const double c8 = 1.0;
    const double rad_per_degree = 3.14159265358979323846 / 180.0;
    double radians_c3;
    double radians_c7;
    double h99;
    double C99;
    double G;
    double e;
    double f;

    radians_c3 = c3 * rad_per_degree;
    radians_c7 = c7 * rad_per_degree;

    C99 = hypot(A99d, B99d);
    *L = expm1(L99d / c1) / c2;
    /* Preserve the achromatic axis without asking for its undefined hue. */
    if (C99 == 0.0) {
        *a = 0.0;
        *b = 0.0;
        return;
    }
    h99 = atan2(B99d, A99d) - radians_c7;
    G = expm1((c8 / c5) * C99) / c6;

    e = G * cos(h99);
    f = G * sin(h99);

    *a = e * cos(radians_c3) - (f / c4) * sin(radians_c3);
    *b = e * sin(radians_c3) + (f / c4) * cos(radians_c3);
}

static void
sixel_linear_to_din99d_impl(double r,
                       double g,
                       double b,
                       double *L99d_norm,
                       double *A99d_norm,
                       double *B99d_norm, int extended)
{
    const double Xn = 1.12 * 0.95047 - 0.12 * 1.08883;
    const double Zn = 1.08883;
    double X;
    double Y;
    double Z;
    double fx;
    double fy;
    double fz;
    double L_star;
    double a_star;
    double b_star;
    double L99d;
    double A99d;
    double B99d;

    X = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
    Y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    Z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;

    /* Transform the sample and white together so neutrals stay neutral. */
    X = 1.12 * X - 0.12 * Z;
    fx = sixel_color_lab_f(X / Xn, extended);
    fy = sixel_color_lab_f(Y, extended);
    fz = sixel_color_lab_f(Z / Zn, extended);
    L_star = 116.0 * fy - 16.0;
    a_star = 500.0 * (fx - fy);
    b_star = 200.0 * (fy - fz);

    sixel_cielab_to_din99d(L_star, a_star, b_star, &L99d, &A99d, &B99d);

    *L99d_norm = L99d / SIXEL_DIN99D_SCALE;
    *A99d_norm = A99d / SIXEL_DIN99D_SCALE;
    *B99d_norm = B99d / SIXEL_DIN99D_SCALE;
    if (!extended) {
        *L99d_norm = sixel_clamp_unit(*L99d_norm);
        *A99d_norm = sixel_din99d_clamp_ab_norm(*A99d_norm);
        *B99d_norm = sixel_din99d_clamp_ab_norm(*B99d_norm);
    }
}

static void
sixel_linear_to_din99d(double r,
                       double g,
                       double b,
                       double *L99d_norm,
                       double *A99d_norm,
                       double *B99d_norm)
{
    sixel_linear_to_din99d_impl(
        r, g, b, L99d_norm, A99d_norm, B99d_norm, 0);
}

static void
sixel_din99d_to_linear_impl(double L99d_norm,
                       double A99d_norm,
                       double B99d_norm,
                       double *r,
                       double *g,
                       double *b, int extended)
{
    const double Xn = 1.12 * 0.95047 - 0.12 * 1.08883;
    const double Zn = 1.08883;
    double L_star;
    double a_star;
    double b_star;
    double L;
    double A;
    double B;
    double fx;
    double fy;
    double fz;
    double X;
    double Y;
    double Z;

    L = (extended ? L99d_norm :
        sixel_clamp_unit(L99d_norm)) * SIXEL_DIN99D_SCALE;
    A = (extended ? A99d_norm :
        sixel_din99d_clamp_ab_norm(A99d_norm)) * SIXEL_DIN99D_SCALE;
    B = (extended ? B99d_norm :
        sixel_din99d_clamp_ab_norm(B99d_norm)) * SIXEL_DIN99D_SCALE;

    sixel_din99d_to_cielab(L, A, B, &L_star, &a_star, &b_star);

    fy = (L_star + 16.0) / 116.0;
    fx = fy + a_star / 500.0;
    fz = fy - b_star / 200.0;
    X = Xn * sixel_cielab_f_inv(fx);
    Y = sixel_cielab_f_inv(fy);
    Z = Zn * sixel_cielab_f_inv(fz);

    /* Undo X' before the ordinary XYZ-to-linear-sRGB matrix. */
    X = (X + 0.12 * Z) / 1.12;
    *r = 3.2404542 * X - 1.5371385 * Y - 0.4985314 * Z;
    *g = -0.9692660 * X + 1.8760108 * Y + 0.0415560 * Z;
    *b = 0.0556434 * X - 0.2040259 * Y + 1.0572252 * Z;
    if (!extended) {
        *r = sixel_clamp_unit(*r);
        *g = sixel_clamp_unit(*g);
        *b = sixel_clamp_unit(*b);
    }
}

static void
sixel_din99d_to_linear(double L99d_norm,
                       double A99d_norm,
                       double B99d_norm,
                       double *r,
                       double *g,
                       double *b)
{
    sixel_din99d_to_linear_impl(
        L99d_norm, A99d_norm, B99d_norm, r, g, b, 0);
}

static void
sixel_linear_to_oklab_impl(double r, double g, double b,
                      double *L, double *A, double *B,
                            int extended)
{
    double l;
    double m;
    double s;
    double l_;
    double m_;
    double s_;

    l = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b;
    m = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b;
    s = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b;

    l_ = extended ? cbrt(l) :
        sixel_colorspace_cbrt_lookup_double(l);
    m_ = extended ? cbrt(m) :
        sixel_colorspace_cbrt_lookup_double(m);
    s_ = extended ? cbrt(s) :
        sixel_colorspace_cbrt_lookup_double(s);

    *L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_;
    *A = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
    *B = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
}

static void
sixel_linear_to_oklab(double r, double g, double b,
                      double *L, double *A, double *B)
{
    sixel_linear_to_oklab_impl(
        r, g, b, L, A, B, 0);
}

static void
sixel_oklab_to_linear_impl(double L, double A, double B,
                      double *r, double *g, double *b,
                            int extended)
{
    double l_;
    double m_;
    double s_;
    double l;
    double m;
    double s;

    l_ = L + 0.3963377774 * A + 0.2158037573 * B;
    m_ = L - 0.1055613458 * A - 0.0638541728 * B;
    s_ = L - 0.0894841775 * A - 1.2914855480 * B;

    l = l_ * l_ * l_;
    m = m_ * m_ * m_;
    s = s_ * s_ * s_;

    *r = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    *g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    *b = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;

    if (!extended && *r < 0.0) {
        *r = 0.0;
    }
    if (!extended && *g < 0.0) {
        *g = 0.0;
    }
    if (!extended && *b < 0.0) {
        *b = 0.0;
    }
}

static void
sixel_oklab_to_linear(double L, double A, double B,
                      double *r, double *g, double *b)
{
    sixel_oklab_to_linear_impl(
        L, A, B, r, g, b, 0);
}

static void
sixel_linear_srgb_to_smptec(double r, double g, double b,
                            double *rs, double *gs, double *bs)
{
    double sr;
    double sg;
    double sb;

    sr = sixel_linear_srgb_to_smptec_matrix[0][0] * r
       + sixel_linear_srgb_to_smptec_matrix[0][1] * g
       + sixel_linear_srgb_to_smptec_matrix[0][2] * b;
    sg = sixel_linear_srgb_to_smptec_matrix[1][0] * r
       + sixel_linear_srgb_to_smptec_matrix[1][1] * g
       + sixel_linear_srgb_to_smptec_matrix[1][2] * b;
    sb = sixel_linear_srgb_to_smptec_matrix[2][0] * r
       + sixel_linear_srgb_to_smptec_matrix[2][1] * g
       + sixel_linear_srgb_to_smptec_matrix[2][2] * b;

    *rs = sixel_clamp_unit(sr);
    *gs = sixel_clamp_unit(sg);
    *bs = sixel_clamp_unit(sb);
}

static void
sixel_linear_smptec_to_srgb(double rs, double gs, double bs,
                            double *r, double *g, double *b)
{
    double r_lin;
    double g_lin;
    double b_lin;

    r_lin = sixel_linear_smptec_to_srgb_matrix[0][0] * rs
          + sixel_linear_smptec_to_srgb_matrix[0][1] * gs
          + sixel_linear_smptec_to_srgb_matrix[0][2] * bs;
    g_lin = sixel_linear_smptec_to_srgb_matrix[1][0] * rs
          + sixel_linear_smptec_to_srgb_matrix[1][1] * gs
          + sixel_linear_smptec_to_srgb_matrix[1][2] * bs;
    b_lin = sixel_linear_smptec_to_srgb_matrix[2][0] * rs
          + sixel_linear_smptec_to_srgb_matrix[2][1] * gs
          + sixel_linear_smptec_to_srgb_matrix[2][2] * bs;

    *r = sixel_clamp_unit(r_lin);
    *g = sixel_clamp_unit(g_lin);
    *b = sixel_clamp_unit(b_lin);
}

static void
sixel_colorspace_build_tables(void)
{
    int i;
    double gamma_value;
    double linear_value;
    double converted;
    double smptec_value;
    double smptec_linear;
    double cbrt_input;

    if (tables_initialized) {
        return;
    }

    /*
     * Use the canonical sRGB transfer functions for the LUT to avoid
     * compounding approximation error.  The pow() calls are confined to
     * this one-time initialisation so the runtime conversion paths stay
     * unaffected while keeping the mapping faithful.
     */
    for (i = 0; i < SIXEL_COLORSPACE_LUT_SIZE; ++i) {
        gamma_float_grid[i] = (double)(float)((double)i / 255.0);
        gamma_float_to_linear_lut[i] =
            sixel_color_decode_srgb(gamma_float_grid[i]);
        gamma_value = (double)i / 255.0;
        if (gamma_value <= 0.04045) {
            converted = gamma_value / 12.92;
        } else {
            converted = pow((gamma_value + 0.055) / 1.055, 2.4);
        }
        gamma_to_linear_double_lut[i] = converted;
        gamma_to_linear_lut[i] =
            sixel_colorspace_clamp((int)(converted * 255.0 + 0.5));
    }

    for (i = 0; i < SIXEL_COLORSPACE_LUT_SIZE; ++i) {
        linear_value = (double)i / 255.0;
        if (linear_value <= 0.0031308) {
            converted = linear_value * 12.92;
        } else {
            converted = 1.055 * pow(linear_value, 1.0 / 2.4) - 0.055;
        }
        linear_to_gamma_lut[i] =
            sixel_colorspace_clamp((int)(converted * 255.0 + 0.5));
    }

    /*
     * SMPTE-C curves are baked here so the runtime encoder/decoder can skip
     * repetitive pow() calls while keeping the mapping consistent with the
     * scalar reference formulas.
     */
    for (i = 0; i < SIXEL_COLORSPACE_LUT_SIZE; ++i) {
        smptec_value = (double)i / 255.0;
        smptec_linear = pow(smptec_value, 2.2);
        smptec_to_linear_double_lut[i] = sixel_clamp_unit(smptec_linear);
        converted = pow((double)i / 255.0, 1.0 / 2.2);
        linear_to_smptec_lut[i] =
            sixel_colorspace_clamp((int)(converted * 255.0 + 0.5));
    }

    for (i = 0; i < SIXEL_CBR_LUT_SIZE; ++i) {
        cbrt_input = (double)i / (double)(SIXEL_CBR_LUT_SIZE - 1);
        sixel_cbrt_lut[i] = (float)cbrt(cbrt_input);
        sixel_cbrt_lut_double[i] = (double)sixel_cbrt_lut[i];
    }


    tables_initialized = 1;
}

#if SIXEL_ENABLE_THREADS && defined(SIXEL_COLORSPACE_USE_WIN32_ONCE)
static BOOL CALLBACK
sixel_colorspace_build_once(PINIT_ONCE init_once,
                            PVOID parameter,
                            PVOID *context)
{
    (void)init_once;
    (void)parameter;
    (void)context;

    sixel_colorspace_build_tables();

    return TRUE;
}
#endif

static void
sixel_colorspace_init_tables(void)
{
#if SIXEL_ENABLE_THREADS
# if defined(SIXEL_COLORSPACE_USE_WIN32_ONCE)
    BOOL executed;

    executed = InitOnceExecuteOnce(&sixel_colorspace_once,
                                   sixel_colorspace_build_once,
                                   NULL,
                                   NULL);
    if (executed == FALSE) {
        /*
         * InitOnce failure keeps the code path live so fall back to a
         * direct build that mirrors the single-threaded path.  Table
         * contents remain immutable after completion.
         */
        sixel_colorspace_build_tables();
    }
# else
    int status;

    status = pthread_once(&sixel_colorspace_once,
                          sixel_colorspace_build_tables);
    if (status != 0) {
        /*
         * Defer to the plain builder when pthread_once reports an error so
         * callers still receive the precomputed tables.  pthread_once only
         * invokes the callback once per process even if multiple threads
         * race the entry point.
         */
        sixel_colorspace_build_tables();
    }
# endif
#else
    sixel_colorspace_build_tables();
#endif
}

static void
sixel_decode_linear_from_colorspace(int colorspace,
                                    unsigned char r8,
                                    unsigned char g8,
                                    unsigned char b8,
                                    double *r_lin,
                                    double *g_lin,
                                    double *b_lin)
{
    switch (colorspace) {
    case SIXEL_COLORSPACE_SRGB:
        *r_lin = sixel_srgb_to_linear_double(r8);
        *g_lin = sixel_srgb_to_linear_double(g8);
        *b_lin = sixel_srgb_to_linear_double(b8);
        break;
    case SIXEL_COLORSPACE_SRGB_LINEAR:
        *r_lin = (double)r8 / 255.0;
        *g_lin = (double)g8 / 255.0;
        *b_lin = (double)b8 / 255.0;
        break;
    case SIXEL_COLORSPACE_OKLAB:
    {
        double L = (double)r8 / 255.0;
        double A = sixel_oklab_decode_ab(g8);
        double B = sixel_oklab_decode_ab(b8);
        sixel_oklab_to_linear(L, A, B, r_lin, g_lin, b_lin);
        break;
    }
    case SIXEL_COLORSPACE_LAB_D65:
    {
        double L;
        double A;
        double B;

        L = (double)r8 / 255.0;
        A = sixel_cielab_decode_ab(g8);
        B = sixel_cielab_decode_ab(b8);
        sixel_cielab_to_linear(L, A, B, r_lin, g_lin, b_lin);
        break;
    }
    case SIXEL_COLORSPACE_DIN99D:
    {
        double L;
        double A;
        double B;

        L = (double)r8 / 255.0;
        A = sixel_din99d_decode_ab(g8);
        B = sixel_din99d_decode_ab(b8);
        sixel_din99d_to_linear(L, A, B, r_lin, g_lin, b_lin);
        break;
    }
    case SIXEL_COLORSPACE_SMPTEC:
    {
        double r_smptec = sixel_smptec_to_linear_double(r8);
        double g_smptec = sixel_smptec_to_linear_double(g8);
        double b_smptec = sixel_smptec_to_linear_double(b8);
        sixel_linear_smptec_to_srgb(r_smptec, g_smptec, b_smptec,
                                    r_lin, g_lin, b_lin);
        break;
    }
    default:
        *r_lin = (double)r8 / 255.0;
        *g_lin = (double)g8 / 255.0;
        *b_lin = (double)b8 / 255.0;
        break;
    }
}

/* Byte storage owns clipping and quantization at this boundary. */
static void
sixel_encode_linear_to_colorspace(int colorspace,
                                  double r_lin,
                                  double g_lin,
                                  double b_lin,
                                  unsigned char *r8,
                                  unsigned char *g8,
                                  unsigned char *b8)
{
    double L;
    double A;
    double B;

    switch (colorspace) {
    case SIXEL_COLORSPACE_SRGB:
        *r8 = sixel_linear_double_to_srgb(r_lin);
        *g8 = sixel_linear_double_to_srgb(g_lin);
        *b8 = sixel_linear_double_to_srgb(b_lin);
        break;
    case SIXEL_COLORSPACE_SRGB_LINEAR:
        *r8 = sixel_linear_double_to_byte(r_lin);
        *g8 = sixel_linear_double_to_byte(g_lin);
        *b8 = sixel_linear_double_to_byte(b_lin);
        break;
    case SIXEL_COLORSPACE_OKLAB:
        sixel_linear_to_oklab(r_lin, g_lin, b_lin, &L, &A, &B);
        *r8 = sixel_oklab_encode_L(L);
        *g8 = sixel_oklab_encode_ab(A);
        *b8 = sixel_oklab_encode_ab(B);
        break;
    case SIXEL_COLORSPACE_LAB_D65:
        sixel_linear_to_cielab(r_lin, g_lin, b_lin, &L, &A, &B);
        *r8 = sixel_cielab_encode_L(L);
        *g8 = sixel_cielab_encode_ab(A);
        *b8 = sixel_cielab_encode_ab(B);
        break;
    case SIXEL_COLORSPACE_DIN99D:
        sixel_linear_to_din99d(r_lin, g_lin, b_lin, &L, &A, &B);
        *r8 = sixel_din99d_encode_L(L);
        *g8 = sixel_din99d_encode_ab(A);
        *b8 = sixel_din99d_encode_ab(B);
        break;
    case SIXEL_COLORSPACE_SMPTEC:
    {
        double r_smptec;
        double g_smptec;
        double b_smptec;

        sixel_linear_srgb_to_smptec(r_lin, g_lin, b_lin,
                                     &r_smptec, &g_smptec, &b_smptec);

        *r8 = sixel_linear_double_to_smptec(r_smptec);
        *g8 = sixel_linear_double_to_smptec(g_smptec);
        *b8 = sixel_linear_double_to_smptec(b_smptec);
        break;
    }
    default:
        *r8 = sixel_linear_double_to_byte(r_lin);
        *g8 = sixel_linear_double_to_byte(g_lin);
        *b8 = sixel_linear_double_to_byte(b_lin);
        break;
    }
}

static SIXELSTATUS
sixel_pixelformat_layout_init(int pixelformat,
                              sixel_pixelformat_layout_t *layout)
{
    SIXELSTATUS status;

    status = SIXEL_OK;
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
        layout->step = 3;
        layout->index_r = 0;
        layout->index_g = 1;
        layout->index_b = 2;
        break;
    case SIXEL_PIXELFORMAT_BGR888:
        layout->step = 3;
        layout->index_r = 2;
        layout->index_g = 1;
        layout->index_b = 0;
        break;
    case SIXEL_PIXELFORMAT_RGBA8888:
        layout->step = 4;
        layout->index_r = 0;
        layout->index_g = 1;
        layout->index_b = 2;
        break;
    case SIXEL_PIXELFORMAT_BGRA8888:
        layout->step = 4;
        layout->index_r = 2;
        layout->index_g = 1;
        layout->index_b = 0;
        break;
    case SIXEL_PIXELFORMAT_ARGB8888:
        layout->step = 4;
        layout->index_r = 1;
        layout->index_g = 2;
        layout->index_b = 3;
        break;
    case SIXEL_PIXELFORMAT_ABGR8888:
        layout->step = 4;
        layout->index_r = 3;
        layout->index_g = 2;
        layout->index_b = 1;
        break;
    case SIXEL_PIXELFORMAT_G8:
        layout->step = 1;
        layout->index_r = 0;
        layout->index_g = 0;
        layout->index_b = 0;
        break;
    case SIXEL_PIXELFORMAT_GA88:
        layout->step = 2;
        layout->index_r = 0;
        layout->index_g = 0;
        layout->index_b = 0;
        break;
    case SIXEL_PIXELFORMAT_AG88:
        layout->step = 2;
        layout->index_r = 1;
        layout->index_g = 1;
        layout->index_b = 1;
        break;
    default:
        status = SIXEL_BAD_INPUT;
        break;
    }

    return status;
}

static SIXELSTATUS
sixel_convert_pixels_via_linear_chunk(unsigned char *pixels,
                                      size_t pixel_total,
                                      sixel_pixelformat_layout_t const *layout,
                                      int colorspace_src,
                                      int colorspace_dst)
{
    size_t processed;
    size_t pixel_index;
    size_t offset;
    unsigned char *pr;
    unsigned char *pg;
    unsigned char *pb;
    double r_lin;
    double g_lin;
    double b_lin;

    processed = 0u;

    for (pixel_index = processed; pixel_index < pixel_total; ++pixel_index) {
        offset = pixel_index * (size_t)layout->step;
        pr = pixels + offset + (size_t)layout->index_r;
        pg = pixels + offset + (size_t)layout->index_g;
        pb = pixels + offset + (size_t)layout->index_b;

        sixel_decode_linear_from_colorspace(colorspace_src,
                                            *pr,
                                            *pg,
                                            *pb,
                                            &r_lin,
                                            &g_lin,
                                            &b_lin);

        sixel_encode_linear_to_colorspace(colorspace_dst,
                                          r_lin,
                                          g_lin,
                                          b_lin,
                                          pr,
                                          pg,
                                          pb);
    }

    return SIXEL_OK;
}

static int
sixel_colorspace_log_clamp(size_t value)
{
    if (value > (size_t)INT_MAX) {
        return INT_MAX;
    }

    return (int)value;
}

#if SIXEL_ENABLE_THREADS
typedef struct sixel_colorspace_parallel_context {
    float *pixels;
    float *converted;
    SIXELSTATUS *results;
    size_t pixel_total;
    size_t chunk_pixels;
    int colorspace_src;
    int colorspace_dst;
    sixel_timeline_logger_t *logger;
} sixel_colorspace_parallel_context_t;

typedef struct sixel_colorspace_parallel_byte_context {
    unsigned char *pixels;
    size_t pixel_total;
    size_t chunk_pixels;
    sixel_pixelformat_layout_t layout;
    int colorspace_src;
    int colorspace_dst;
    sixel_timeline_logger_t *logger;
} sixel_colorspace_parallel_byte_context_t;

/*
 * Allow deployments to defer thread fan-out on tiny buffers via
 * SIXEL_COLORSPACE_PARALLEL_MIN_PIXELS. Defaults to 65537 pixels so the
 * colorspace conversion waits for moderately sized frames before fanning
 * out, but callers can override the behavior through the environment.
 */
static size_t
sixel_colorspace_parallel_min_pixels(void)
{
    static size_t threshold = 65537;
    static int initialized = 0;

    if (sixel_threading_policy_mode() == SIXEL_THREADING_POLICY_GREEDY) {
        return 0u;
    }
    if (initialized != 0) {
        return threshold;
    }

    threshold = sixel_runtime_policy_colorspace_min_pixels(threshold);
    initialized = 1;
    sixel_trace_topic_message(
        "runtime_contract",
        "LSXRT1|colorspace_min=%" SIXEL_PRI_SIZE,
        SIXEL_PRINTF_SIZE(threshold));
    return threshold;
}

static void
sixel_colorspace_parallel_min_pixels_init_once(void)
{
    (void)sixel_colorspace_parallel_min_pixels();
}

#if SIXEL_ENABLE_THREADS
# if defined(SIXEL_COLORSPACE_USE_WIN32_ONCE)
static BOOL CALLBACK
sixel_colorspace_parallel_min_pixels_once_cb(PINIT_ONCE init_once,
                                             PVOID parameter,
                                             PVOID *context)
{
    (void)init_once;
    (void)parameter;
    (void)context;

    sixel_colorspace_parallel_min_pixels_init_once();

    return TRUE;
}
# endif

static size_t
sixel_colorspace_parallel_min_pixels_cached(void)
{
# if defined(SIXEL_COLORSPACE_USE_WIN32_ONCE)
    BOOL executed;

    executed = InitOnceExecuteOnce(
        &sixel_colorspace_parallel_min_pixels_once,
        sixel_colorspace_parallel_min_pixels_once_cb,
        NULL,
        NULL);
    if (executed == FALSE) {
        sixel_colorspace_parallel_min_pixels_init_once();
    }
# else
    int status;

    status = pthread_once(&sixel_colorspace_parallel_min_pixels_once,
                          sixel_colorspace_parallel_min_pixels_init_once);
    if (status != 0) {
        sixel_colorspace_parallel_min_pixels_init_once();
    }
# endif

    return sixel_colorspace_parallel_min_pixels();
}
#else
static size_t
sixel_colorspace_parallel_min_pixels_cached(void)
{
    return sixel_colorspace_parallel_min_pixels();
}
#endif

static int
sixel_colorspace_parallel_worker_bytes(sixel_thread_pool_job_t job,
                                       void *userdata,
                                       void *workspace)
{
    size_t start;
    size_t remaining;
    size_t end;
    sixel_colorspace_parallel_byte_context_t *ctx;
    sixel_timeline_logger_t *logger;
    int start_row;
    int end_row;
    int status;

    (void)workspace;

    ctx = (sixel_colorspace_parallel_byte_context_t *)userdata;
    logger = NULL;
    start = 0u;
    remaining = 0u;
    end = 0u;
    start_row = 0;
    end_row = 0;
    status = SIXEL_OK;
    if (ctx == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (job.band_index < 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    start = (size_t)job.band_index * ctx->chunk_pixels;
    if (start >= ctx->pixel_total) {
        return SIXEL_OK;
    }

    remaining = ctx->pixel_total - start;
    if (remaining > ctx->chunk_pixels) {
        remaining = ctx->chunk_pixels;
    }

    end = start + remaining;
    logger = ctx->logger;
    if (logger != NULL) {
        start_row = sixel_colorspace_log_clamp(start);
        end_row = sixel_colorspace_log_clamp(end);
        sixel_timeline_logger_logf(logger,
                          "worker",
                          "colorspace",
                          "start",
                          job.band_index,
                          start_row,
                          start_row,
                          end_row,
                          start_row,
                          end_row,
                          "chunk=%" SIXEL_PRI_SIZE,
                          SIXEL_PRINTF_SIZE(remaining));
    }

    status = sixel_convert_pixels_via_linear_chunk(
        ctx->pixels + start * (size_t)ctx->layout.step,
        remaining,
        &ctx->layout,
        ctx->colorspace_src,
        ctx->colorspace_dst);

    if (logger != NULL) {
        sixel_timeline_logger_logf(logger,
                          "worker",
                          "colorspace",
                          "finish",
                          job.band_index,
                          end_row,
                          start_row,
                          end_row,
                          start_row,
                          end_row,
                          "status=%d", status);
    }

    return status;
}

static SIXELSTATUS
sixel_colorspace_create_pool(sixel_thread_pool_t **pool,
                             int threads,
                             int queue_depth,
                             sixel_thread_pool_worker_function_t worker,
                             void *userdata,
                             size_t workspace_size,
                             sixel_thread_pool_workspace_cleanup_function_t
                                 workspace_cleanup)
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
    request.workspace_size = workspace_size;
    request.worker = worker;
    request.userdata = userdata;
    request.workspace_cleanup = workspace_cleanup;
    status = service->vtbl->create_pool(service, &request, pool);
    if (service->vtbl->unref != NULL) {
        service->vtbl->unref(service);
    }

    return status;
}
#endif

static SIXELSTATUS
sixel_convert_pixels_via_linear(unsigned char *pixels,
                                size_t size,
                                int pixelformat,
                                int colorspace_src,
                                int colorspace_dst)
{
    size_t pixel_total;
    SIXELSTATUS status;
    sixel_pixelformat_layout_t layout;
    sixel_timeline_logger_t *logger;
    sixel_timeline_logger_t *logger_ref;
#if SIXEL_ENABLE_THREADS
    size_t job_count;
    size_t chunk_pixels;
    sixel_colorspace_parallel_byte_context_t ctx;
    sixel_thread_pool_t *pool;
    sixel_thread_pool_job_t job;
    int threads;
    int queue_depth;
    size_t job_index;
    int rc;
#endif

    if (colorspace_src == colorspace_dst) {
        return SIXEL_OK;
    }

    status = sixel_pixelformat_layout_init(pixelformat, &layout);
    if (SIXEL_FAILED(status)) {
        return SIXEL_BAD_INPUT;
    }

    if (size % (size_t)layout.step != 0u) {
        return SIXEL_BAD_INPUT;
    }

    pixel_total = size / (size_t)layout.step;
    status = SIXEL_OK;

#if SIXEL_ENABLE_THREADS
    rc = SIXEL_RUNTIME_ERROR;
#endif
    logger_ref = NULL;
    /*
     * Keep byte and float conversions aligned: respect the same
     * SIXEL_COLORSPACE_PARALLEL_MIN_PIXELS threshold and emit logger events
     * when SIXEL_LOG_PATH is configured so traces show which path a
     * frame took even when threading is disabled.
     */
    logger = NULL;
    (void)sixel_timeline_logger_prepare_env(NULL, &logger);
    if (logger != NULL) {
        logger_ref = logger;
        sixel_timeline_logger_logf(logger_ref,
                          "controller",
                          "colorspace",
                          "configure",
                          -1,
                          -1,
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          "pixels=%" SIXEL_PRI_SIZE,
                          SIXEL_PRINTF_SIZE(pixel_total));
    }

#if SIXEL_ENABLE_THREADS
    if (pixel_total >= sixel_colorspace_parallel_min_pixels_cached()) {
        threads = sixel_threads_resolve_fanout();
        if (threads > 1) {
            chunk_pixels = (pixel_total + (size_t)threads - 1u)
                / (size_t)threads;
            if (chunk_pixels == 0u) {
                chunk_pixels = pixel_total;
            }

            ctx.pixels = pixels;
            ctx.pixel_total = pixel_total;
            ctx.chunk_pixels = chunk_pixels;
            ctx.layout = layout;
            ctx.colorspace_src = colorspace_src;
            ctx.colorspace_dst = colorspace_dst;
            ctx.logger = logger_ref;

            queue_depth = threads * 3;
            job_count = (pixel_total + chunk_pixels - 1u) / chunk_pixels;
            if (queue_depth > (int)job_count) {
                queue_depth = (int)job_count;
            }
            if (queue_depth < 1) {
                queue_depth = 1;
            }

            if (logger_ref != NULL) {
                sixel_timeline_logger_logf(logger_ref,
                                  "controller",
                                  "colorspace",
                                  "start",
                                  -1,
                                  -1,
                                  0,
                                  sixel_colorspace_log_clamp(pixel_total),
                                  0,
                                  sixel_colorspace_log_clamp(pixel_total),
                                  "threads=%d chunk=%" SIXEL_PRI_SIZE
                                  " jobs=%" SIXEL_PRI_SIZE,
                                  threads,
                                  SIXEL_PRINTF_SIZE(chunk_pixels),
                                  SIXEL_PRINTF_SIZE(job_count));
            }

            rc = sixel_colorspace_create_pool(
                &pool,
                threads,
                queue_depth,
                sixel_colorspace_parallel_worker_bytes,
                &ctx, 0u, NULL);
            if (rc == SIXEL_OK && pool != NULL) {
                for (job_index = 0u; job_index < job_count; ++job_index) {
                    job.band_index = (int)job_index;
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

                if (rc == SIXEL_OK) {
                    if (logger_ref != NULL) {
                        sixel_timeline_logger_logf(
                            logger_ref,
                            "controller",
                            "colorspace",
                            "finish",
                            -1,
                            -1,
                            0,
                            sixel_colorspace_log_clamp(pixel_total),
                            0,
                            sixel_colorspace_log_clamp(pixel_total),
                            "parallel finish threads=%d", threads);
                    }
                    status = SIXEL_OK;
                    goto end;
                }
            }

            if (logger_ref != NULL) {
                sixel_timeline_logger_logf(logger_ref,
                                  "controller",
                                  "colorspace",
                                  "fallback",
                                  -1,
                                  -1,
                                  0,
                                  sixel_colorspace_log_clamp(pixel_total),
                                  0,
                                  sixel_colorspace_log_clamp(pixel_total),
                                  "threadpool fallback rc=%d", rc);
            }
        } else if (logger_ref != NULL) {
            sixel_timeline_logger_logf(logger_ref,
                              "controller",
                              "colorspace",
                              "fallback",
                              -1,
                              -1,
                              0,
                              sixel_colorspace_log_clamp(pixel_total),
                              0,
                              sixel_colorspace_log_clamp(pixel_total),
                              "threads=%d", threads);
        }
    } else if (logger_ref != NULL) {
        sixel_timeline_logger_logf(logger_ref,
                          "controller",
                          "colorspace",
                          "fallback",
                          -1,
                          -1,
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          "below threshold=%" SIXEL_PRI_SIZE,
                          SIXEL_PRINTF_SIZE(
                              sixel_colorspace_parallel_min_pixels_cached()));
    }
#endif

    if (logger_ref != NULL) {
        sixel_timeline_logger_logf(logger_ref,
                          "controller",
                          "colorspace",
                          "start",
                          -1,
                          -1,
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          "serial chunk size=%" SIXEL_PRI_SIZE,
                          SIXEL_PRINTF_SIZE(pixel_total));
        sixel_timeline_logger_logf(logger_ref,
                          "worker",
                          "colorspace",
                          "start",
                          0,
                          0,
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          "serial chunk size=%" SIXEL_PRI_SIZE,
                          SIXEL_PRINTF_SIZE(pixel_total));
    }

    status = sixel_convert_pixels_via_linear_chunk(pixels,
                                                   pixel_total,
                                                   &layout,
                                                   colorspace_src,
                                                   colorspace_dst);

    if (logger_ref != NULL) {
        sixel_timeline_logger_logf(logger_ref,
                          "worker",
                          "colorspace",
                          "finish",
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          "serial status=%d", status);
        sixel_timeline_logger_logf(logger_ref,
                          "controller",
                          "colorspace",
                          "finish",
                          -1,
                          -1,
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          0,
                          sixel_colorspace_log_clamp(pixel_total),
                          "serial status=%d", status);
    }

#if SIXEL_ENABLE_THREADS
end:
#endif
    sixel_timeline_logger_unref(logger);

    return status;
}

/* Cache only exact float triplets, including all sign bits. Each execution
 * slot owns its table for one conversion, so hits and replacement need no
 * synchronization. The valid flag distinguishes an empty slot from zero. */
#define SIXEL_FLOAT_MEMO_SIZE 16384u
#define SIXEL_FLOAT_MEMO_MIN_PIXELS 1024u
typedef struct sixel_float_memo_entry {
    uint32_t key[3];
    float value[3];
    int valid;
} sixel_float_memo_entry_t;

/* The pool zero-initializes this small owner record, including on grow().
 * Allocate the optional table lazily: a failed allocation disables caching
 * for this worker without failing a job or repeatedly retrying each chunk. */
typedef struct sixel_float_memo_workspace {
    sixel_float_memo_entry_t *memo;
    int initialized;
} sixel_float_memo_workspace_t;

static sixel_float_memo_entry_t *
sixel_float_memo_create(size_t pixel_total)
{
    if (pixel_total < SIXEL_FLOAT_MEMO_MIN_PIXELS) {
        return NULL;
    }
    return (sixel_float_memo_entry_t *)calloc(SIXEL_FLOAT_MEMO_SIZE,
        sizeof(sixel_float_memo_entry_t));
}

#if SIXEL_ENABLE_THREADS
static void
sixel_float_memo_cleanup(void *workspace)
{
    sixel_float_memo_workspace_t *state;

    state = (sixel_float_memo_workspace_t *)workspace;
    free(state->memo);
}
#endif

static size_t
sixel_float_memo_slot(uint32_t const key[3])
{
    uint32_t hash;

    /* Mix exponent and mantissa bits before masking the low index bits.
     * Unsigned wraparound is intentional; equality still checks 96 bits. */
    hash = (uint32_t)((uint64_t)key[0] * UINT32_C(0x9e3779b1));
    hash ^= (uint32_t)((uint64_t)key[1] * UINT32_C(0x85ebca77));
    hash ^= (uint32_t)((uint64_t)key[2] * UINT32_C(0xc2b2ae3d));
    hash ^= hash >> 16;
    return (size_t)(hash & (SIXEL_FLOAT_MEMO_SIZE - 1u));
}

static double
sixel_color_decode_srgb_float(double value)
{
    int index;

    /* Guard lrint before conversion: extended, nonfinite and negative
     * inputs must retain the analytic path. Equality admits no snapping.
     * copysign also preserves -0.0, which compares equal to grid zero. */
    if (value >= 0.0 && value <= 1.0) {
        index = (int)lrint(value * 255.0);
        if (index >= 0 && index < SIXEL_COLORSPACE_LUT_SIZE &&
                value == gamma_float_grid[index]) {
            return copysign(gamma_float_to_linear_lut[index], value);
        }
    }
    return sixel_color_decode_srgb(value);
}

/* One double-intermediate kernel serves public and internal float buffers.
 * Validation checks the entire buffer before original pixels may change;
 * finite signed/extended coordinates are never projected onto a byte cube.
 * Scratch workers leave diagnostic publication to caller-side validation,
 * including on compilers without a thread-local status store.
 * SMPTE-C is a storage/output definition, not another working geometry. */
static int
sixel_geometry_convert(double out[3], double const in[3],
                       sixel_color_geometry_t const *source,
                       sixel_color_geometry_t const *target);

static SIXELSTATUS
sixel_convert_pixels_via_linear_float_chunk(float const *pixels,
                                            size_t pixel_total,
                                            int colorspace_src,
                                            int colorspace_dst,
                                            float *converted_pixels,
                                            sixel_float_memo_entry_t *memo)
{
    double input[3];
    double output[3];
    float const *pixel;
    size_t index;
    int channel;
    int converted;
    sixel_color_geometry_t const *source;
    sixel_color_geometry_t const *target;
    uint32_t key[3];
    sixel_float_memo_entry_t *entry;

    source = sixel_color_geometry(colorspace_src == SIXEL_COLORSPACE_SRGB
        ? SIXEL_COLORSPACE_SRGB_LINEAR : colorspace_src);
    target = sixel_color_geometry(colorspace_dst);
    if (colorspace_src == SIXEL_COLORSPACE_SRGB) {
        sixel_colorspace_init_tables();
    }
    for (index = 0u; index < pixel_total; ++index) {
        entry = NULL;
        if (memo != NULL) {
            memcpy(key, pixels + index * 3u, sizeof(key));
            entry = memo + sixel_float_memo_slot(key);
            if (entry->valid && memcmp(entry->key, key, sizeof(key)) == 0) {
                if (converted_pixels != NULL) {
                    memcpy(converted_pixels + index * 3u, entry->value,
                        sizeof(entry->value));
                }
                continue;
            }
        }
        /* Keep each component's initialization visible to GCC's analyzer. */
        pixel = pixels + index * 3u;
        input[0] = pixel[0];
        input[1] = pixel[1];
        input[2] = pixel[2];
        if (colorspace_src == SIXEL_COLORSPACE_SRGB) {
            for (channel = 0; channel < 3; ++channel) {
                input[channel] = sixel_color_decode_srgb_float(input[channel]);
            }
        }
        if (colorspace_src == SIXEL_COLORSPACE_SMPTEC) {
            converted = sixel_color_from_output(output, input,
                colorspace_src, colorspace_dst);
        } else if (colorspace_dst == SIXEL_COLORSPACE_SMPTEC) {
            converted = sixel_color_convert_output(output, input,
                colorspace_src == SIXEL_COLORSPACE_SRGB
                    ? SIXEL_COLORSPACE_SRGB_LINEAR : colorspace_src,
                colorspace_dst);
        } else {
            converted = sixel_geometry_convert(output, input, source, target);
        }
        if (!converted) {
            if (converted_pixels == NULL || converted_pixels == pixels) {
                sixel_helper_set_additional_message(
                    "float frame conversion: nonfinite or domain error.");
            }
            return SIXEL_BAD_INPUT;
        }
        for (channel = 0; channel < 3; ++channel) {
            if (fabs(output[channel]) > FLT_MAX) {
                if (converted_pixels == NULL || converted_pixels == pixels) {
                    sixel_helper_set_additional_message(
                        "float frame conversion: float32 overflow.");
                }
                return SIXEL_BAD_INPUT;
            }
        }
        /* Store only after every domain/finite/storage check succeeds.
         * In-place output may overwrite the input, so retain the saved key. */
        if (entry != NULL) {
            memcpy(entry->key, key, sizeof(key));
            for (channel = 0; channel < 3; ++channel) {
                entry->value[channel] = (float)output[channel];
            }
            entry->valid = 1;
        }
        if (converted_pixels != NULL) {
            for (channel = 0; channel < 3; ++channel) {
                converted_pixels[index * 3u + channel] = (float)output[channel];
            }
        }
    }
    return SIXEL_OK;
}

/* Use the same normalized RGB888 lookup and FP32 store as frame conversion.
 * The caller can provide one triplet or an entire packed span. */
SIXELSTATUS
sixel_color_linearize_rgbf32(float *output, float const *input, size_t count)
{
    SIXELSTATUS status;

    if (output == input) {
        status = sixel_convert_pixels_via_linear_float_chunk(input, count,
            SIXEL_COLORSPACE_SRGB, SIXEL_COLORSPACE_SRGB_LINEAR, NULL, NULL);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }
    return sixel_convert_pixels_via_linear_float_chunk(input, count,
        SIXEL_COLORSPACE_SRGB, SIXEL_COLORSPACE_SRGB_LINEAR, output, NULL);
}

/* A serial call owns one optional memo through validation and writeback.
 * It is never reused for another source/target pair or another call. */
static SIXELSTATUS
sixel_convert_pixels_via_linear_float_serial(float *pixels,
                                             size_t pixel_total,
                                             int colorspace_src,
                                             int colorspace_dst)
{
    sixel_float_memo_entry_t *memo;
    float *converted;
    size_t bytes;
    SIXELSTATUS status;

    memo = sixel_float_memo_create(pixel_total);
    /* A frame larger than the memo can repeatedly evict converted colors
     * between validation and writeback. Convert into scratch once and
     * publish only after the whole frame succeeds. Allocation failure
     * keeps the bounded-memory, two-pass implementation available. */
    if (pixel_total > SIXEL_FLOAT_MEMO_SIZE &&
            pixel_total <= SIZE_MAX / (3u * sizeof(float))) {
        bytes = pixel_total * 3u * sizeof(float);
        converted = malloc(bytes);
        if (converted != NULL) {
            status = sixel_convert_pixels_via_linear_float_chunk(pixels,
                pixel_total, colorspace_src, colorspace_dst, converted, memo);
            if (SIXEL_SUCCEEDED(status)) {
                memcpy(pixels, converted, bytes);
            } else {
                /* Preserve the diagnostic from the validation-only path. */
                (void)sixel_convert_pixels_via_linear_float_chunk(pixels,
                    pixel_total, colorspace_src, colorspace_dst, NULL, memo);
            }
            free(converted);
            free(memo);
            return status;
        }
    }
    status = sixel_convert_pixels_via_linear_float_chunk(pixels,
        pixel_total, colorspace_src, colorspace_dst, NULL, memo);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_convert_pixels_via_linear_float_chunk(pixels,
            pixel_total, colorspace_src, colorspace_dst, pixels, memo);
    }
    free(memo);
    return status;
}

#if SIXEL_ENABLE_THREADS
/*
 * Worker slices the pixel array into fixed chunks to keep writeback ranges
 * disjoint. Only scratch storage is written until every job succeeds.
 */
static int
sixel_colorspace_parallel_worker(sixel_thread_pool_job_t job,
                                 void *userdata,
                                 void *workspace)
{
    sixel_colorspace_parallel_context_t *ctx;
    sixel_float_memo_workspace_t *state;
    sixel_float_memo_entry_t *memo;
    sixel_timeline_logger_t *logger;
    size_t start;
    size_t remaining;
    size_t end;
    int status;
    int start_row;
    int end_row;

    ctx = (sixel_colorspace_parallel_context_t *)userdata;
    logger = NULL;
    start = 0u;
    remaining = 0u;
    end = 0u;
    status = SIXEL_OK;
    start_row = 0;
    end_row = 0;
    if (ctx == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (job.band_index < 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    start = (size_t)job.band_index * ctx->chunk_pixels;
    if (start >= ctx->pixel_total) {
        return SIXEL_OK;
    }

    remaining = ctx->pixel_total - start;
    if (remaining > ctx->chunk_pixels) {
        remaining = ctx->chunk_pixels;
    }

    end = start + remaining;
    logger = ctx->logger;
    if (logger != NULL) {
        start_row = sixel_colorspace_log_clamp(start);
        end_row = sixel_colorspace_log_clamp(end);
        sixel_timeline_logger_logf(logger,
                          "worker",
                          "colorspace",
                          "start",
                          job.band_index,
                          start_row,
                          start_row,
                          end_row,
                          start_row,
                          end_row,
                          "chunk=%" SIXEL_PRI_SIZE,
                          SIXEL_PRINTF_SIZE(remaining));
    }

    state = (sixel_float_memo_workspace_t *)workspace;
    memo = NULL;
    if (state != NULL) {
        if (!state->initialized) {
            state->memo = sixel_float_memo_create(remaining);
            state->initialized = 1;
        }
        memo = state->memo;
    }
    status = sixel_convert_pixels_via_linear_float_chunk(
        ctx->pixels + start * 3u,
        remaining,
        ctx->colorspace_src,
        ctx->colorspace_dst,
        ctx->converted + start * 3u, memo);
    ctx->results[job.band_index] = status;

    if (logger != NULL) {
        sixel_timeline_logger_logf(logger,
                          "worker",
                          "colorspace",
                          "finish",
                          job.band_index,
                          end_row,
                          start_row,
                          end_row,
                          start_row,
                          end_row,
                          "status=%d", status);
    }

    return status;
}
#endif

/* Both frame and public float adapters use this transaction. A temporary
 * RGB32F image costs 12 bytes/pixel (24.9 MB at 1080p), but computes each
 * expensive double-intermediate transform only once. Serial/small calls
 * retain the validate/write path without full-frame scratch storage. Pool
 * workers and the controller keep separate optional memos until the end of
 * this transaction; small chunks reuse their slot's successful conversions.
 * The caller participates, so N slots need only N-1 additional threads. */
static SIXELSTATUS
sixel_convert_pixels_via_linear_float(float *pixels,
                                      size_t size,
                                      int colorspace_src,
                                      int colorspace_dst)
{
    size_t pixel_total;
    SIXELSTATUS status;
    sixel_timeline_logger_t *logger;
#if SIXEL_ENABLE_THREADS
    sixel_colorspace_parallel_context_t ctx;
    sixel_float_memo_workspace_t controller;
    sixel_thread_pool_t *pool;
    sixel_thread_pool_job_t job;
    float *converted;
    SIXELSTATUS *results;
    size_t job_count;
    size_t job_index;
    int threads;
    int ceiling;
    int adaptive;
    int available;
    int submitted;
#endif

    if (colorspace_src == colorspace_dst) {
        return SIXEL_OK;
    }
    if (size % (3u * sizeof(float)) != 0u) {
        return SIXEL_BAD_INPUT;
    }
    pixel_total = size / (3u * sizeof(float));
    logger = NULL;
    (void)sixel_timeline_logger_prepare_env(NULL, &logger);
    sixel_timeline_logger_logf(logger, "controller", "colorspace",
        "configure", -1, -1, 0, sixel_colorspace_log_clamp(pixel_total),
        0, sixel_colorspace_log_clamp(pixel_total), "pixels=%" SIXEL_PRI_SIZE,
        SIXEL_PRINTF_SIZE(pixel_total));

#if SIXEL_ENABLE_THREADS
    threads = sixel_threads_resolve_fanout();
    ceiling = sixel_threading_policy_mode() == SIXEL_THREADING_POLICY_LAZY
        ? 1 : sixel_threads_ceiling();
    /* Small and standalone conversions retain one chunk per execution slot.
     * Only a live donation needs finer chunks and caller-side polling. */
    adaptive = ceiling > threads && pixel_total > 16384u;
    if ((threads > 1 || adaptive) && pixel_total > 1u &&
            pixel_total >= sixel_colorspace_parallel_min_pixels_cached()) {
        if ((size_t)threads > pixel_total) {
            threads = (int)pixel_total;
        }
        memset(&ctx, 0, sizeof(ctx));
        memset(&controller, 0, sizeof(controller));
        ctx.pixels = pixels;
        ctx.pixel_total = pixel_total;
        ctx.chunk_pixels = (pixel_total + (size_t)threads - 1u)
            / (size_t)threads;
        if (adaptive) {
            /* band_index is signed even on 64-bit pixel-address builds. */
            ctx.chunk_pixels = pixel_total / (size_t)INT_MAX + 1u;
            if (ctx.chunk_pixels < 16384u) {
                ctx.chunk_pixels = 16384u;
            }
        }
        ctx.colorspace_src = colorspace_src;
        ctx.colorspace_dst = colorspace_dst;
        ctx.logger = logger;
        job_count = (pixel_total + ctx.chunk_pixels - 1u) / ctx.chunk_pixels;
        converted = (float *)malloc(size);
        results = (SIXELSTATUS *)calloc(job_count, sizeof(*results));
        ctx.converted = converted;
        ctx.results = results;
        pool = NULL;
        status = SIXEL_BAD_ALLOCATION;
        if (converted != NULL && results != NULL && job_count > 1u) {
            status = SIXEL_OK;
            if (threads > 1) {
                status = sixel_colorspace_create_pool(&pool,
                    threads - 1, adaptive ? threads : (int)job_count,
                    sixel_colorspace_parallel_worker, &ctx,
                    sizeof(sixel_float_memo_workspace_t),
                    sixel_float_memo_cleanup);
            }
        }
        if (status == SIXEL_OK && (pool != NULL || adaptive)) {
            sixel_timeline_logger_logf(logger, "controller", "colorspace",
                "start", -1, -1, 0, sixel_colorspace_log_clamp(pixel_total),
                0, sixel_colorspace_log_clamp(pixel_total),
                "threads=%d chunk=%" SIXEL_PRI_SIZE
                " jobs=%" SIXEL_PRI_SIZE, threads,
                SIXEL_PRINTF_SIZE(ctx.chunk_pixels),
                SIXEL_PRINTF_SIZE(job_count));
            job_index = 0u;
            if (adaptive) {
                /* Keep a bounded queue and make the controller compute one
                 * chunk per batch. It can reclaim the donor even when the
                 * initial main reservation is one, without a waiter thread.
                 * grow() may partially succeed: charge the full requested
                 * budget once and never retry those slots on failure. */
                while (job_index < job_count) {
                    available = sixel_threads_reclaim();
                    if (available > threads) {
                        if (pool != NULL) {
                            (void)pool->vtbl->grow(pool, available - threads);
                        } else {
                            (void)sixel_colorspace_create_pool(&pool,
                                available - 1, available,
                                sixel_colorspace_parallel_worker, &ctx,
                                sizeof(sixel_float_memo_workspace_t),
                                sixel_float_memo_cleanup);
                        }
                        threads = available;
                        sixel_timeline_logger_logf(logger, "controller",
                            "colorspace", "grow", -1, -1, 0, 0, 0, 0,
                            "threads=%d", threads);
                    }
                    for (submitted = 1; pool != NULL && submitted < threads
                            && job_index + 1u < job_count; ++submitted) {
                        job.band_index = (int)job_index;
                        if (pool->vtbl->push(pool, job) != SIXEL_OK) {
                            break;
                        }
                        ++job_index;
                    }
                    job.band_index = (int)job_index++;
                    (void)sixel_colorspace_parallel_worker(job, &ctx,
                        &controller);
                }
            }
            /* Only a live pool accepts jobs; the caller handles any suffix. */
            for (; pool != NULL && job_index + 1u < job_count; ++job_index) {
                job.band_index = (int)job_index;
                status = pool->vtbl->push(pool, job);
                if (status != SIXEL_OK) {
                    break;
                }
            }
            /* A rejected submission has not run. Finish that suffix on
             * the caller; accepted jobs own disjoint scratch ranges. */
            for (; job_index < job_count; ++job_index) {
                job.band_index = (int)job_index;
                (void)sixel_colorspace_parallel_worker(job, &ctx,
                    &controller);
            }
            status = SIXEL_OK;
            if (pool != NULL) {
                pool->vtbl->finish(pool);
                status = pool->vtbl->get_error(pool);
                pool->vtbl->unref(pool);
            }
            for (job_index = 0u; job_index < job_count; ++job_index) {
                if (SIXEL_FAILED(results[job_index])) {
                    /* Revalidate only the earliest failing chunk on the
                     * caller to preserve the serial diagnostic in its
                     * thread-local message store. No pixels were changed. */
                    status = sixel_convert_pixels_via_linear_float_chunk(
                        pixels + job_index * ctx.chunk_pixels * 3u,
                        pixel_total - job_index * ctx.chunk_pixels,
                        colorspace_src, colorspace_dst, NULL, NULL);
                    break;
                }
            }
            if (SIXEL_SUCCEEDED(status)) {
                memcpy(pixels, converted, size);
            }
            sixel_timeline_logger_logf(logger, "controller", "colorspace",
                "finish", -1, -1, 0, sixel_colorspace_log_clamp(pixel_total),
                0, sixel_colorspace_log_clamp(pixel_total),
                "parallel status=%d threads=%d", status, threads);
            sixel_float_memo_cleanup(&controller);
            free(results);
            free(converted);
            sixel_timeline_logger_unref(logger);
            return status;
        }
        free(results);
        free(converted);
        sixel_timeline_logger_logf(logger, "controller", "colorspace",
            "fallback", -1, -1, 0, sixel_colorspace_log_clamp(pixel_total),
            0, sixel_colorspace_log_clamp(pixel_total),
            "scratch/threadpool fallback status=%d", status);
    }
#endif

    sixel_timeline_logger_logf(logger, "controller", "colorspace", "start",
        -1, -1, 0, sixel_colorspace_log_clamp(pixel_total),
        0, sixel_colorspace_log_clamp(pixel_total), "serial");
    sixel_timeline_logger_logf(logger, "worker", "colorspace", "start",
        0, 0, 0, sixel_colorspace_log_clamp(pixel_total),
        0, sixel_colorspace_log_clamp(pixel_total), "serial");
    status = sixel_convert_pixels_via_linear_float_serial(pixels,
        pixel_total, colorspace_src, colorspace_dst);
    sixel_timeline_logger_logf(logger, "worker", "colorspace", "finish",
        0, 0, 0, sixel_colorspace_log_clamp(pixel_total),
        0, sixel_colorspace_log_clamp(pixel_total), "serial status=%d", status);
    sixel_timeline_logger_logf(logger, "controller", "colorspace", "finish",
        -1, -1, 0, sixel_colorspace_log_clamp(pixel_total),
        0, sixel_colorspace_log_clamp(pixel_total), "serial status=%d", status);
    sixel_timeline_logger_unref(logger);
    return status;
}

static unsigned char
sixel_colorspace_convert_component(unsigned char value,
                                   int colorspace_src,
                                   int colorspace_dst)
{
    if (colorspace_src == colorspace_dst) {
        return value;
    }

    if (colorspace_src == SIXEL_COLORSPACE_SRGB &&
            colorspace_dst == SIXEL_COLORSPACE_SRGB_LINEAR) {
        return gamma_to_linear_lut[value];
    }

    if (colorspace_src == SIXEL_COLORSPACE_SRGB_LINEAR &&
            colorspace_dst == SIXEL_COLORSPACE_SRGB) {
        return linear_to_gamma_lut[value];
    }

    return value;
}

int
sixel_colorspace_supports_pixelformat(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
    case SIXEL_PIXELFORMAT_BGR888:
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_G8:
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
    case SIXEL_PIXELFORMAT_RGBFLOAT32:
    case SIXEL_PIXELFORMAT_LINEARRGBFLOAT32:
    case SIXEL_PIXELFORMAT_OKLABFLOAT32:
    case SIXEL_PIXELFORMAT_CIELABFLOAT32:
    case SIXEL_PIXELFORMAT_DIN99DFLOAT32:
        return 1;
    default:
        break;
    }

    return 0;
}

static int
sixel_colorspace_supports_byte_format(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
    case SIXEL_PIXELFORMAT_BGR888:
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_G8:
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        return 1;
    default:
        break;
    }

    return 0;
}

static int
sixel_colorspace_supports_lut_pair(int colorspace_src, int colorspace_dst)
{
    if (colorspace_src == SIXEL_COLORSPACE_SRGB &&
            colorspace_dst == SIXEL_COLORSPACE_SRGB_LINEAR) {
        return 1;
    }

    if (colorspace_src == SIXEL_COLORSPACE_SRGB_LINEAR &&
            colorspace_dst == SIXEL_COLORSPACE_SRGB) {
        return 1;
    }

    return 0;
}

SIXELAPI SIXELSTATUS
sixel_helper_convert_colorspace(unsigned char *pixels,
                                size_t size,
                                int pixelformat,
                                int colorspace_src,
                                int colorspace_dst)
{
    size_t i;
    int simd_level;
    int byte_format_supported;
    int lut_pair_supported;

    if (pixels == NULL) {
        sixel_helper_set_additional_message(
            "sixel_helper_convert_colorspace: pixels is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    if (colorspace_src == colorspace_dst) {
        return SIXEL_OK;
    }

    if (!sixel_colorspace_supports_pixelformat(pixelformat)) {
        sixel_helper_set_additional_message(
            "sixel_helper_convert_colorspace: unsupported pixelformat.");
        return SIXEL_BAD_INPUT;
    }

    loader_timeline_optional_mark("post/colorspace");

    /* Float conversion uses its own exact promoted grid, not byte LUTs. */
    if (SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat)) {
        return sixel_convert_pixels_via_linear_float((float *)pixels,
                                                     size,
                                                     colorspace_src,
                                                     colorspace_dst);
    }

    sixel_colorspace_init_tables();

    /*
     * Fast paths rely on LUT-based byte formats.  Filter out unsupported
     * combinations early so we do not waste time probing SIMD kernels that
     * are guaranteed to fail for the current request.
     */
    byte_format_supported =
        sixel_colorspace_supports_byte_format(pixelformat);
    lut_pair_supported = sixel_colorspace_supports_lut_pair(colorspace_src,
                                                            colorspace_dst);
#if defined(SIXEL_USE_SSE2) || defined(SIXEL_USE_NEON)
    simd_level = sixel_cpu_simd_level();
#else
    simd_level = SIXEL_SIMD_LEVEL_SCALAR;
#endif

#if !defined(SIXEL_USE_SSE2) && !defined(SIXEL_USE_NEON)
    /*
     * Suppress unused warnings when all SIMD paths are disabled at
     * compile-time.  These flags are consulted only by SIMD dispatch,
     * so scalar-only builds must explicitly mark them as unused.
     */
    (void)simd_level;
    (void)byte_format_supported;
    (void)lut_pair_supported;
#endif

#if defined(SIXEL_USE_SSE2)
    if (simd_level >= SIXEL_SIMD_LEVEL_SSE2 &&
            byte_format_supported && lut_pair_supported) {
        SIXELSTATUS sse_status;

        sse_status = sixel_colorspace_convert_sse2(pixels,
                                                   size,
                                                   pixelformat,
                                                   colorspace_src,
                                                   colorspace_dst);
        if (sse_status == SIXEL_OK) {
            return SIXEL_OK;
        }
    }
#endif

#if defined(SIXEL_USE_NEON)
    if (simd_level == SIXEL_SIMD_LEVEL_NEON &&
            byte_format_supported && lut_pair_supported &&
            sixel_colorspace_neon_supported_format(pixelformat)) {
        SIXELSTATUS neon_status;

        neon_status = sixel_colorspace_convert_neon(pixels,
                                                    size,
                                                    pixelformat,
                                                    colorspace_src,
                                                    colorspace_dst);
        if (neon_status == SIXEL_OK) {
            return SIXEL_OK;
        }
    }
#endif

    if (colorspace_src == SIXEL_COLORSPACE_OKLAB ||
            colorspace_dst == SIXEL_COLORSPACE_OKLAB ||
            colorspace_src == SIXEL_COLORSPACE_LAB_D65 ||
            colorspace_dst == SIXEL_COLORSPACE_LAB_D65 ||
            colorspace_src == SIXEL_COLORSPACE_DIN99D ||
            colorspace_dst == SIXEL_COLORSPACE_DIN99D ||
            colorspace_src == SIXEL_COLORSPACE_SMPTEC ||
            colorspace_dst == SIXEL_COLORSPACE_SMPTEC) {
        SIXELSTATUS status = sixel_convert_pixels_via_linear(pixels,
                                                             size,
                                                             pixelformat,
                                                             colorspace_src,
                                                             colorspace_dst);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: unsupported "
                "pixelformat for conversion.");
        }
        return status;
    }

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
        if (size % 3 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 2 < size; i += 3) {
            pixels[i + 0] = sixel_colorspace_convert_component(
                pixels[i + 0], colorspace_src, colorspace_dst);
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
            pixels[i + 2] = sixel_colorspace_convert_component(
                pixels[i + 2], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_BGR888:
        if (size % 3 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 2 < size; i += 3) {
            pixels[i + 0] = sixel_colorspace_convert_component(
                pixels[i + 0], colorspace_src, colorspace_dst);
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
            pixels[i + 2] = sixel_colorspace_convert_component(
                pixels[i + 2], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_RGBA8888:
        if (size % 4 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 3 < size; i += 4) {
            pixels[i + 0] = sixel_colorspace_convert_component(
                pixels[i + 0], colorspace_src, colorspace_dst);
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
            pixels[i + 2] = sixel_colorspace_convert_component(
                pixels[i + 2], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_ARGB8888:
        if (size % 4 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 3 < size; i += 4) {
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
            pixels[i + 2] = sixel_colorspace_convert_component(
                pixels[i + 2], colorspace_src, colorspace_dst);
            pixels[i + 3] = sixel_colorspace_convert_component(
                pixels[i + 3], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_BGRA8888:
        if (size % 4 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 3 < size; i += 4) {
            pixels[i + 0] = sixel_colorspace_convert_component(
                pixels[i + 0], colorspace_src, colorspace_dst);
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
            pixels[i + 2] = sixel_colorspace_convert_component(
                pixels[i + 2], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_ABGR8888:
        if (size % 4 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 3 < size; i += 4) {
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
            pixels[i + 2] = sixel_colorspace_convert_component(
                pixels[i + 2], colorspace_src, colorspace_dst);
            pixels[i + 3] = sixel_colorspace_convert_component(
                pixels[i + 3], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_G8:
        for (i = 0; i < size; ++i) {
            pixels[i] = sixel_colorspace_convert_component(
                pixels[i], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_GA88:
        if (size % 2 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 1 < size; i += 2) {
            pixels[i + 0] = sixel_colorspace_convert_component(
                pixels[i + 0], colorspace_src, colorspace_dst);
        }
        break;
    case SIXEL_PIXELFORMAT_AG88:
        if (size % 2 != 0) {
            sixel_helper_set_additional_message(
                "sixel_helper_convert_colorspace: invalid data size.");
            return SIXEL_BAD_INPUT;
        }
        for (i = 0; i + 1 < size; i += 2) {
            pixels[i + 1] = sixel_colorspace_convert_component(
                pixels[i + 1], colorspace_src, colorspace_dst);
        }
        break;
    default:
        sixel_helper_set_additional_message(
            "sixel_helper_convert_colorspace: unsupported pixelformat.");
        return SIXEL_BAD_INPUT;
    }

    return SIXEL_OK;
}

/*
 * Shared analytic transforms preserve intermediate coordinates. Float
 * adapters use these functions regardless of encoder policy selection;
 * byte storage keeps its LUTs and explicit representability limits.
 */
/* Keep LUT construction and analytic fallback in the same compiled body.
 * Inlining at different callers can otherwise change FP contraction. */
#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
double
sixel_color_decode_srgb(double value)
{
    double magnitude;
    double result;

    magnitude = fabs(value);
    result = magnitude <= 0.04045 ? magnitude / 12.92 :
        pow((magnitude + 0.055) / 1.055, 2.4);
    return copysign(result, value);
}

double
sixel_color_encode_srgb(double value)
{
    double magnitude;
    double result;

    magnitude = fabs(value);
    result = magnitude <= 0.0031308 ? magnitude * 12.92 :
        1.055 * pow(magnitude, 1.0 / 2.4) - 0.055;
    return copysign(result, value);
}

static int
sixel_color_triplet_finite(double const value[3])
{
    return isfinite(value[0]) && isfinite(value[1]) && isfinite(value[2]);
}

static void
sixel_geometry_gamma_to_linear(double out[3], double const in[3])
{
    int i;

    for (i = 0; i < 3; ++i) {
        out[i] = sixel_color_decode_srgb(in[i]);
    }
}

static void
sixel_geometry_linear_to_gamma(double out[3], double const in[3])
{
    int i;

    for (i = 0; i < 3; ++i) {
        out[i] = sixel_color_encode_srgb(in[i]);
    }
}

static void
sixel_geometry_oklab_to_linear(double out[3], double const in[3])
{
    sixel_oklab_to_linear_impl(in[0], in[1], in[2],
        &out[0], &out[1], &out[2], 1);
}

static void
sixel_geometry_linear_to_oklab(double out[3], double const in[3])
{
    sixel_linear_to_oklab_impl(in[0], in[1], in[2],
        &out[0], &out[1], &out[2], 1);
}

static void
sixel_geometry_cielab_to_linear(double out[3], double const in[3])
{
    sixel_cielab_to_linear_impl(in[0], in[1], in[2],
        &out[0], &out[1], &out[2], 1);
}

static void
sixel_geometry_linear_to_cielab(double out[3], double const in[3])
{
    sixel_linear_to_cielab_impl(in[0], in[1], in[2],
        &out[0], &out[1], &out[2], 1);
}

static void
sixel_geometry_din99d_to_linear(double out[3], double const in[3])
{
    sixel_din99d_to_linear_impl(in[0], in[1], in[2],
        &out[0], &out[1], &out[2], 1);
}

static void
sixel_geometry_linear_to_din99d(double out[3], double const in[3])
{
    sixel_linear_to_din99d_impl(in[0], in[1], in[2],
        &out[0], &out[1], &out[2], 1);
}

/* Index by the existing coordinate IDs. SMPTE-C occupies an output-only
 * slot. NULL callbacks on a named entry mean linear-sRGB identity. */
static sixel_color_geometry_t const sixel_geometries[] = {
    { "srgb", SIXEL_COLORSPACE_SRGB, SIXEL_PIXELFORMAT_RGBFLOAT32,
      {0, 0, 0}, {1, 1, 1},
      sixel_geometry_gamma_to_linear, sixel_geometry_linear_to_gamma },
    { "srgb-linear", SIXEL_COLORSPACE_SRGB_LINEAR,
      SIXEL_PIXELFORMAT_LINEARRGBFLOAT32,
      {0, 0, 0}, {1, 1, 1}, NULL, NULL },
    { "oklab", SIXEL_COLORSPACE_OKLAB, SIXEL_PIXELFORMAT_OKLABFLOAT32,
      {0, -0.5f, -0.5f}, {1, 0.5f, 0.5f},
      sixel_geometry_oklab_to_linear, sixel_geometry_linear_to_oklab },
    { NULL, SIXEL_COLORSPACE_SMPTEC, 0, {0, 0, 0}, {0, 0, 0}, NULL, NULL },
    { "lab-d65", SIXEL_COLORSPACE_LAB_D65, SIXEL_PIXELFORMAT_CIELABFLOAT32,
      {0, -1.5f, -1.5f}, {1, 1.5f, 1.5f},
      sixel_geometry_cielab_to_linear, sixel_geometry_linear_to_cielab },
    { "din99d", SIXEL_COLORSPACE_DIN99D, SIXEL_PIXELFORMAT_DIN99DFLOAT32,
      {0, -1, -1}, {1, 1, 1},
      sixel_geometry_din99d_to_linear, sixel_geometry_linear_to_din99d }
};

sixel_color_geometry_t const *
sixel_color_geometry(int space)
{
    if ((unsigned int)space >= sizeof(sixel_geometries) /
            sizeof(sixel_geometries[0]) || !sixel_geometries[space].name) {
        return NULL;
    }
    return sixel_geometries + space;
}

static int
sixel_geometry_convert(double out[3], double const in[3],
                       sixel_color_geometry_t const *source,
                       sixel_color_geometry_t const *target)
{
    double linear[3];
    double result[3];
    double const *hub;

    if (!source || !target || !sixel_color_triplet_finite(in)) {
        return 0;
    }
    hub = in;
    if (source->to_linear) {
        source->to_linear(linear, in);
        if (!sixel_color_triplet_finite(linear)) {
            return 0;
        }
        hub = linear;
    }
    if (target->from_linear) {
        target->from_linear(result, hub);
    } else {
        memcpy(result, hub, sizeof(result));
    }
    /* Domain failures (for example DIN99d's log) never publish NaN/Inf. */
    if (!sixel_color_triplet_finite(result)) {
        return 0;
    }
    memcpy(out, result, sizeof(result));
    return 1;
}

int
sixel_color_convert(double out[3], double const in[3], int source, int target)
{
    return out && in && sixel_geometry_convert(out, in,
        sixel_color_geometry(source), sixel_color_geometry(target));
}

int
sixel_color_convert_output(double out[3], double const in[3],
                           int source, int target)
{
    double linear[3];
    double result[3];
    double value;
    int row;
    int column;

    if (target == SIXEL_COLORSPACE_SRGB ||
            target == SIXEL_COLORSPACE_SRGB_LINEAR) {
        return sixel_color_convert(out, in, source, target);
    }
    if (out == NULL || target != SIXEL_COLORSPACE_SMPTEC ||
            !sixel_color_convert(linear, in, source,
                SIXEL_COLORSPACE_SRGB_LINEAR)) {
        return 0;
    }
    for (row = 0; row < 3; ++row) {
        value = 0;
        for (column = 0; column < 3; ++column) {
            value += sixel_linear_srgb_to_smptec_matrix[row][column]
                * linear[column];
        }
        /* The primary matrix needs extended input: clipping an sRGB
         * component before mixing would change the destination color. */
        result[row] = copysign(pow(fabs(value), 1.0 / 2.2), value);
    }
    if (!sixel_color_triplet_finite(result)) {
        return 0;
    }
    memcpy(out, result, sizeof(result));
    return 1;
}

int
sixel_color_from_output(double out[3], double const in[3],
                        int source, int target)
{
    double decoded[3];
    double linear[3];
    int row;
    int column;

    if (source == SIXEL_COLORSPACE_SRGB ||
            source == SIXEL_COLORSPACE_SRGB_LINEAR) {
        return sixel_color_convert(out, in, source, target);
    }
    if (out == NULL || in == NULL || source != SIXEL_COLORSPACE_SMPTEC ||
            !sixel_color_triplet_finite(in)) {
        return 0;
    }
    for (column = 0; column < 3; ++column) {
        decoded[column] = copysign(pow(fabs(in[column]), 2.2), in[column]);
    }
    for (row = 0; row < 3; ++row) {
        linear[row] = 0.0;
        for (column = 0; column < 3; ++column) {
            linear[row] += sixel_linear_smptec_to_srgb_matrix[row][column]
                * decoded[column];
        }
    }
    /* Even bounded destination RGB can lie outside the sRGB cube. Keep
     * that residual intact; the working converter validates every result
     * before publishing, including overflow and invalid target spaces. */
    return sixel_color_convert(out, linear, SIXEL_COLORSPACE_SRGB_LINEAR,
                               target);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_color_convert_rgbf32(float *pixels, size_t count,
                           int source, int target)
{
    if (pixels == NULL || count == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (count > SIZE_MAX / (3u * sizeof(float))) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    /* Serial-only palette/single-color utility. Full frames must use
     * sixel_color_convert_frame_rgbf32() to honor their worker budget. */
    return sixel_convert_pixels_via_linear_float_serial(pixels, count,
        source, target);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_color_convert_frame_rgbf32(float *pixels, size_t count,
                                 int source, int target)
{
    if (pixels == NULL || count == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (count > SIZE_MAX / (3u * sizeof(float))) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    return sixel_convert_pixels_via_linear_float(pixels,
        count * 3u * sizeof(float), source, target);
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
