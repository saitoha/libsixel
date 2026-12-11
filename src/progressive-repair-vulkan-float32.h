/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PROGRESSIVE_REPAIR_VULKAN_FLOAT32_H
#define LIBSIXEL_PROGRESSIVE_REPAIR_VULKAN_FLOAT32_H
#include <sixel.h>
#include <6cells.h>

/* Vulkan scans repair candidates and matches colors in FP32. */
/* @classid progressive/repair.vulkan.float32 if HAVE_VULKAN */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_progressive_repair_vulkan_float32_new(sixel_allocator_t *allocator,
    void **object);
#endif
