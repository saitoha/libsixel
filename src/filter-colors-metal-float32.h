/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_FILTER_COLORS_METAL_FLOAT32_H
#define LIBSIXEL_FILTER_COLORS_METAL_FLOAT32_H
#include <sixel.h>
#include <stdint.h>

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32(void *source, float const *linear,
    size_t count, void *destination, float *gamma);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_workspace(void *source, unsigned char const *rgb,
    size_t count, void *destination, float *working, int space);

/* Immutable coefficients and a command-local snapshot of exact repairs.
 * Opaque Metal handles keep this interface available from C sources. */
typedef struct sixel_metal_srgb_transfer {
    void *coefficients;
    uint32_t first, entries;
    uint32_t exact[256 * 2];
} sixel_metal_srgb_transfer_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32_transfer(void *device,
    sixel_metal_srgb_transfer_t *transfer);

/* Resolve a completed command's sparse set of nonzero linear input bits.
 * A slot collision or an unsupported value leaves the snapshot intact. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32_repair(sixel_metal_srgb_transfer_t *transfer,
    uint32_t const *keys, size_t count, unsigned int *repaired);

SIXEL_INTERNAL_API void
sixel_filter_colors_metal_float32_append_shader(void *source);
#endif
