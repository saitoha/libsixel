/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_DITHER_POLICY_ATKINSON_WEBGPU_8BIT_H
#define LIBSIXEL_DITHER_POLICY_ATKINSON_WEBGPU_8BIT_H
#include "6cells.h"

/* @classid dither/atkinson.webgpu.8bit if HAVE_WEBGPU */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_policy_atkinson_webgpu_8bit_new(sixel_allocator_t *, void **);

#endif
