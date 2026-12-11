/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_GPU_RETAINED_METAL_FLOAT32_H
#define LIBSIXEL_GPU_RETAINED_METAL_FLOAT32_H
#include <6cells.h>
#include "encoder-body-device.h"

typedef struct sixel_gpu_retained_metal_float32_solution
    sixel_gpu_retained_metal_float32_solution_t;

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_solve(int, int);

SIXEL_INTERNAL_API void
sixel_gpu_retained_metal_float32_solution_free(
    sixel_gpu_retained_metal_float32_solution_t *);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_retained_metal_float32_solve(sixel_dither_t *,
    sixel_frame_interface_t *, sixel_gpu_retained_metal_float32_solution_t **);

/* The apply component supplies its own Metal and scalar queries. This backend
 * owns command submission, retained comparison, and indexed-plane publication. */
typedef struct sixel_gpu_retained_metal_float32_query {
    char const *const *source;
    char const *label;
    void (*exact)(void const *, float const *, unsigned int, unsigned int,
        float *);
    void const *parameters;
    size_t parameters_size;
    float const *noise;
    size_t noise_size;
    unsigned char const *gradient;
    size_t gradient_size;
    float const *weights;
    size_t weights_size;
    void const *context;
    sixel_retained_update_t *retained_update;
    sixel_palette_resident_body_t *body;
    int body_limited, body_independent_bands;
    sixel_gpu_retained_metal_float32_solution_t const *solved_diffusion;
} sixel_gpu_retained_metal_float32_query_t;

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports(int, int);

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_workspace_fhedt(int,
    sixel_lookup_policy_configuration_t const *);

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_workspace(int, int, int);

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_workspace_solve(int, int, int);

SIXEL_INTERNAL_API int
sixel_gpu_retained_metal_float32_supports_diffusion(int, int);

SIXEL_INTERNAL_API void
sixel_gpu_retained_metal_float32_prepare(
    sixel_gpu_retained_metal_float32_query_t const *);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_retained_metal_float32_run(sixel_dither_t *,
    sixel_palette_apply_run_request_t const *, int,
    sixel_gpu_retained_metal_float32_query_t const *);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_retained_metal_float32_run_diffusion(sixel_dither_t *,
    sixel_palette_apply_run_request_t const *,
    sixel_gpu_retained_metal_float32_solution_t const *,
    sixel_retained_update_t *, sixel_palette_resident_body_t *, int, int);

#endif
