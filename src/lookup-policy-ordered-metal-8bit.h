/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_ORDERED_METAL_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_ORDERED_METAL_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/ordered.metal.8bit if HAVE_METAL */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_lookup_policy_ordered_metal_8bit_new(
    sixel_allocator_t *, void **);
#endif
