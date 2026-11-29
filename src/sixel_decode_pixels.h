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

/*
 * Shared SIXEL memory decoding helper for packed pixel output.
 */
#ifndef SIXEL_DECODE_PIXELS_H
#define SIXEL_DECODE_PIXELS_H

#include <stddef.h>

#include <sixel.h>

/* The packed-pixel decoder's existing per-axis resource limit. */
#define SIXEL_DECODE_PIXELS_MAX_SIZE 6000

/*
 * Internal result bits from sixel_decode_direct_mapped().  The decoder's final
 * pass writes every RGBA pixel, and when it can vouch for all of them it says
 * whether every alpha byte is 255, so conversion needs no scan of its own.
 * Conversion consumes both bits; they never reach a public result.
 */
#define SIXEL_DECODE_PIXELS_RESULT_ALPHA_KNOWN_INTERNAL  0x40000000u
#define SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE_INTERNAL 0x80000000u
/* The pixels are a band-column buffer, not RGBA. */
#define SIXEL_DECODE_PIXELS_RESULT_BANDCOLUMNS_INTERNAL  0x20000000u
#define SIXEL_DECODE_PIXELS_RESULT_INTERNAL_MASK \
    (SIXEL_DECODE_PIXELS_RESULT_ALPHA_KNOWN_INTERNAL | \
     SIXEL_DECODE_PIXELS_RESULT_ALPHA_OPAQUE_INTERNAL | \
     SIXEL_DECODE_PIXELS_RESULT_BANDCOLUMNS_INTERNAL)
/* Decode flag: keep band columns when every pixel can be represented. */
#define SIXEL_DECODE_PIXELS_OPTION_BANDCOLUMNS_INTERNAL  0x40000000u
/* Decode flag: the decoder's GPU policy allows parsing kept band columns on
 * the device; the CPU workers still decide whatever the device declines. */
#define SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL          0x20000000u
/* Decode flag: the GPU policy is FORCE; try the device for any body size. */
#define SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL    0x10000000u
#define SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL 0x08000000u

/* Pull one complete paint into a retained canvas. Input bytes are borrowed
 * until close; returned RGBA is borrowed until the next call. Offsets include
 * inter-packet framing, so a caller can account for every transmitted byte.
 * Animation accepts clear/background packets as well as preserving deltas.
 * SIXEL_FALSE means validated EOF; any other failure invalidates the stream. */
typedef struct sixel_sequence_decoder sixel_sequence_decoder_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_sequence_open(sixel_sequence_decoder_t **decoder,
    unsigned char const *data, size_t size, int animation,
    sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_sequence_next(sixel_sequence_decoder_t *decoder,
    unsigned char const **rgba, int *width, int *height,
    size_t *byte_end);

SIXEL_INTERNAL_API void
sixel_sequence_close(sixel_sequence_decoder_t *decoder);

/* Compose an explicitly declared capture through EOF, preserving paint RGB.
 * If requested, report the pass count for this sequence. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_sequence_mapped(unsigned char const *data, size_t size,
    sixel_palette_transform_t const *transform, unsigned char **pixels,
    int *width, int *height, unsigned int *flags, size_t *passes,
    sixel_allocator_t *allocator);

/* Reference implementations for optional differential tests only. The
 * aspect switch (0: automatic, 1: reference, 2: no density fallback) must
 * only be changed between calls with no active decoders. */
SIXEL_INTERNAL_API void sixel_decode_aspect_reference(int enabled);
SIXEL_INTERNAL_API void
sixel_sequence_set_exact(sixel_sequence_decoder_t *decoder);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_sequence_mapped_exact(unsigned char const *data, size_t size,
    sixel_palette_transform_t const *transform, unsigned char **pixels,
    int *width, int *height, unsigned int *flags, size_t *passes,
    sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS sixel_decode_pixels_mapped_prescan(
    unsigned char const *data, size_t size,
    sixel_decode_options_t const *options,
    sixel_palette_transform_t const *transform,
    sixel_decode_prescan_t const *plan, sixel_decode_result_t *result,
    sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS sixel_decode_direct_prescanned(
    unsigned char *p, int len, unsigned int decode_flags,
    sixel_palette_transform_t const *transform, int body_only,
    int const *body_params, size_t body_nparams, unsigned char **pixels,
    int *pwidth, int *pheight, unsigned char **palette, int *ncolors,
    unsigned int *result_flags, sixel_allocator_t *allocator,
    sixel_decode_prescan_t const *plan);

SIXEL_INTERNAL_API SIXELSTATUS sixel_decode_direct_mapped(
    unsigned char *p, int len, unsigned int decode_flags,
    sixel_palette_transform_t const *transform, int body_only,
    int const *body_params, size_t body_nparams, unsigned char **pixels,
    int *pwidth, int *pheight, unsigned char **palette, int *ncolors,
    unsigned int *result_flags, sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS sixel_decode_raw_mapped(
    unsigned char *p, int len, unsigned int decode_flags,
    sixel_palette_transform_t const *transform, unsigned char **pixels,
    unsigned char **paint_mask, int *pwidth, int *pheight,
    unsigned char **palette, int *ncolors, unsigned int *result_flags,
    sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_raw_with_options(unsigned char *p,
                              int len,
                              unsigned int decode_flags,
                              unsigned char **pixels,
                              int *pwidth,
                              int *pheight,
                              unsigned char **palette,
                              int *ncolors,
                              unsigned int *result_flags,
                              sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_raw_with_options_mask(unsigned char *p,
                                   int len,
                                   unsigned int decode_flags,
                                   unsigned char **pixels,
                                   unsigned char **paint_mask,
                                   int *pwidth,
                                   int *pheight,
                                   unsigned char **palette,
                                   int *ncolors,
                                   unsigned int *result_flags,
                                   sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_direct_with_options(unsigned char *p,
                                 int len,
                                 unsigned int decode_flags,
                                 unsigned char **pixels,
                                 int *pwidth,
                                 int *pheight,
                                 unsigned char **palette,
                                 int *ncolors,
                                 unsigned int *result_flags,
                                 sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_direct_body_with_options(unsigned char *p,
                                      int len,
                                      unsigned int decode_flags,
                                      int const *params,
                                      size_t nparams,
                                      unsigned char **pixels,
                                      int *pwidth,
                                      int *pheight,
                                      unsigned char **palette,
                                      int *ncolors,
                                      unsigned int *result_flags,
                                      sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_kundither_fast4_with_options(unsigned char *p,
                                          int len,
                                          int direct_output,
                                          int similarity_bias,
                                          unsigned int decode_flags,
                                          unsigned int *result_flags,
                                          unsigned char **pixels,
                                          int *pwidth,
                                          int *pheight,
                                          sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_pixels_finish_rgba(unsigned char **decoded,
                                int width,
                                int height,
                                int pixelformat,
                                unsigned char const *bg,
                                unsigned int result_flags,
                                sixel_decode_result_t *result,
                                sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_pixels(unsigned char const *data,
                    size_t size,
                    sixel_decode_options_t const *options,
                    sixel_decode_result_t *result,
                    sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_decode_pixels_body(unsigned char const *body,
                         size_t body_size,
                         int const *params,
                         size_t nparams,
                         sixel_decode_options_t const *options,
                         sixel_decode_result_t *result,
                         sixel_allocator_t *allocator);

#endif /* SIXEL_DECODE_PIXELS_H */


/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
