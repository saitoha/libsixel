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

#ifndef LIBSIXEL_LOOKUP_POLICY_ORDERED_H
#define LIBSIXEL_LOOKUP_POLICY_ORDERED_H

#include "lookup-policy.h"

#ifdef __cplusplus
extern "C" {
#endif


/* The packed palette is optional and can be reused for every row. */
SIXEL_INTERNAL_API void
sixel_lookup_ordered_pack_palette(unsigned char const *palette, int ncolors,
    uint32_t *packed);

/* Sorted squared-distance keys for one row and 8 x 8 x 8 grid seeds. */
SIXEL_INTERNAL_API void
sixel_lookup_ordered_row(unsigned char const *palette, int ncolors,
    int row, uint32_t *keys, uint32_t const *packed);

SIXEL_INTERNAL_API void
sixel_lookup_ordered_seeds(unsigned char const *palette, int ncolors,
    unsigned char *seeds);

/* @classid lookup/ordered.8bit */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_lookup_policy_ordered_8bit_new(
    sixel_allocator_t *allocator,
    void **policy);

/* @classid lookup/ordered.float32 */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_lookup_policy_ordered_float32_new(
    sixel_allocator_t *allocator,
    void **policy);

#ifdef __cplusplus
}
#endif

#endif /* LIBSIXEL_LOOKUP_POLICY_ORDERED_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
