/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_SIERRA1_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_SIERRA1_METAL_FLOAT32_H

#include <6cells.h>

/* @classid dither/sierra1.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_sierra1_metal_float32_new(
    sixel_allocator_t *, void **);

void sixel_sierra1_rgbf32_prepare_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *);

void sixel_sierra1_rgbf32_prepare_cell_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *);

int sixel_sierra1_rgbf32_prepare_residuals(int, int, size_t);
void sixel_sierra1_rgbf32_release_residuals(void);

struct sixel_metal_float32_diffusion_record;
struct sixel_metal_float32_diffusion_scratch;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_sierra1_metal_float32_record_retained(
    struct sixel_metal_float32_diffusion_record const *,
    struct sixel_metal_float32_diffusion_scratch *);

#endif
