/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_FILTER_COLORS_METAL_FLOAT32_H
#define LIBSIXEL_FILTER_COLORS_METAL_FLOAT32_H
#include <sixel.h>
#include <stdint.h>

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32(void *source, float const *linear,
    size_t count, void *destination, float *gamma);

/* Encode into the caller's command. A rounding miss sets the supplied
 * failure word and leaves publication to the caller after completion. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_metal_float32_encode(void *command, void *source,
    void *destination, size_t count, void *failure, size_t offset,
    uint32_t reason);
#endif
