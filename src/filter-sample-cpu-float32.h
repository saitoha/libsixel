/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_FILTER_SAMPLE_CPU_FLOAT32_H
#define LIBSIXEL_FILTER_SAMPLE_CPU_FLOAT32_H

#include <stdint.h>
#include <sixel.h>

/* Histogram cells contain a count and three sums in low and high words.
 * CPU and GPU paths use the same representation and select anchors on CPU. */
SIXEL_INTERNAL_API void
sixel_sample_solid_float32_histogram(float const *pixels,
    unsigned char const *mask, int width, int height, int clip_x, int clip_y,
    unsigned int columns, unsigned int rows, uint32_t *cells);

unsigned int
sixel_sample_solid_float32_select(uint32_t const *cells, float *out,
    sixel_allocator_t *allocator);

#endif
