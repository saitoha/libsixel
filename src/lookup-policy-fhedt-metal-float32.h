/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_FHEDT_METAL_FLOAT32_H
#define LIBSIXEL_LOOKUP_POLICY_FHEDT_METAL_FLOAT32_H

#include <6cells.h>

typedef struct sixel_fhedt_feedback_configuration {
    uint32_t planes, dist2, packed_boundary;
    unsigned char seeds[3 * SIXEL_PALETTE_MAX];
    unsigned char z_to_plane[256], plane_to_z[256];
    int16_t next[SIXEL_PALETTE_MAX];
    unsigned char ordered_labels[SIXEL_PALETTE_MAX];
    uint16_t plane_offsets[257];
} sixel_fhedt_feedback_configuration_t;

typedef struct sixel_fhedt_feedback_program {
    sixel_fhedt_feedback_configuration_t configuration;
    sixel_gpu_lookup_rgbf32_build_pass_t passes[7];
} sixel_fhedt_feedback_program_t;

/* @classid lookup/fhedt.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_lookup_policy_fhedt_metal_float32_new(
    sixel_allocator_t *, void **);

void sixel_lookup_policy_fhedt_metal_float32_prepare_async(int, int, int);

size_t sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
    int, int, int);

SIXELSTATUS sixel_lookup_fhedt_metal_float32_feedback(
    float const *, int, int, int, int, sixel_fhedt_feedback_program_t *,
    sixel_gpu_lookup_rgbf32_program_view_t *);

SIXELSTATUS sixel_lookup_fhedt_metal_float32_oklab(
    float const *, unsigned int, uint32_t *,
    sixel_gpu_lookup_rgbf32_program_view_t *);

#endif
