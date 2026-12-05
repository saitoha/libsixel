/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_DELAUNAY_VULKAN_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_DELAUNAY_VULKAN_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/delaunay.vulkan.8bit if HAVE_VULKAN */
SIXELSTATUS sixel_lookup_policy_delaunay_vulkan_8bit_new(sixel_allocator_t *,
    void **);
#endif
