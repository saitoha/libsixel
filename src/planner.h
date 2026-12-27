/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#ifndef LIBSIXEL_PLANNER_H
#define LIBSIXEL_PLANNER_H

#include <sixel.h>

#include "palette-plan.h"

struct sixel_encoder;

typedef enum sixel_dither_encode_mode {
    SIXEL_DITHER_ENCODE_SERIAL = 0,
    SIXEL_DITHER_ENCODE_PIPELINE,
    SIXEL_DITHER_ENCODE_STAGED
} sixel_dither_encode_mode_t;

/* Callers resolve CLI/environment precedence before allocating work slots.
 * Presence flags keep an explicit zero overlap distinct from its default. */
typedef struct sixel_dither_encode_request {
    int total_threads;
    int height;
    int ncolors;
    int method_for_diffuse;
    int diffuse_on_gpu;                 /* diffusion runs on its GPU form */
    int gpu_encode_only;
    int prefer_staged;
    int lazy;                          /* no default dither fan-out */
    unsigned int threads_max;           /* threading-policy dither=N */
    int threads_max_set;
    unsigned int encode_threads_max;    /* threading-policy encode=N */
    int encode_threads_max_set;
    unsigned int band_height;
    int band_height_set;
    unsigned int overlap;
    int overlap_set;
} sixel_dither_encode_request_t;

/* D and E overlap only in PIPELINE mode. In STAGED mode each phase owns
 * its complete reservation after all workers from the previous phase join. */
typedef struct sixel_dither_encode_allocation {
    sixel_dither_encode_mode_t mode;
    int dither_threads;
    int encode_threads;
    int band_height;
    int overlap;
} sixel_dither_encode_allocation_t;

SIXEL_INTERNAL_API void
sixel_dither_encode_allocate(sixel_dither_encode_request_t const *request,
                              sixel_dither_encode_allocation_t *allocation);

SIXEL_INTERNAL_API int
sixel_dither_encode_default_staged(int total_threads, int method_for_diffuse);

typedef enum sixel_planner_node_kind {
    SIXEL_PLANNER_NODE_LOAD = 0,
    SIXEL_PLANNER_NODE_PALETTE,
    SIXEL_PLANNER_NODE_FHEDT,
    SIXEL_PLANNER_NODE_VPTREE,
    SIXEL_PLANNER_NODE_EYTZINGER,
    SIXEL_PLANNER_NODE_CLIP,
    SIXEL_PLANNER_NODE_COLORSPACE_PRE,
    SIXEL_PLANNER_NODE_SCALE,
    SIXEL_PLANNER_NODE_COLORSPACE_POST,
    SIXEL_PLANNER_NODE_JOIN,
    SIXEL_PLANNER_NODE_GRADIENT_MAP,
    SIXEL_PLANNER_NODE_DITHER,
    SIXEL_PLANNER_NODE_ENCODE,
    SIXEL_PLANNER_NODE_GAMUT,
    SIXEL_PLANNER_NODE_METAL_RESIDENT_PALETTE,
} sixel_planner_node_kind_t;

typedef struct sixel_planner_node {
    sixel_planner_node_kind_t kind;
    char const *label;
} sixel_planner_node_t;

typedef struct sixel_planner_edge {
    int from;
    int to;
    int pipeline;
} sixel_planner_edge_t;

#define SIXEL_PLANNER_DAG_NODE_MAX 16
#define SIXEL_PLANNER_DAG_EDGE_MAX 32

typedef enum sixel_planner_palette_route {
    SIXEL_PLANNER_PALETTE_STAGED = 0,
    SIXEL_PLANNER_PALETTE_METAL_INDEXED,
    SIXEL_PLANNER_PALETTE_METAL_BODY,
    SIXEL_PLANNER_PALETTE_METAL_HECKBERT_FLOAT32,
    SIXEL_PLANNER_PALETTE_METAL_KMEANS_FLOAT32,
    SIXEL_PLANNER_PALETTE_METAL_BODY_FLOAT32
} sixel_planner_palette_route_t;

