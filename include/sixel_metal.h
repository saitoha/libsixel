/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_SIXEL_METAL_H
#define LIBSIXEL_SIXEL_METAL_H

#include <sixel.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sixel_metal_decoder sixel_metal_decoder_t;
typedef struct sixel_metal_band_frame sixel_metal_band_frame_t;
typedef struct sixel_metal_decode_request {
    unsigned char const *data;
    size_t size;
    sixel_decode_options_t const *options;
    sixel_palette_transform_t const *transform;
    sixel_decode_prescan_t const *prescan;
    sixel_allocator_t *allocator;
} sixel_metal_decode_request_t;

typedef struct sixel_metal_band_view {
    void *device;  /* Borrowed MTLDevice. */
    void *columns; /* Borrowed MTLBuffer. */
    size_t columns_bytes;
    unsigned char const *palette_rgba;
} sixel_metal_band_view_t;

/* Available in Metal builds. Pass the application's MTLCommandQueue as
 * a borrowed pointer (__bridge void * under ARC). The decoder retains the
 * queue. Keep a decoder reference during each decode. */
SIXELAPI SIXELSTATUS
sixel_metal_decoder_create(void *native_queue,
                           sixel_metal_decoder_t **out);
SIXELAPI void sixel_metal_decoder_ref(sixel_metal_decoder_t *decoder);
SIXELAPI void sixel_metal_decoder_unref(sixel_metal_decoder_t *decoder);

/* Success supplies either a private GPU column buffer or CPU result pixels.
 * The queue's parser commands have completed when decode returns. The view
 * borrows a 256-entry RGBA palette and packed 64-bit columns in band order.
 * Retain the frame through any GPU commands that read the view. A decline,
 * device failure, or NULL decoder selects the normal CPU decode result. */
SIXELAPI SIXELSTATUS
sixel_metal_decoder_decode(sixel_metal_decoder_t *decoder,
                           sixel_metal_decode_request_t const *request,
                           sixel_decode_result_t *result,
                           sixel_metal_band_frame_t **frame);
SIXELAPI void sixel_metal_band_frame_view(
    sixel_metal_band_frame_t const *frame, sixel_metal_band_view_t *view);
SIXELAPI void sixel_metal_band_frame_ref(sixel_metal_band_frame_t *frame);
SIXELAPI void sixel_metal_band_frame_unref(sixel_metal_band_frame_t *frame);

#ifdef __cplusplus
}
#endif
#endif
