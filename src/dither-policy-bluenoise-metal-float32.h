/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_BLUENOISE_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_BLUENOISE_METAL_FLOAT32_H
#include <6cells.h>

/* @classid dither/bluenoise.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_bluenoise_metal_float32_new(
    sixel_allocator_t *, void **);
#endif
