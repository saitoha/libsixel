/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_BLOCKCULL_VULKAN_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_BLOCKCULL_VULKAN_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/blockcull.vulkan.8bit if HAVE_VULKAN */
SIXELSTATUS sixel_lookup_policy_blockcull_vulkan_8bit_new(sixel_allocator_t *,
    void **);
#endif
