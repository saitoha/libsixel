/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_ATKINSON_METAL_8BIT_H
#define LIBSIXEL_DITHER_POLICY_ATKINSON_METAL_8BIT_H

#include <6cells.h>

int sixel_atkinson_metal_8bit_prepare_residuals(int, int);
void sixel_atkinson_metal_8bit_release_residuals(void);

/* @classid dither/atkinson.metal.8bit */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_policy_atkinson_metal_8bit_new(sixel_allocator_t *, void **);

#if defined(HAVE_METAL)
SIXELSTATUS
sixel_dither_atkinson_gpu_metal_prepare(sixel_allocator_t *,
    sixel_dither_policy_prepare_request_t const *,
    sixel_gpu_dither_prepare_request_t const *,
    sixel_gpu_dither_plan_interface_t **);
#endif

#endif
