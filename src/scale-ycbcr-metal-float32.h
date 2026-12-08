/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_SCALE_YCBCR_METAL_FLOAT32_H
#define LIBSIXEL_SCALE_YCBCR_METAL_FLOAT32_H

#include <sixel.h>

#if defined(HAVE_METAL)
#include "gpu-ycbcr.h"
SIXELSTATUS
sixel_scale_ycbcr_metal_float32(sixel_ycbcr_rgbf32_metal_t *converter,
    sixel_ycbcr_frame_view_t const *source, int full_range,
    sixel_frame_t **out);

SIXELSTATUS
sixel_scale_ycbcr_metal_float32_resize(sixel_ycbcr_rgbf32_metal_t *converter,
    sixel_ycbcr_frame_view_t const *view,
    sixel_ycbcr_gpu_params_t const *params,
    int nearest, sixel_ycbcr_sdr_t const *sdr, sixel_frame_t **out);
#endif

#endif
