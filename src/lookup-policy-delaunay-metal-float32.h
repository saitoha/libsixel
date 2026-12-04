/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_DELAUNAY_METAL_FLOAT32_H
#define LIBSIXEL_LOOKUP_POLICY_DELAUNAY_METAL_FLOAT32_H
#include <6cells.h>

/* @classid lookup/delaunay.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_lookup_policy_delaunay_metal_float32_new(
    sixel_allocator_t *, void **);
void sixel_lookup_policy_delaunay_metal_float32_prepare_async(void);
#endif
