/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_HECKBERT_METAL_8BIT_H
#define LIBSIXEL_PALETTE_HECKBERT_METAL_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* Metal splits the byte RGB histogram of the median cut. The solver owns its
 * device, program and buffers. FEATURE_ERROR means no device or an
 * unsupported request, before any output. */
/* @classid quant/heckbert.metal.8bit if HAVE_METAL */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_metal_8bit_new(sixel_allocator_t *allocator,
    void **object);
#endif
