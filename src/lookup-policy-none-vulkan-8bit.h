/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_NONE_VULKAN_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_NONE_VULKAN_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/none.vulkan.8bit if HAVE_VULKAN */
SIXELSTATUS sixel_lookup_policy_none_vulkan_8bit_new(
    sixel_allocator_t *, void **);
#endif
