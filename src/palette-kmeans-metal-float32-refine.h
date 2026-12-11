/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_KMEANS_METAL_FLOAT32_REFINE_H
#define LIBSIXEL_PALETTE_KMEANS_METAL_FLOAT32_REFINE_H
#include <sixel.h>
#include <6cells.h>

/* Metal refines weighted k-means centers in FP32. */
/* @classid quant/kmeans.metal.float32 if HAVE_METAL */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_kmeans_metal_float32_refine_new(sixel_allocator_t *allocator,
    void **object);

/* The kernels share their program and buffer layout with the resident
 * palette pipeline in palette-kmeans-metal.m, which implements these. */
SIXEL_INTERNAL_API int sixel_kmeans_metal_is_available(void);
SIXEL_INTERNAL_API int sixel_kmeans_metal_is_initialized(void);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_kmeans_metal_refine(sixel_kmeans_refine_request_t const *request,
    unsigned int *iterations);
#endif
