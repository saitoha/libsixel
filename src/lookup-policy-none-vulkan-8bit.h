/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_NONE_VULKAN_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_NONE_VULKAN_8BIT_H
#include <sixel.h>
#include <6cells.h>

SIXELSTATUS sixel_gpu_lookup_none_vulkan_8bit_create(
    sixel_allocator_t *, sixel_gpu_lookup_preparer_interface_t **);
#endif
