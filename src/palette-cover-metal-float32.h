/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_COVER_METAL_FLOAT32_H
#define LIBSIXEL_PALETTE_COVER_METAL_FLOAT32_H

#if defined(HAVE_METAL)
#import <Metal/Metal.h>

#include <stdint.h>
#include <sixel.h>

enum { SIXEL_METAL_FLOAT32_COVER_CELLS = 4096 };

typedef struct sixel_cover_metal_float32_grid {
    uint32_t width, stride, columns, samples, byte_input, contiguous;
} sixel_cover_metal_float32_grid_t;

typedef struct sixel_cover_metal_float32 {
    id<MTLComputePipelineState> repair, gather, score;
    id<MTLBuffer> histogram, cells, source, decode;
    sixel_cover_metal_float32_grid_t grid;
    unsigned int histogram_binbits;
} sixel_cover_metal_float32_t;

SIXEL_INTERNAL_API int
sixel_palette_cover_metal_float32_prepare(id<MTLDevice> device,
    sixel_cover_metal_float32_t *cover, int soft, int gather);

SIXEL_INTERNAL_API void
sixel_palette_cover_metal_float32_record(id<MTLComputeCommandEncoder> encoder,
    sixel_cover_metal_float32_t const *cover, id<MTLBuffer> palette,
    id<MTLBuffer> count, NSUInteger count_offset, id<MTLBuffer> failure,
    NSUInteger failure_offset, unsigned int capacity, unsigned int anchors,
    int grow, id<MTLBuffer> dispatch, unsigned int small_groups,
    unsigned int large_groups);

#endif

#endif
