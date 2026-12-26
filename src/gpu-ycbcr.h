/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_GPU_YCBCR_H
#define LIBSIXEL_GPU_YCBCR_H

#include <stdint.h>
#include <sixel.h>
#include "6cells.h"

/* On success the frame takes ownership of one GPU buffer reference. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_ycbcr_gpu_rgb8_frame_new(sixel_frame_t **out, int width, int height,
    unsigned char *mapping, sixel_gpu_buffer_interface_t *buffer,
    sixel_allocator_t *allocator);

/* Packed RGB888 storage of a conversion target, or NULL when the frame has
 * another size or description. */
SIXEL_INTERNAL_API unsigned char *
sixel_frame_get_rgb8_target(sixel_frame_t *frame, int width, int height);

#define SIXEL_YCBCR_GPU_SDR_TABLE 2

/* std430 in GLSL and scalar struct layout in Metal. The host derives taps
 * once, using the CPU's reconstruction, phase, and edge normalization. */
typedef struct sixel_ycbcr_gpu_taps {
    int32_t first, count;
    float weights[17];
} sixel_ycbcr_gpu_taps_t;

typedef struct sixel_ycbcr_gpu_params {
    uint32_t sw, cw, width, height;
    uint32_t cb_offset, cr_offset, chroma_step, transfer;
    float offset, scale, matrix[4];
} sixel_ycbcr_gpu_params_t;

typedef struct sixel_ycbcr_gpu_plan {
    size_t luma_bytes, chroma_bytes;
    size_t input_bytes, output_bytes, taps_bytes;
} sixel_ycbcr_gpu_plan_t;

typedef struct sixel_ycbcr_gpu_ops {
    SIXELSTATUS (*create)(void **, sixel_ycbcr_gpu_plan_t const *,
        sixel_ycbcr_gpu_taps_t const *, sixel_allocator_t *);
    void (*destroy)(void *, sixel_allocator_t *);
    SIXELSTATUS (*run)(void *, sixel_ycbcr_gpu_plan_t const *,
        sixel_ycbcr_gpu_params_t const *, sixel_ycbcr_frame_view_t const *,
        unsigned char *, size_t, sixel_gpu_buffer_interface_t **,
        unsigned char **);
    /* Optional: write packed RGB into a native buffer of this backend.
     * Return SIXEL_FALSE, without running, when it is not usable. */
    SIXELSTATUS (*run_native)(void *, sixel_ycbcr_gpu_params_t const *,
        sixel_ycbcr_frame_view_t const *, void *);
} sixel_ycbcr_gpu_ops_t;

#ifdef HAVE_METAL
extern sixel_ycbcr_gpu_ops_t const sixel_ycbcr_gpu_metal;
#endif
#ifdef HAVE_VULKAN
SIXEL_INTERNAL_API SIXELSTATUS
sixel_ycbcr_gpu_linear_frame_new(sixel_frame_t **out, int width, int height,
    void *mapping, sixel_gpu_buffer_interface_t *buffer,
    sixel_color_def_t const *definition);
extern sixel_ycbcr_gpu_ops_t const sixel_ycbcr_gpu_vulkan;
SIXEL_INTERNAL_API SIXELSTATUS
sixel_scale_ycbcr_vulkan_float32(sixel_ycbcr_rgbf32_vulkan_t *c,
    sixel_ycbcr_frame_view_t const *view, sixel_ycbcr_gpu_params_t *p,
    int nearest, int fixed, sixel_ycbcr_sdr_t const *sdr, sixel_frame_t **out);
#endif

void
sixel_ycbcr_gpu_upload(unsigned char *dst, sixel_ycbcr_gpu_params_t const *p,
                      sixel_ycbcr_frame_view_t const *source);

void
sixel_ycbcr_gpu_readback(unsigned char *dst, size_t stride,
    unsigned char const *src, sixel_ycbcr_gpu_params_t const *p);

void
sixel_scale_ycbcr_gpu_axis(sixel_ycbcr_gpu_taps_t *out, int src, int dst,
                          int phase, int nearest);

#endif
