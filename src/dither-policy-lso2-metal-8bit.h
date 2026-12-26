/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_LSO2_METAL_8BIT_H
#define LIBSIXEL_DITHER_POLICY_LSO2_METAL_8BIT_H

#include <6cells.h>

int sixel_lso2_metal_8bit_prepare_residuals(int, int);
void sixel_lso2_metal_8bit_release_residuals(void);
/* Count the residency requests that plans have made in this process. */
SIXEL_INTERNAL_API unsigned int
sixel_lso2_metal_8bit_residency_requests(void);

/* @classid dither/lso2.metal.8bit */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_policy_lso2_metal_8bit_new(sixel_allocator_t *, void **);

#if defined(HAVE_METAL)
SIXELSTATUS
sixel_dither_lso2_gpu_metal_prepare(sixel_allocator_t *,
    sixel_dither_policy_prepare_request_t const *,
    sixel_gpu_dither_prepare_request_t const *,
    sixel_gpu_dither_plan_interface_t **);
#endif

#endif
