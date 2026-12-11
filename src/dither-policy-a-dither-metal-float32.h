/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_A_DITHER_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_A_DITHER_METAL_FLOAT32_H
#include <6cells.h>
#include "encoder-body-device.h"

/* @classid dither/a_dither.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_a_dither_metal_float32_new(
    sixel_allocator_t *, void **);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_a_dither_metal_float32_run(sixel_dither_t *,
    sixel_palette_apply_run_request_t const *, int,
    sixel_retained_update_t *, sixel_palette_resident_body_t *, int, int);
#endif
