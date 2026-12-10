/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_REFRESH_SPATIAL_METAL_FLOAT32_H
#define LIBSIXEL_REFRESH_SPATIAL_METAL_FLOAT32_H

#include <sixel.h>
#include <stdint.h>

/* The activity worker owns its frame until the compact map is ready. */
typedef struct sixel_refresh_spatial_metal_float32
    sixel_refresh_spatial_metal_float32_t;

SIXEL_INTERNAL_API void
sixel_refresh_spatial_metal_float32_free(
    sixel_refresh_spatial_metal_float32_t *);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_refresh_spatial_metal_float32_build(
    sixel_refresh_spatial_metal_float32_t **, sixel_frame_t *,
    uint32_t activity[128]);

#endif
