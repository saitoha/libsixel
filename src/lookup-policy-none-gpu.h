/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_NONE_GPU_H
#define LIBSIXEL_LOOKUP_POLICY_NONE_GPU_H
#include <sixel.h>
#include <6cells.h>
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_lookup_none_create(
    sixel_allocator_t *, sixel_gpu_lookup_preparer_interface_t **);

SIXELSTATUS sixel_gpu_lookup_none_metal_8bit_create(
    sixel_allocator_t *, sixel_gpu_lookup_preparer_interface_t **);
#if defined(HAVE_VULKAN)
SIXELSTATUS sixel_gpu_lookup_none_vulkan_8bit_create(
    sixel_allocator_t *, sixel_gpu_lookup_preparer_interface_t **);
#endif
#if defined(HAVE_WEBGPU)
SIXELSTATUS sixel_gpu_lookup_none_webgpu_8bit_create(
    sixel_allocator_t *, sixel_gpu_lookup_preparer_interface_t **);
#endif
#endif
