/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_6BIT_METAL_8BIT_RESIDENT_H
#define LIBSIXEL_LOOKUP_POLICY_6BIT_METAL_8BIT_RESIDENT_H

#if defined(HAVE_METAL)
#import <Metal/Metal.h>
#include <sixel.h>

typedef struct sixel_lookup_6bit_metal_8bit_resident {
    id<MTLBuffer> pixels, palette, count, masks, table, indexes;
    NSUInteger count_offset;
    unsigned int pixel_count;
    int use_masks;
} sixel_lookup_6bit_metal_8bit_resident_t;

enum { SIXEL_LOOKUP_6BIT_METAL_8BIT_PASSES = 4 };

SIXEL_INTERNAL_API void
sixel_lookup_6bit_metal_8bit_append(NSMutableString *source);

SIXEL_INTERNAL_API int
sixel_lookup_6bit_metal_8bit_prepare(id<MTLLibrary> library,
    id<MTLComputePipelineState> *passes);

/* Record against GPU-written palette entries and count. The caller owns
 * the buffers through completion and submits the command. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_lookup_6bit_metal_8bit_record(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> const *pipelines,
    sixel_lookup_6bit_metal_8bit_resident_t const *input);

#endif /* HAVE_METAL */

#endif
