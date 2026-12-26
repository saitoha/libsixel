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

#ifndef SIXEL_DECODER_IMAGE_H
#define SIXEL_DECODER_IMAGE_H

#include <sixel.h>
#include <stdint.h>

#ifndef SIXEL_PALETTE_MAX_DECODER
#define SIXEL_PALETTE_MAX_DECODER 65536
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct image_buffer {
    union {
        void *p;
        unsigned char *in_bytes;
        unsigned short *in_shorts;
    } pixels;
    int width;
    int height;
    int depth;
    int ncolors;
    unsigned char *paint_mask;
    /* One word per band column; high planes are allocated only above 255. */
    uint64_t *ormode_planes;
    uint64_t *ormode_high_planes;
    /* Ordinary overwrite mode: six byte indexes plus paint coverage. */
    uint64_t *normal_columns;
    int palette[SIXEL_PALETTE_MAX_DECODER];
    /* Zero for ordinary images; strict packets carry their vertical scale.
     * These fields are read-only while parallel workers own the image. */
    int capture;
    unsigned char const *capture_defined;
    /* After a successful RGBA decode: 1 when every alpha byte is 255, 0 when
     * one is not, -1 when the final pass did not establish it. */
    int alpha_opaque;
    /* Band-column output (SIXEL_PIXELFORMAT_BANDCOLUMNS): requested by the
     * caller; the block holds the palette header and then the columns, and
     * is allocated before a CPU gather writes it. A resident GPU attempt
     * starts with just the palette header and a borrowed allocator. A CPU
     * gather replaces that header with a full block if the device declines.
     * band_kept selects the band result in place of the RGBA pixels. */
    int keep_columns;
    /* The decode call owns this optional input metadata. */
    sixel_decode_prescan_t const *prescan;
    unsigned char *band_block;
    sixel_allocator_t *band_allocator; /* Only while band_block is a header. */
    int band_width;
    int band_height;
    int band_kept;
} image_buffer_t;

/* Only threaded decode paths allocate a band block. The amalgamation
 * emits this header even when both callers are compiled out. */
#if SIXEL_ENABLE_THREADS
static inline unsigned char *
sixel_decoder_image_allocate_band_block(image_buffer_t const *image,
                                        sixel_allocator_t *allocator)
{
    size_t words;

    words = (size_t)image->width * (size_t)((image->height + 5) / 6);
    return (unsigned char *)sixel_allocator_calloc(
        allocator, 1u, SIXEL_BANDCOLUMNS_PALETTE_BYTES + words * 8u);
}
#endif

/* The palette count includes the highest painted register, even when the
 * stream paints with the initial foreground before any color command. */
static inline void
image_buffer_note_index(image_buffer_t *image, int index)
{
    if (image->depth != 4 && index >= image->ncolors) {
        image->ncolors = index + 1;
    }
}

/*
 * Decoder request tests initialize a private image buffer through test_runner.
 * Export this constructor so Windows shared-library builds can link it.
 */
SIXEL_INTERNAL_API SIXELSTATUS
image_buffer_init(image_buffer_t *image,
                  int width,
                  int height,
                  int bgindex,
                  int depth,
                  int keep_paint_mask,
                  sixel_allocator_t *allocator);

SIXEL_INTERNAL_API SIXELSTATUS
image_buffer_enable_ormode(image_buffer_t *image,
                           sixel_allocator_t *allocator);

SIXEL_INTERNAL_API void
image_buffer_finalize_ormode(image_buffer_t *image);

/* Materialize disjoint band ranges without changing shared parser state.
 * The caller owns validated bounds 0 <= first <= end <= ceil(height / 6). */
SIXEL_INTERNAL_API int
image_buffer_finalize_normal_bands(image_buffer_t *image, int first, int end);

/* Source starts at the first destination band. Worker-local columns can
 * therefore publish disjoint absolute rows without rebasing a pointer before
 * its allocation. Palette and destination metadata remain read-only. */
SIXEL_INTERNAL_API int
image_buffer_finalize_normal_columns(image_buffer_t *image,
                                      uint64_t const *source,
                                      int first, int end);

SIXELSTATUS image_buffer_resize(image_buffer_t *image,
                                int width,
                                int height,
                                int bgindex,
                                sixel_allocator_t *allocator);

#ifdef __cplusplus
}
#endif

#endif /* SIXEL_DECODER_IMAGE_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
