/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_FILTER_SAMPLE_METAL_FLOAT32_H
#define LIBSIXEL_FILTER_SAMPLE_METAL_FLOAT32_H

#include <stdint.h>
#include <sixel.h>
#include <6cells.h>

/* The caller retains the source frame until synchronous gathering returns. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_metal_float32(sixel_frame_interface_t *frame,
    void const *pixels, unsigned int width, unsigned int height,
    unsigned int x, unsigned int y, unsigned int step, unsigned int columns,
    unsigned int rows, void *output);

/* Each cell is count, RGB low words, then RGB high words. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_filter_sample_solid_metal_float32(sixel_frame_interface_t *frame,
    float const *pixels, unsigned int width, unsigned int height,
    unsigned int x, unsigned int y, unsigned int columns, unsigned int rows,
    uint32_t *cells);

#endif
