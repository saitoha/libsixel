/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef LIBSIXEL_PALETTE_PLAN_H
#define LIBSIXEL_PALETTE_PLAN_H

#include <sixel.h>

/*
 * Request origin and lifecycle are independent.  In particular, AUTO remains
 * the request origin after a concrete effective value has been selected.
 */
typedef enum sixel_palette_policy_origin {
    SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT = 0,
    SIXEL_PALETTE_POLICY_ORIGIN_AUTO,
    SIXEL_PALETTE_POLICY_ORIGIN_ENVIRONMENT,
    SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT
} sixel_palette_policy_origin_t;

typedef enum sixel_palette_policy_phase {
    SIXEL_PALETTE_POLICY_UNRESOLVED = 0,
    SIXEL_PALETTE_POLICY_RESOLVED,
    SIXEL_PALETTE_POLICY_EXECUTED,
    SIXEL_PALETTE_POLICY_BYPASSED
} sixel_palette_policy_phase_t;

typedef enum sixel_palette_resolution_reason {
    SIXEL_PALETTE_RESOLUTION_NONE = 0,
    SIXEL_PALETTE_RESOLUTION_EXPLICIT,
    SIXEL_PALETTE_RESOLUTION_LEGACY_COMPAT,
    SIXEL_PALETTE_RESOLUTION_INPUT_METADATA,
    SIXEL_PALETTE_RESOLUTION_SAMPLE_METADATA,
    SIXEL_PALETTE_RESOLUTION_QUANTIZER_CAPABILITY,
    SIXEL_PALETTE_RESOLUTION_RESOURCE_PROFILE,
    SIXEL_PALETTE_RESOLUTION_SAMPLING_DEFAULT,
    SIXEL_PALETTE_RESOLUTION_FALLBACK,
    SIXEL_PALETTE_RESOLUTION_NOT_APPLICABLE
} sixel_palette_resolution_reason_t;

/* Sampling semantics are independent of worker admission. */
typedef enum sixel_palette_sampling_policy {
    SIXEL_PALETTE_SAMPLING_AUTO = 0,
    SIXEL_PALETTE_SAMPLING_FULL_FRAME,
    SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID
} sixel_palette_sampling_policy_t;

typedef enum sixel_palette_sampling_source {
    SIXEL_PALETTE_SAMPLING_SOURCE_NONE = 0,
    SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME,
    SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME
} sixel_palette_sampling_source_t;

/* Binning is independent of the quantizer that consumes its point set. */
typedef enum sixel_palette_binning_policy {
    SIXEL_PALETTE_BINNING_AUTO = 0,
    SIXEL_PALETTE_BINNING_NONE,
    SIXEL_PALETTE_BINNING_EXACT,
    SIXEL_PALETTE_BINNING_HARD,
    SIXEL_PALETTE_BINNING_SOFT
} sixel_palette_binning_policy_t;

typedef enum sixel_palette_binning_grid_map {
    SIXEL_PALETTE_BINNING_GRID_NONE = 0,
    SIXEL_PALETTE_BINNING_GRID_UNIFORM,
    /* Preserve K-center's historical half-open [0, 256) hard grid. */
    SIXEL_PALETTE_BINNING_GRID_UNIFORM_256,
    SIXEL_PALETTE_BINNING_GRID_SRGB
} sixel_palette_binning_grid_map_t;

typedef enum sixel_palette_binning_kernel {
    SIXEL_PALETTE_BINNING_KERNEL_NONE = 0,
    SIXEL_PALETTE_BINNING_KERNEL_TRILINEAR
} sixel_palette_binning_kernel_t;

typedef enum sixel_palette_binning_backend {
    SIXEL_PALETTE_BINNING_BACKEND_UNRESOLVED = 0,
    SIXEL_PALETTE_BINNING_BACKEND_DIRECT,
    SIXEL_PALETTE_BINNING_BACKEND_DENSE,
    SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE
} sixel_palette_binning_backend_t;

#define SIXEL_PALETTE_BINNING_MIN_BITS 4u
#define SIXEL_PALETTE_BINNING_MAX_BITS 8u

#define SIXEL_PALETTE_POLICY_VALUE_UNSET (-1)

typedef struct sixel_palette_policy_resolution {
    int requested;
    int effective;
    sixel_palette_policy_origin_t origin;
    sixel_palette_policy_phase_t phase;
    sixel_palette_resolution_reason_t reason;
} sixel_palette_policy_resolution_t;