typedef struct sixel_encoding_planner {
    int total_threads;
    int palette_latest;    /* session uses completed-palette selection */
    int prepare_threads;   /* total, capped by threading prepare_workers */
    int main_threads;
    int palette_threads;
    int emit_threads;      /* live latest M, zero for the frame schedule */
    int next_prepare_threads; /* live latest Q at emit allocation */
    int allow_palette_async;
    int clip_active;
    int scale_active;
    int colorspace_active;
    int heavy_ops;
    int working_pixelformat;
    int scale_pixelformat;
    int scale_input_pixelformat;
    int working_colorspace_effective;
    int colorspace_before_scale;
    int colorspace_after_scale;
    int resize_precision_mode;
    int pipeline_active;
    int pipeline_staged;
    int pipeline_band_height;
    int pipeline_overlap;
    int pipeline_queue_depth;
    int pipeline_dither_threads;
    int pipeline_encode_threads;
    int pipeline_bands;
    int pipeline_pin_threads;
    int loader_multiframe_known;
    int loader_multiframe;
    int loader_pipeline_active;

    sixel_planner_palette_route_t palette_route;
    int dag_node_count;
    int dag_edge_count;
    sixel_planner_node_t dag_nodes[SIXEL_PLANNER_DAG_NODE_MAX];
    sixel_planner_edge_t dag_edges[SIXEL_PLANNER_DAG_EDGE_MAX];
} sixel_encoding_planner_t;

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
int
sixel_encoding_planner_resident_float32_eligible(
    sixel_encoding_planner_t const *planner,
    struct sixel_encoder const *encoder);

SIXEL_INTERNAL_API int
sixel_encoding_planner_resident_kmeans_point(int lookup, int diffuse);

int
sixel_encoding_planner_resident_body_eligible(
    struct sixel_encoder const *encoder,
    sixel_frame_t *frame, size_t pixels, int multiframe, int delay);
#endif

#if defined(HAVE_METAL)
sixel_planner_palette_route_t
sixel_encoding_planner_select_metal_palette(sixel_encoding_planner_t *planner,
    struct sixel_encoder const *encoder, sixel_frame_t *frame,
    size_t pixels, int multiframe, int delay, int allow_body,
    void **metal_input);

int
sixel_encoding_planner_select_metal_float32_palette(
    sixel_encoding_planner_t *planner, struct sixel_encoder const *encoder);

void
sixel_encoding_planner_record_metal_palette(sixel_encoding_planner_t *planner,
    sixel_planner_palette_route_t route);
#endif

SIXEL_INTERNAL_API void
sixel_encoding_planner_init(sixel_encoding_planner_t *planner);
void sixel_encoding_planner_reset_for_frame(
    sixel_encoding_planner_t *planner);
SIXEL_INTERNAL_API void
sixel_encoding_planner_analyze(sixel_encoding_planner_t *planner,
                               struct sixel_encoder *encoder,
                               sixel_frame_t *frame);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_encoding_planner_schedule(
    sixel_encoding_planner_t *planner,
    struct sixel_encoder *encoder,
    sixel_frame_t *frame,
    sixel_palette_sampling_policy_t sampling_policy);
void sixel_encoding_planner_plan(sixel_encoding_planner_t *planner,
                                 struct sixel_encoder *encoder,
                                 sixel_frame_t *frame);
/* Refresh only application geometry under the live emission lease. Keep
 * the analyzed source transforms and session N/W diagnostics intact. */
SIXEL_INTERNAL_API void
sixel_encoding_planner_plan_emit(sixel_encoding_planner_t *planner,
    struct sixel_encoder *encoder, sixel_frame_t *frame);
void sixel_encoding_planner_dump(sixel_encoding_planner_t *planner,
                                 struct sixel_encoder *encoder,
                                 sixel_frame_t *frame,
                                 int palette_ready);
SIXEL_INTERNAL_API void
sixel_encoding_planner_replan(sixel_encoding_planner_t *planner,
                                   struct sixel_encoder *encoder,
                                   sixel_frame_t *frame,
                                   int palette_ready);
int sixel_encoding_palette_job_ready(struct sixel_encoder *encoder,
                                     sixel_encoding_planner_t *planner,
                                     sixel_frame_t *frame);
int sixel_encoding_palette_job_eligible(struct sixel_encoder *encoder,
                                        sixel_frame_t *frame);
void sixel_encoding_planner_set_loader_metadata(
    sixel_encoding_planner_t *planner,
    int multiframe_known,
    int multiframe);
int sixel_encoding_planner_update_loader_handoff(
    sixel_encoding_planner_t *planner,
    struct sixel_encoder *encoder,
    sixel_frame_t *frame);

#endif /* LIBSIXEL_PLANNER_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
