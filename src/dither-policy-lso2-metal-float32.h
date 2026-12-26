/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_LSO2_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_LSO2_METAL_FLOAT32_H

#include <6cells.h>

/* @classid dither/lso2.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_lso2_metal_float32_new(
    sixel_allocator_t *, void **);

int sixel_lso2_rgbf32_prepare_residuals(int, int, int, size_t);
void sixel_lso2_rgbf32_release_residuals(void);

void sixel_lso2_rgbf32_prepare_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *);

void sixel_lso2_rgbf32_prepare_cell_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *);

struct sixel_metal_float32_diffusion_record;
struct sixel_metal_float32_diffusion_scratch;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_lso2_metal_float32_record_retained(
    struct sixel_metal_float32_diffusion_record const *,
    struct sixel_metal_float32_diffusion_scratch *);

/* Return the coefficients of every residual size, one row per tap, as a
 * retained MTLBuffer on the default device. GAIN is a sixel_lso2_gain_t. */
void *
sixel_lso2_rgbf32_cost_weights(int gain);

#endif
