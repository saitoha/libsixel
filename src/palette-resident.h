/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_RESIDENT_H
#define LIBSIXEL_PALETTE_RESIDENT_H

#include <sixel.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
struct sixel_filter_sample_grid;
struct sixel_gpu_palette_request;

typedef struct sixel_palette_resident_request {
    struct sixel_filter_sample_grid const *grid;
    unsigned int colors;
    int quantizer;
    unsigned int min_iterations, max_iterations;
    float threshold;
    unsigned int snap, cover, soft, grow;
    unsigned int ward_colors, ward_iterations, representative;
    double snap_rate;
    int body_gri_limit;
    int lookup_policy;
    struct sixel_gpu_palette_request const *position;
} sixel_palette_resident_request_t;

struct sixel_palette_resident_body;

/* A single GPU submission owns every intermediate. Caller storage is
 * published only after a successful indexed solve. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_metal_resident(sixel_palette_resident_request_t const *request,
    void *metal_input, unsigned char const *rgb, unsigned char *indices,
    unsigned char *palette, unsigned int *colors,
    struct sixel_palette_resident_body *body);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_vulkan_resident(sixel_palette_resident_request_t const *request,
    unsigned char const *rgb, unsigned char *indices,
    unsigned char *palette, unsigned int *colors,
    struct sixel_palette_resident_body *body);
#endif

#ifdef __cplusplus
}
#endif

#endif /* LIBSIXEL_PALETTE_RESIDENT_H */
