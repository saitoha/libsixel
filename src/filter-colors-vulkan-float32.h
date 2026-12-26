/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_FILTER_COLORS_VULKAN_FLOAT32_H
#define LIBSIXEL_FILTER_COLORS_VULKAN_FLOAT32_H
#include <stdint.h>
#include <sixel.h>

SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_colors_vulkan_float32(void const *input, float *output,
    size_t count, int space, int linear);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_refresh_vulkan_float32(void const *input, int width, int height,
    int space, uint32_t result[128]);
#endif
