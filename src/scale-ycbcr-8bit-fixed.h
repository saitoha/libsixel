/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_SCALE_YCBCR_8BIT_FIXED_H
#define LIBSIXEL_SCALE_YCBCR_8BIT_FIXED_H
#include <sixel.h>

typedef struct sixel_ycbcr_fixed_axis {
    int pos, count, weight[16];
} sixel_ycbcr_fixed_axis_t;

int
sixel_ycbcr_fixed_axis(sixel_ycbcr_fixed_axis_t *out, int src, int dst,
    int alignment, int unit);

int
sixel_ycbcr_fixed_pack_planes(unsigned char *dst,
    unsigned char const *const planes[3], int const strides[3], int sw, int sh);

typedef struct sixel_ycbcr_fixed_ops {
    void *(*create)(void);
    void (*destroy)(void *);
    int (*prepare)(void *, int, int, int, int,
        sixel_ycbcr_rgb8_fixed_transfer_t const *);
    int (*run)(void *, unsigned char const *const [3], int const [3], float,
        float, int, unsigned char *);
    unsigned char *(*input)(void *, int, int, int, int, unsigned int *);
    int (*input_export)(void *, int, int, int, int,
        sixel_ycbcr_rgb8_fixed_export_t *);
    SIXELSTATUS (*run_frame)(void *, float, float, int, sixel_frame_t **);
    /* Optional: write packed RGB into a native buffer of this backend.
     * Return 1, without running, when the buffer is not usable. */
    int (*run_native)(void *, unsigned char const *const [3], int const [3],
        float, float, int, void *);
} sixel_ycbcr_fixed_ops_t;

#if defined(HAVE_METAL)
extern sixel_ycbcr_fixed_ops_t const sixel_ycbcr_fixed_metal_ops;
#endif
#if defined(HAVE_VULKAN)
extern sixel_ycbcr_fixed_ops_t const sixel_ycbcr_fixed_vulkan_ops;
extern sixel_ycbcr_fixed_ops_t const sixel_ycbcr_fixed_vulkan_frame_ops;
#endif
#endif
