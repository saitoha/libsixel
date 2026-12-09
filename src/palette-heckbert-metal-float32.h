/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_HECKBERT_METAL_FLOAT32_H
#define LIBSIXEL_PALETTE_HECKBERT_METAL_FLOAT32_H

#include <sixel.h>
#include <stdint.h>

#include "filter-sample.h"
#include "dither-policy-fs-metal-float32.h"

/* A non-null retry_conversion requests linear sRGB conversion before
 * sampling. It reports whether the caller should try staged conversion.
 * An unsupported population returns SIXEL_FALSE before publication. */
struct sixel_palette_resident_body;

/* One entry per register follows the fixed-size packed float palette.
 * Coordinates certify the result against late repairs or palette edits. */
typedef struct sixel_heckbert_oklab_rgb101 {
    float coordinates[3];
    uint32_t code;
} sixel_heckbert_oklab_rgb101_t;

/* On success the caller owns the shared Metal palette allocation. The
 * optional uncertainty flag reports a declined certificate or host repair. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_oklab(void *source, const float *pixels,
    sixel_filter_sample_grid_t const *grid, size_t count, unsigned int limit,
    int average_colors, void **palette_storage, float **palette,
    unsigned int *colors, unsigned int *distinct, int *uncertain);

typedef struct sixel_heckbert_metal_float32_ward {
    unsigned int oversplit, lloyd, representative;
} sixel_heckbert_metal_float32_ward_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_float32(sixel_filter_sample_grid_t const *grid,
    void *metal_input, void const *pixels, int pixelformat, unsigned int limit,
    unsigned char *indexes, float *palette, unsigned int *colors,
    int *retry_conversion, int average_colors, int snap_policy, double rate,
    unsigned int cover_anchors, unsigned int cover_capacity, int cover_grow,
    int cover_soft, sixel_heckbert_metal_float32_ward_t const *ward,
    sixel_fs_metal_float32_resident_options_t const *fs, int body_gri_limit,
    struct sixel_palette_resident_body *body);

#endif
