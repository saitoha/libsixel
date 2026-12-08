/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_APPLY_METAL_FLOAT32_H
#define LIBSIXEL_PALETTE_APPLY_METAL_FLOAT32_H

#if defined(HAVE_METAL)
#import <Metal/Metal.h>
#include <stdint.h>
#include <sixel.h>

#include "dither-policy-fs-metal-float32.h"

typedef struct sixel_palette_apply_metal_float32_grid {
    id<MTLBuffer> pixels, palette, palette_state, status, masks, indexes;
    id<MTLBuffer> decode, transfer, repair, shifts, rechecks;
    uint32_t const *exact;
    NSUInteger count_offset, status_offset;
    uint32_t count, byte_input, linear, transfer_first, transfer_entries;
    uint32_t width, diffuse, phase_x, phase_y, channel_rgb, recheck_limit;
    uint32_t dynamic_strength;
    float strength;
} sixel_palette_apply_metal_float32_grid_t;

typedef struct sixel_palette_apply_metal_float32_cached {
    id<MTLBuffer> pixels, palette, palette_state, indexes, decode, transfer;
    id<MTLBuffer> slots, occupied, registers, raw_slots, raw_registers;
    id<MTLBuffer> samples, repair;
    uint32_t const *exact;
    uint32_t width, stride, columns, count, byte_input, linear;
    uint32_t transfer_first, transfer_entries, exact_limit;
} sixel_palette_apply_metal_float32_cached_t;

enum { SIXEL_FP32_APPLY_GRID_PASSES = 2, SIXEL_FP32_APPLY_CACHE_PASSES = 3,
       SIXEL_FP32_APPLY_CACHED_PIPELINES = 4 };

SIXEL_INTERNAL_API void
sixel_palette_apply_metal_float32_append_grid(NSMutableString *source);

SIXEL_INTERNAL_API void
sixel_palette_apply_metal_float32_append_cache(NSMutableString *source);

SIXEL_INTERNAL_API int
sixel_palette_apply_metal_float32_prepare(id<MTLLibrary> library,
    id<MTLComputePipelineState> *passes, int cached);

/* The caller owns the command, buffer lifetimes and completion. Both paths
 * read palette entries and the count from device-written buffers. */
SIXEL_INTERNAL_API void
sixel_palette_apply_metal_float32_record_grid(
    id<MTLComputeCommandEncoder> encoder, id<MTLComputePipelineState> *passes,
    sixel_palette_apply_metal_float32_grid_t const *input, int build_masks);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_apply_metal_float32_record_cache(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> *passes,
    sixel_palette_apply_metal_float32_cached_t const *input,
    id<MTLCounterSampleBuffer> counters, unsigned int counter_offset);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_apply_metal_float32_record_diffusion_source(
    id<MTLCommandBuffer> command, id<MTLComputePipelineState> pipeline,
    sixel_palette_apply_metal_float32_cached_t const *input,
    id<MTLBuffer> gamma);

/* The owner may reuse scratch only after the preceding command completes. */
typedef struct sixel_fs_metal_float32_scratch {
    id<MTLBuffer> residuals, workspace;
} sixel_fs_metal_float32_scratch_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_fs_metal_float32_record(id<MTLCommandBuffer> command,
    id<MTLBuffer> pixels, id<MTLBuffer> palette, id<MTLBuffer> count,
    NSUInteger count_offset, id<MTLBuffer> indexes, id<MTLBuffer> failure,
    NSUInteger failure_offset, id<MTLBuffer> queries,
    unsigned int width, unsigned int height, unsigned int exact_limit,
    sixel_fs_metal_float32_resident_options_t const *options,
    sixel_fs_metal_float32_scratch_t *scratch);

#endif /* HAVE_METAL */

#endif
