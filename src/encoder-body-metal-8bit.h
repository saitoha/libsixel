/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_ENCODER_BODY_GPU_METAL_H
#define LIBSIXEL_ENCODER_BODY_GPU_METAL_H

#if defined(HAVE_METAL)
#import <Metal/Metal.h>
#include "encoder-body-device.h"

typedef struct sixel_body_metal_palette {
    id<MTLBuffer> rgb;
    id<MTLBuffer> count;
    id<MTLBuffer> state;
    NSUInteger count_offset;
    NSUInteger failure_offset;
    /* A nonzero FP32 repair count prevents publishing speculative bytes. */
    id<MTLBuffer> rechecks;
    int float32;
} sixel_body_metal_palette_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_body_metal_resident_new(sixel_body_gpu_t **result);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_body_metal_record(sixel_body_gpu_t *context, id<MTLCommandBuffer> command,
    id<MTLBuffer> indices, sixel_body_metal_palette_t const *palette,
    unsigned int width, unsigned int height, unsigned int max_colors,
    int limited);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_body_metal_record_delta(sixel_body_gpu_t *context,
    id<MTLCommandBuffer> command, id<MTLBuffer> indexes, id<MTLBuffer> skip,
    id<MTLBuffer> failure, sixel_wire_palette_view_t const *wire,
    unsigned int width, unsigned int height, unsigned int colors,
    int limited, int independent_bands);
/* Call after the submitting command completes. Only the spelled bytes and
 * their length are shared with the host. The caller owns the returned copy. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_body_metal_copy(sixel_body_gpu_t *context, unsigned char **bytes,
                      int *size);
#endif
#endif
