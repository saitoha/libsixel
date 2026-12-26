/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POINT_VULKAN_FLOAT32_H
#define LIBSIXEL_DITHER_POINT_VULKAN_FLOAT32_H
#include <6cells.h>

/* @classid dither/none.vulkan.float32 if HAVE_VULKAN */
SIXELSTATUS sixel_dither_policy_none_vulkan_float32_new(
    sixel_allocator_t *, void **);
/* @classid dither/a_dither.vulkan.float32 if HAVE_VULKAN */
SIXELSTATUS sixel_dither_policy_a_dither_vulkan_float32_new(
    sixel_allocator_t *, void **);
/* @classid dither/x_dither.vulkan.float32 if HAVE_VULKAN */
SIXELSTATUS sixel_dither_policy_x_dither_vulkan_float32_new(
    sixel_allocator_t *, void **);
/* @classid dither/bluenoise.vulkan.float32 if HAVE_VULKAN */
SIXELSTATUS sixel_dither_policy_bluenoise_vulkan_float32_new(
    sixel_allocator_t *, void **);
#endif
