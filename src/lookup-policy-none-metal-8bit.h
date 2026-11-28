/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_NONE_METAL_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_NONE_METAL_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/none.metal.8bit if HAVE_METAL */
SIXELSTATUS sixel_lookup_policy_none_metal_8bit_new(
    sixel_allocator_t *, void **);
#endif
