/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_NONE_METAL_8BIT_H
#define LIBSIXEL_DITHER_POLICY_NONE_METAL_8BIT_H
#include "gpu-program.h"

/* @classid dither/none.metal.8bit if HAVE_METAL */
SIXELSTATUS sixel_dither_policy_none_metal_8bit_new(
    sixel_allocator_t *, void **);

extern sixel_gpu_dither_program_t const sixel_dither_none_metal_8bit_program;
#endif
