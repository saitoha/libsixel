/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_HECKBERT_VULKAN_8BIT_H
#define LIBSIXEL_PALETTE_HECKBERT_VULKAN_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* Vulkan splits the byte RGB histogram of the median cut in builds without
 * Metal. The solver owns its device, program and buffers. FEATURE_ERROR
 * means no device or an unsupported request, before any output. */
/* @classid quant/heckbert.vulkan.8bit if HAVE_VULKAN && !HAVE_METAL */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_vulkan_8bit_new(sixel_allocator_t *allocator,
    void **object);

/* Nonzero when the device has headroom for this histogram solve. */
SIXEL_INTERNAL_API int
sixel_palette_heckbert_vulkan_8bit_choose(int gpu_policy);
#endif