/*
 * A resolved binning state records semantic choices separately from storage.
 * The entry bound is an allocation upper bound, not an expected occupancy.
 */
typedef struct sixel_palette_binning_state {
    sixel_palette_policy_resolution_t policy;
    unsigned int bits_per_axis;
    sixel_palette_binning_grid_map_t grid_map;
    sixel_palette_binning_kernel_t kernel;
    sixel_palette_binning_backend_t backend;
    size_t source_point_count;
    size_t entry_capacity_bound;
} sixel_palette_binning_state_t;

/*
 * Attempt-local state shared by the dither and palette components.  The
 * palette instance owns a copy while generate() is active, so solver retries
 * cannot publish through thread-local pointers to an encoder stack frame.
 */
/* Resolved per-build Heckbert policy: zero selects median/population, while
 * public defaults set both flags to one (SSE). Ratios use native color-space
 * units; zero means auto. */
typedef struct sixel_heckbert_options {
    int cut_sse;
    int order_sse;
    double weights[3];
} sixel_heckbert_options_t;

typedef struct sixel_palette_icc_samples {
    struct sixel_color_def const *source;
    struct sixel_color_def const *destination;
    int linearize;
} sixel_palette_icc_samples_t;

typedef struct sixel_palette_build_attempt {
    /* Borrowed from the producing stream for this synchronous build call.
     * The binding keys prevent reuse after a solver changes its population
     * or layout; ownership never moves into the copied attempt state. */
    struct sixel_sample_statistics *statistics;
    void const *statistics_data;
    size_t statistics_length;
    int statistics_pixelformat;
    /* Native working frame and the original palette grid, borrowed for
     * the duration of the synchronous quantizer attempt. Keep the layout
     * independent of backend macros: callers pass this record across
     * translation units, including fixtures without config.h. */
    void *metal_heckbert_input;
    struct sixel_filter_sample_grid const *metal_heckbert_grid;
    /* The early worker can submit the compact converted sample stream. */
    int metal_heckbert_samples;

    sixel_palette_binning_state_t binning;
    sixel_heckbert_options_t heckbert;
    int quantize_model;
    unsigned int quantizer_retry_count;
    /* Slots appended by the caller after construction, outside RGB geometry.
     * Zero preserves the ordinary 256-color growth ceiling. */
    unsigned int reserved_colors;
    /* Staged soft bins and native cover read visible RGB FP32 in raster
     * order. The mask covers the entire borrowed construction input. */
    unsigned char const *construction_mask;
    sixel_palette_icc_samples_t const *construction_icc;
    /* Active ICC cover publishes linear sRGB entries in the float RGB
     * carrier. Soft mode borrows the original linear sample population. */
    struct sixel_color_def const *cover_icc;
    struct sixel_color_def const *cover_linear;
    float const *cover_samples;
} sixel_palette_build_attempt_t;

/* Per-frame palette policy state owned by the existing encode DAG context. */
typedef struct sixel_palette_frame_state {
    sixel_palette_policy_resolution_t sampling;
    sixel_palette_sampling_source_t sampling_source;
    sixel_palette_binning_state_t binning;
    sixel_palette_policy_resolution_t quantizer;
    unsigned int quantizer_retry_count;
    /* 6delta keep-key reservation decided by the caller: -1 asks the
     * encoder's retained history, 0 or 1 is fixed for this frame. */
    int delta_alpha_key;
} sixel_palette_frame_state_t;

/*
 * Quantizer capabilities describe the artifact boundary implemented today.
 * A mathematical model may support a richer input in principle, but a flag is
 * set only after the current quantizer entry point can consume that artifact.
 */
typedef struct sixel_palette_quantizer_capabilities {
    int quantize_model;
    int accepts_raw_samples;
    int accepts_weighted_points;
    int accepts_fractional_weights;
    int requires_observed_representatives;
    int accepts_additional_moments;
} sixel_palette_quantizer_capabilities_t;

/* Quantizer family selection stops before model-specific subpolicy choices. */
typedef struct sixel_palette_quantizer_resolver_input {
    int requested;
    sixel_palette_binning_policy_t binning_requested;
} sixel_palette_quantizer_resolver_input_t;

