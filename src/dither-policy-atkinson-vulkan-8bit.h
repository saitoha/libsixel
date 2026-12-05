/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_ATKINSON_VULKAN_8BIT_H
#define LIBSIXEL_DITHER_POLICY_ATKINSON_VULKAN_8BIT_H
#include "6cells.h"

/* @classid dither/atkinson.vulkan.8bit if HAVE_VULKAN */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_policy_atkinson_vulkan_8bit_new(sixel_allocator_t *, void **);

#endif
