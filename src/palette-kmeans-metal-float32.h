/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PALETTE_KMEANS_METAL_FLOAT32_H
#define LIBSIXEL_PALETTE_KMEANS_METAL_FLOAT32_H

#include <stdint.h>
#include <sixel.h>

#include "filter-sample.h"
#include <6cells.h>

typedef struct sixel_kmeans_metal_float32_request {
    sixel_filter_sample_grid_t const *grid;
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
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
} sixel_kmeans_metal_float32_request_t;

struct sixel_palette_resident_body;

typedef struct sixel_metal_float32_kmeans_slot
    sixel_metal_float32_kmeans_slot_t;

/* A successful submit retains the input and owns the slot until collect or
 * discard. Only collect publishes palette and indexes. */
SIXEL_INTERNAL_API sixel_metal_float32_kmeans_slot_t *
sixel_palette_kmeans_metal_float32_slot_new(void);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_kmeans_metal_float32_submit(
    sixel_metal_float32_kmeans_slot_t *slot,
    sixel_kmeans_metal_float32_request_t const *request, void *metal_input,
    void const *pixels);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_kmeans_metal_float32_collect(
    sixel_metal_float32_kmeans_slot_t *slot, unsigned char *indexes,
    float *palette, unsigned int *colors, int *retry_srgb,
    struct sixel_palette_resident_body *body);

SIXEL_INTERNAL_API void
sixel_palette_kmeans_metal_float32_discard(
    sixel_metal_float32_kmeans_slot_t *slot);

SIXEL_INTERNAL_API void
sixel_palette_kmeans_metal_float32_slot_free(
    sixel_metal_float32_kmeans_slot_t *slot);

/* Resident FP32 hard binning, PCA, Lloyd and certified point application.
 * A declined attempt leaves the caller's palette and indexes untouched.
 * retry_srgb permits a staged transfer when native linear rounding fails. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_kmeans_metal_float32(
    sixel_kmeans_metal_float32_request_t const *request, void *metal_input,
    void const *pixels, unsigned char *indexes, float *palette,
    unsigned int *colors, int *retry_srgb,
    struct sixel_palette_resident_body *body);

/* Buffer slots and host structs of the primary Lloyd kernels. */
enum {
    SIXEL_KM_POINTS,
    SIXEL_KM_WEIGHTS,
    SIXEL_KM_CENTERS,
    SIXEL_KM_MEMBERSHIP,
    SIXEL_KM_DISTANCES,
    SIXEL_KM_PARTIALS,
    SIXEL_KM_SUMS,
    SIXEL_KM_STATE,
    SIXEL_KM_MAXIMA,
    SIXEL_KM_BUFFERS
};

typedef struct sixel_km_metal_params {
    uint32_t points;
    uint32_t centers;
    uint32_t groups;
    uint32_t min_iterations;
    uint32_t round_centers;
    float threshold;
} sixel_km_metal_params_t;

typedef struct sixel_km_metal_state {
    uint32_t done;
    uint32_t iterations;
    uint32_t failed;
    float delta;
    uint32_t repairs;
} sixel_km_metal_state_t;

/* The primary Lloyd kernels consume weighted float coordinates at both
 * precisions. Native input, binning, seeding and application own separate
 * FP32 code and buffers. */
SIXEL_INTERNAL_API void
sixel_kmeans_metal_append_lloyd_shader(void *source);

SIXEL_INTERNAL_API void
sixel_kmeans_metal_append_sparse_shader(void *source);

#endif
