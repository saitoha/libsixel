/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_FS_METAL_FLOAT32_H
#define LIBSIXEL_DITHER_POLICY_FS_METAL_FLOAT32_H

#include "palette-resident.h"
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

typedef sixel_resident_float32_fs_t
    sixel_fs_metal_float32_resident_options_t;

#endif
