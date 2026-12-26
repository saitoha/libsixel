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
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef LIBSIXEL_DITHER_COST_H
#define LIBSIXEL_DITHER_COST_H

#include <stddef.h>
#include <stdint.h>
#include "dither-policy-private.h"

/*
 * Byte-aware 6delta (byte_weight, W), shared by every error diffusion.
 *
 * A SIXEL band spends most delta bytes on positioning: selecting a color and
 * skipping columns cost several bytes even when they lead to one pixel. The
 * ordinary rule compares colors only, so isolated updates are its dearest
 * output. Here every candidate pays W squared RGB units per estimated byte
 * and the smallest sum wins:
 *
 *   distance(sample, color) + W * scale * bytes(color)
 *
 * The retained color needs no bytes. Painting it again would be free as well,
 * but keeping also saves the terminal's work. The diffusion spreads the
 * residual of the winner, kept or painted. Small errors therefore accumulate
 * until one pixel can pay for all of them. A positional dither carries no
 * error, so it has nothing to repay a kept pixel with and ignores W.
 *
 * The threshold and its refresh masks still come first: a pixel within them
 * is kept without weighing anything.
 */

/* One column holds the six rows of the current SIXEL band. */
#define SIXEL_COST_STRIDE  8
#define SIXEL_COST_BLOCK   8

typedef struct sixel_dither_cost {
    sixel_index_t *cells;       /* painted indices, SIXEL_COST_STRIDE apart */
    unsigned char *painted;     /* bit N of a column: row N is painted */
    unsigned char *scales;      /* texture scale per 8x6 block */
    unsigned char *storage;     /* owns the three arrays above */
    sixel_dither_t *dither;
    struct sixel_lookup_policy_interface *lookup;
    int width;
    int columns;                /* blocks per row */
    int first_band;             /* absolute SIXEL band of scales row 0 */
    unsigned int weight;
    int hint;                   /* palette index of the last lookup */
    unsigned char wire[SIXEL_PALETTE_MAX * 3];
    /* Neighboring columns share most colors. Charges only rise during one
     * search, so a color needs a single comparison per pixel. */
    uint32_t seen[SIXEL_PALETTE_MAX];
    uint32_t search;
    /* State of the current row. */
    sixel_dither_6delta_row_t delta;
    unsigned char const *row_scales;
    unsigned char *skip;
    size_t absolute_index;
    int row;                    /* row inside its SIXEL band */
    int step;
    int record;
} sixel_dither_cost_t;

/* Nonzero when METHOD diffuses errors, so that W has a meaning. */
SIXEL_INTERNAL_API int
sixel_dither_cost_supported(int method);

/* Nonzero when REQUEST must use the byte cost. */
SIXEL_INTERNAL_API int
sixel_dither_cost_active(sixel_dither_policy_effective_t const *request);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_cost_init(sixel_dither_cost_t *cost,
                       sixel_dither_policy_effective_t const *request);

SIXEL_INTERNAL_API void
sixel_dither_cost_free(sixel_dither_cost_t *cost);

SIXEL_INTERNAL_API void
sixel_dither_cost_begin_row(sixel_dither_cost_t *cost,
                            int absolute_y, int step, int record);

/* Choose the color of SAMPLE at column X: a palette index, -1 to keep the
 * retained color, which RETAINED then receives, or -2 on a failed lookup. */
SIXEL_INTERNAL_API int
sixel_dither_cost_select(sixel_dither_cost_t *cost,
                         unsigned char const *sample, int x,
                         unsigned char const **retained);

/* Nonzero when a float32 REQUEST must use the byte cost. */
SIXEL_INTERNAL_API int
sixel_dither_cost_float32_active(
    sixel_dither_policy_effective_t const *request);

/* Dither REQUEST with METHOD and the byte cost. Colors compete in 8-bit
 * gamma RGB units without rounding the sample, and the residual stays in the
 * working space. The source is read only. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_cost_float32_apply(
    sixel_dither_policy_effective_t const *request, int method);

#if defined(HAVE_METAL)
/* Columns that one thread of a Metal cost kernel owns. */
#define SIXEL_COST_METAL_SEGMENT  128u

/* Append the diffusion taps of METHOD to SOURCE, an NSMutableString. */
SIXELSTATUS
sixel_dither_cost_metal_append_taps(void *source, int method, int perturb);

/* Prepare the shared cost kernel for the diffusion CONFIGURATION names.
 * SIXEL_FEATURE_ERROR means that the ordinary plan must serve it, because
 * W is zero or the lookup answers whole tiles only. */
SIXELSTATUS
sixel_dither_cost_gpu_metal_prepare(sixel_allocator_t *,
    sixel_dither_policy_prepare_request_t const *,
    sixel_gpu_dither_prepare_request_t const *,
    sixel_gpu_dither_plan_interface_t **);
#endif

#endif /* LIBSIXEL_DITHER_COST_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
