/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_RESIDENT_VULKAN_H
#define LIBSIXEL_PALETTE_RESIDENT_VULKAN_H
#include "gpu-runtime-vulkan.h"

#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
struct sixel_resident_float32_request;
struct sixel_resident_float32_fs;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_vk_resident_map(sixel_vk_runtime_t *runtime, VkCommandBuffer cmd,
    struct sixel_resident_float32_request const *r,
    struct sixel_resident_float32_fs const *fs,
    sixel_vk_buffer_t const *pixels, sixel_vk_buffer_t const *palette,
    sixel_vk_buffer_t const *result, sixel_vk_buffer_t const *mapped,
    float const *noise);

/* Both precisions use the same body descriptors. Keep the submission
 * gate held through readback even when the runtime unlocks for a fence. */
SIXEL_INTERNAL_API sixel_vk_submission_t *
sixel_vk_resident_submission(void);

SIXEL_INTERNAL_API uint32_t
sixel_vk_heckbert_threads(sixel_vk_runtime_t *runtime);

/* The resident-palette submission owns these descriptors and scratch
 * buffers, including the period when it releases the runtime lock. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_vk_body_record_resident(sixel_vk_runtime_t *runtime,
    VkCommandBuffer command, sixel_vk_buffer_t const *indices,
    sixel_vk_buffer_t const *palette, uint32_t width, uint32_t height,
    int limited, VkQueryPool timestamps);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_vk_body_read_resident(sixel_vk_runtime_t *runtime, unsigned char **bytes,
    int *size);
#endif
#endif
