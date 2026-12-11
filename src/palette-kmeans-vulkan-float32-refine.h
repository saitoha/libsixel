/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_KMEANS_VULKAN_FLOAT32_REFINE_H
#define LIBSIXEL_PALETTE_KMEANS_VULKAN_FLOAT32_REFINE_H
#include <sixel.h>
#include <6cells.h>

/* Vulkan refines weighted k-means centers in FP32. */
/* @classid quant/kmeans.vulkan.float32 if HAVE_VULKAN */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_kmeans_vulkan_float32_refine_new(sixel_allocator_t *allocator,
    void **object);
#endif
