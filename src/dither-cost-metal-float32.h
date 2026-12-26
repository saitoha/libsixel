/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_COST_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_COST_METAL_FLOAT32_H

/* The amalgamation emits this header before its Objective-C callers.
 * Keep Metal types out of the portable C translation unit. */
#if defined(HAVE_METAL)
#include <stddef.h>
#include <stdint.h>
#include "gpu-runtime-metal.h"

/* One weighted dispatch for the retained float32 route, whose owner
 * serializes the calls and keeps every buffer alive until completion. */
typedef struct sixel_dither_cost_metal_float32_record {
    /* The command, the source, the palette, the index plane, the failure
     * flag, the geometry, the clamp and the lookup. The caller replaces a
     * lookup that answers whole tiles only. */
    sixel_metal_float32_diffusion_record_t diffusion;
    int method;
    int space;
    unsigned int byte_weight;
    int diffuse_kept;
    id<MTLBuffer> skip;
    id<MTLBuffer> history;              /* nil without a retained plane */
    id<MTLBuffer> valid;
    /* Source and arguments of the retained comparison, which the kernel
     * shares for its threshold and its color transforms. */
    char const *const *retained_source;
    void const *delta;
    size_t delta_size;
    unsigned char const *wire;          /* RGB888 of each register */
    float const *levels;                /* 256 normalized codes */
    float const *linear;                /* 256 pairs, unused by gamma RGB */
    uint32_t const *thresholds;
    size_t thresholds_size;
    uint32_t const *activity;
    size_t activity_size;
} sixel_dither_cost_metal_float32_record_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_cost_metal_float32_encode(
    sixel_dither_cost_metal_float32_record_t const *record,
    sixel_metal_float32_diffusion_scratch_t *scratch);

#endif /* HAVE_METAL */
#endif
