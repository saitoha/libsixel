/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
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

#ifndef SIXEL_DECODER_PARALLEL_H
#define SIXEL_DECODER_PARALLEL_H

#include <sixel.h>

#include "decoder-image.h"
#include "timeline-logger.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sixel_decoder_undither_context {
    int enabled;
    int direct_output;
    int similarity_bias;
    unsigned char *pixels;
    unsigned char *palette;
    int ncolors;
    int palette_size;
    int pixel_size;
    sixel_allocator_t *allocator;
} sixel_decoder_undither_context_t;

/*
 * Keep the private worker controls exported: Windows Meson test_runner builds
 * link through the shared libsixel import library while decoder regression
 * tests call these helpers directly.
 */
SIXEL_INTERNAL_API int
sixel_decoder_parallel_resolve_threads(void);

/*
 * Upper bound on the workers an ordinary decode can keep busy.  One worker
 * per body or pixel share, but never fewer than the minimum crew, matches
 * the wall time of a larger crew at a lower wakeup cost.
 */
#define SIXEL_DECODER_PARALLEL_MIN_CREW 4
#define SIXEL_DECODER_PARALLEL_BODY_SHARE (128u * 1024u)
#define SIXEL_DECODER_PARALLEL_PIXEL_SHARE (512u * 1024u)
SIXEL_INTERNAL_API int
sixel_decoder_parallel_useful_workers(int payload_len, int width, int height);

/*
 * Workers a decoder object keeps between decodes.  A parallel decode started
 * under an object scope that offers the set runs its parse and gather workers
 * on these threads instead of creating and joining threads per image.  The
 * set grows to the largest worker count used and idles on a condition
 * variable in between.  Destroy joins every thread; the owner must not be
 * decoding.  Without thread support both calls do nothing.
 */
typedef struct sixel_decoder_resident sixel_decoder_resident_t;
SIXEL_INTERNAL_API SIXELSTATUS
sixel_decoder_resident_new(sixel_decoder_resident_t **resident);
SIXEL_INTERNAL_API void
sixel_decoder_resident_destroy(sixel_decoder_resident_t *resident);
/* Threads the set holds now; 0 without thread support.  For tests. */
SIXEL_INTERNAL_API int
sixel_decoder_resident_threads(sixel_decoder_resident_t *resident);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_decoder_parallel_override_threads(char const *text);
SIXEL_INTERNAL_API int
sixel_decoder_parallel_skew_percent(void);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_decoder_parallel_request_start(int direct_mode,
                                     int ormode,
                                     unsigned char *input,
                                     int length,
                                     unsigned char *anchor,
                                     image_buffer_t *image,
                                     int initial_color_index,
                                     int const *palette,
                                     sixel_timeline_logger_t *logger,
                                     unsigned int decode_flags,
                                     int *painted_outside_raster,
                                     sixel_decoder_undither_context_t
                                         *undither);

#ifdef __cplusplus
}
#endif

#endif /* SIXEL_DECODER_PARALLEL_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