typedef struct sixel_palette_quantizer_selection {
    int effective;
    sixel_palette_resolution_reason_t reason;
    sixel_palette_quantizer_capabilities_t capabilities;
} sixel_palette_quantizer_selection_t;

/* Inputs and immutable result of the sampling-stage resolver. */
typedef struct sixel_palette_sampling_resolver_input {
    sixel_palette_sampling_policy_t requested;
    /*
     * Whether the frame and encoder configuration admit adaptive sampling:
     * a palette-format input, a fixed or reused palette, or a disabled
     * palette job keeps its palette path and must resolve auto to the full
     * frame. This depends on the input, never on the thread budget.
     */
    int adaptive_eligible;
} sixel_palette_sampling_resolver_input_t;

typedef struct sixel_palette_sampling_selection {
    sixel_palette_sampling_policy_t effective;
    sixel_palette_sampling_source_t source;
    sixel_palette_resolution_reason_t reason;
} sixel_palette_sampling_selection_t;

/* Inputs and immutable result of the binning-stage resolver. */
typedef struct sixel_palette_binning_resolver_input {
    sixel_palette_binning_policy_t requested;
    unsigned int bits_per_axis;
    sixel_palette_binning_grid_map_t grid_map;
    sixel_palette_binning_kernel_t kernel;
    sixel_palette_binning_backend_t backend;
    size_t source_point_count;
} sixel_palette_binning_resolver_input_t;

typedef struct sixel_palette_binning_selection {
    sixel_palette_binning_policy_t effective;
    unsigned int bits_per_axis;
    sixel_palette_binning_grid_map_t grid_map;
    sixel_palette_binning_kernel_t kernel;
    sixel_palette_binning_backend_t backend;
    sixel_palette_resolution_reason_t reason;
} sixel_palette_binning_selection_t;

SIXEL_INTERNAL_API void
sixel_palette_policy_resolution_init(
    sixel_palette_policy_resolution_t *resolution,
    int requested,
    sixel_palette_policy_origin_t origin);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_policy_resolve(
    sixel_palette_policy_resolution_t *resolution,
    int effective,
    sixel_palette_resolution_reason_t reason);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_sampling_resolve(
    sixel_palette_frame_state_t *state,
    sixel_palette_sampling_policy_t effective,
    sixel_palette_sampling_source_t source,
    sixel_palette_resolution_reason_t reason);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_sampling_select(
    sixel_palette_sampling_resolver_input_t const *input,
    sixel_palette_sampling_selection_t *selection);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_sampling_resolve_auto(sixel_palette_frame_state_t *state);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_sampling_resolve_fallback(
    sixel_palette_frame_state_t *state);

SIXEL_INTERNAL_API void
sixel_palette_binning_state_init(
    sixel_palette_binning_state_t *state,
    sixel_palette_binning_policy_t requested,
    sixel_palette_policy_origin_t origin);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_binning_entry_bound(
    sixel_palette_binning_policy_t policy,
    unsigned int bits_per_axis,
    sixel_palette_binning_kernel_t kernel,
    size_t source_point_count,
    size_t *entry_capacity_bound);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_binning_resolve(
    sixel_palette_binning_state_t *state,
    sixel_palette_binning_policy_t effective,
    unsigned int bits_per_axis,
    sixel_palette_binning_grid_map_t grid_map,
    sixel_palette_binning_kernel_t kernel,
    sixel_palette_binning_backend_t backend,
    size_t source_point_count,
    sixel_palette_resolution_reason_t reason);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_quantizer_capabilities_get(
    int quantize_model,
    sixel_palette_quantizer_capabilities_t *capabilities);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_quantizer_select(
    sixel_palette_quantizer_resolver_input_t const *input,
    sixel_palette_quantizer_selection_t *selection);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_binning_select(
    sixel_palette_binning_resolver_input_t const *input,
    sixel_palette_quantizer_capabilities_t const *capabilities,
    sixel_palette_binning_selection_t *selection);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_binning_mark_bypassed(
    sixel_palette_binning_state_t *state);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_policy_mark_executed(
    sixel_palette_policy_resolution_t *resolution);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_policy_mark_bypassed(
    sixel_palette_policy_resolution_t *resolution);

SIXEL_INTERNAL_API void
sixel_palette_frame_state_init(sixel_palette_frame_state_t *state);

#endif /* LIBSIXEL_PALETTE_PLAN_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
