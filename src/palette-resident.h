/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_RESIDENT_H
#define LIBSIXEL_PALETTE_RESIDENT_H

#include <stdint.h>
#include <sixel.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Both backends consume this plan. The program views are optional for
 * backends which specialize the lookup directly from its policy ID. */
struct sixel_filter_sample_grid;
struct sixel_gpu_lookup_rgbf32_program_view;

typedef struct sixel_resident_float32_request {
    struct sixel_filter_sample_grid const *grid;
    unsigned int colors, iterations, minimum_iterations, binbits;
    unsigned int restarts;
    uint32_t seed;
    unsigned int ward_colors, ward_iterations, cover_anchors, cover_capacity;
    int strength_fixed, cover_grow, cover_soft;
    double snap_rate;
    float threshold;
    int pixelformat, linear, lookup, diffuse, body_gri_limit, snap_policy;
    float strength;
    unsigned int phase_x, phase_y, channel_rgb, small_build_groups;
    struct sixel_gpu_lookup_rgbf32_program_view const *program;
} sixel_resident_float32_request_t;

typedef struct sixel_resident_float32_fs {
    int scan, clamp, cell;
    unsigned int color_limit;
    struct sixel_gpu_lookup_rgbf32_program_view const *lookup;
    double threshold, deadzone;
    float perturb;
    uint32_t perturb_seed;
} sixel_resident_float32_fs_t;

typedef struct sixel_resident_float32_ward {
    unsigned int oversplit, lloyd, representative;
} sixel_resident_float32_ward_t;

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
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

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_heckbert_vulkan_native(float const *pixels, unsigned int count,
    int format, unsigned int limit, int average, float *palette,
    unsigned int *colors, unsigned int *distinct);

struct sixel_palette_resident_body;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_vulkan_resident_float32(
    struct sixel_resident_float32_request const *request,
    struct sixel_resident_float32_fs const *fs,
    int heckbert, unsigned int representative, void const *input,
    unsigned char *indexes, float *palette, unsigned int *colors,
    struct sixel_palette_resident_body *body);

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
