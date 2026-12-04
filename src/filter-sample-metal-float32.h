/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_FILTER_SAMPLE_METAL_FLOAT32_H
#define LIBSIXEL_FILTER_SAMPLE_METAL_FLOAT32_H

#include <sixel.h>
#include <6cells.h>

/* The caller retains the source frame until synchronous gathering returns. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_metal_float32(sixel_frame_interface_t *frame,
    void const *pixels, unsigned int width, unsigned int height,
    unsigned int x, unsigned int y, unsigned int step, unsigned int columns,
    unsigned int rows, void *output);

#endif
