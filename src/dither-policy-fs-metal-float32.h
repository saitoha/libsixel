/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_FS_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_FS_METAL_FLOAT32_H

#include <6cells.h>

/* @classid dither/fs.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_fs_metal_float32_new(
    sixel_allocator_t *, void **);

void sixel_fs_rgbf32_prepare_cell_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *);

void sixel_fs_rgbf32_prepare_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *);

int sixel_fs_rgbf32_prepare_residuals(int, int);
void sixel_fs_rgbf32_release_residuals(void);

/* A resident provider reads the GPU-produced palette count at this byte
 * offset. The producer owns submission, completion and publication. */
typedef struct sixel_fs_metal_float32_resident_options {
    int scan, clamp, cell;
    unsigned int color_limit;
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup;
    double threshold, deadzone;
    float perturb;
    uint32_t perturb_seed;
} sixel_fs_metal_float32_resident_options_t;

#endif
