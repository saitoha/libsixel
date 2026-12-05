/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_BLUENOISE_VULKAN_8BIT_H
#define LIBSIXEL_DITHER_POLICY_BLUENOISE_VULKAN_8BIT_H
#include "gpu-program.h"

/* @classid dither/bluenoise.vulkan.8bit if HAVE_VULKAN */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_policy_bluenoise_vulkan_8bit_new(sixel_allocator_t *, void **);

SIXEL_INTERNAL_API extern sixel_gpu_dither_program_t const
    sixel_dither_bluenoise_vulkan_8bit_program;

#endif
