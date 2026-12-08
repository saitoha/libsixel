/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_SNAP_METAL_FLOAT32_H
#define LIBSIXEL_PALETTE_SNAP_METAL_FLOAT32_H

#if defined(HAVE_METAL)
#import <Metal/Metal.h>

#include <sixel.h>

SIXEL_INTERNAL_API id<MTLComputePipelineState>
sixel_palette_snap_metal_float32_prepare(id<MTLDevice> device);

SIXEL_INTERNAL_API void
sixel_palette_snap_metal_float32_record(id<MTLComputeCommandEncoder> encoder,
    id<MTLComputePipelineState> pipeline, id<MTLBuffer> palette,
    id<MTLBuffer> count, NSUInteger count_offset, id<MTLBuffer> failure,
    NSUInteger failure_offset, unsigned int limit, int snap_policy,
    double rate);

#endif

#endif
