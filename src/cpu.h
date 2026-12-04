/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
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

#ifndef LIBSIXEL_CPU_H
#define LIBSIXEL_CPU_H

#include <sixel.h>

#ifdef __cplusplus
extern "C" {
#endif

enum sixel_simd_level {
    SIXEL_SIMD_LEVEL_SCALAR = 0,
    SIXEL_SIMD_LEVEL_SSE2,
    SIXEL_SIMD_LEVEL_AVX,
    SIXEL_SIMD_LEVEL_AVX2,
    SIXEL_SIMD_LEVEL_NEON,
    /* ARM extension ceilings are requests; the base level stops at NEON. */
    SIXEL_SIMD_LEVEL_DOTPROD,
    SIXEL_SIMD_LEVEL_I8MM
};

/* Resolved level and optional capabilities include the runtime ceiling. */
SIXEL_INTERNAL_API int
sixel_cpu_simd_level(void);

#if SIXEL_SIMD_NEON_DOTPROD
SIXEL_INTERNAL_API int
sixel_cpu_neon_dotprod_available(void);
#endif

#if SIXEL_SIMD_NEON_I8MM
SIXEL_INTERNAL_API int
sixel_cpu_neon_i8mm_available(void);
#endif

void
sixel_cpu_reset_simd_cache(void);


#ifdef __cplusplus
}
#endif

#endif /* LIBSIXEL_CPU_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
