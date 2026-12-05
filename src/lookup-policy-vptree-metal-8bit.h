/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_VPTREE_METAL_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_VPTREE_METAL_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/vptree.metal.8bit */
SIXELSTATUS sixel_lookup_policy_vptree_metal_8bit_new(sixel_allocator_t *,
    void **);
#if defined(HAVE_METAL)
SIXEL_INTERNAL_API void
sixel_lookup_vptree_metal_8bit_prepare_async(int method);
#endif
#endif
