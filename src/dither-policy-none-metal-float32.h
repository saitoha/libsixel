/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_NONE_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_NONE_METAL_FLOAT32_H
#include <6cells.h>

/* @classid dither/none.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_none_metal_float32_new(
    sixel_allocator_t *, void **);
SIXEL_INTERNAL_API void
sixel_dither_none_metal_float32_prepare_delta_async(void);
SIXEL_INTERNAL_API int
sixel_dither_none_metal_float32_refresh_lookup(int);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_none_metal_float32_run(sixel_palette_t *,
    sixel_palette_apply_run_request_t const *, int);
#endif
