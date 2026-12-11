/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PROGRESSIVE_REPAIR_METAL_FLOAT32_H
#define LIBSIXEL_PROGRESSIVE_REPAIR_METAL_FLOAT32_H
#include <sixel.h>
#include <6cells.h>

/* Metal scans repair candidates and matches colors in FP32. */
/* @classid progressive/repair.metal.float32 if HAVE_METAL */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_progressive_repair_metal_float32_new(sixel_allocator_t *allocator,
    void **object);
#endif
