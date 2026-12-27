/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2021-2025 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2019 Hayaki Saito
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

/*
 * Palette orchestration layer shared by every quantizer.  The code below keeps
 * the environment readers, reversible palette helpers, and final merge logic in
 * one place so the algorithm-specific sources only need to request services.
 * The diagram summarises the steady-state flow:
 *
 *   load env -> dispatch -> build clusters -> final merge -> publish entries
 *        ^                 (median-cut / k-means)                 |
 *        '--------------------------------------------------------'
 *
 * The shared helpers are grouped by phase to make the interactions discoverable
 * when adjusting palette-heckbert.c or palette-kmeans.c.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdlib.h>
#include <float.h>
#include <math.h>
#include <string.h>

#if HAVE_LIMITS_H
# include <limits.h>
#endif
#if HAVE_STDINT_H
# include <stdint.h>
#endif
#if HAVE_FLOAT_H
# include <float.h>
#endif
#if HAVE_FLOAT_H
# include <errno.h>
#endif
#if HAVE_STDARG_H
# include <stdarg.h>
#endif
#if HAVE_STDIO_H
# include <stdio.h>
#endif

#include "palette-common-cover.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "palette-heckbert.h"
#include "palette-resident.h"
#if defined(HAVE_METAL)
#include "palette-heckbert-metal-float32.h"
#include "gpu-palette.h"
#endif
#include "filter-factory-binning.h"
#include "palette-sample.h"
#include "timer.h"
#include "palette-kcenter.h"
#include "palette-kmeans.h"
#include "palette-kmedoids.h"
#include "palette-private.h"
#include "gamut.h"
#include "target-color.h"
#include "allocator.h"
#include "options.h"
#include "status.h"
#include "compat_stub.h"
#include "timeline-logger.h"
#include "loader-common.h"
#include "cms.h"
#include "colorspace.h"
#include "pixelformat.h"

/*
 * IDL usage in this unit
 *
 * IPalette.ref()
 * IPalette.unref()
 * IPalette.init_entries(request)
 * IPalette.init_entries_float32(request)
 * IPalette.generate(request)
 * IPalette.get_entries(view)
 * IPalette.get_entries_float32(view)
 * IPalette.get_metadata(metadata)
 */

static void
sixel_palette_vtbl_ref(sixel_palette_t *palette);
static void
sixel_palette_vtbl_unref(sixel_palette_t *palette);
static SIXELSTATUS
sixel_palette_vtbl_init_entries(
    sixel_palette_t *palette,
    sixel_palette_entries_request_t const *request);
static SIXELSTATUS
sixel_palette_vtbl_init_entries_float32(
    sixel_palette_t *palette,
    sixel_palette_float32_entries_request_t const *request);
static SIXELSTATUS
sixel_palette_vtbl_generate(
    sixel_palette_t *palette,
    sixel_palette_generate_request_t const *request);
static SIXELSTATUS
sixel_palette_vtbl_get_entries(
    sixel_palette_t const *palette,
    sixel_palette_entries_view_t *view);
static SIXELSTATUS
sixel_palette_vtbl_get_entries_float32(
    sixel_palette_t const *palette,
    sixel_palette_float32_entries_view_t *view);
static SIXELSTATUS
sixel_palette_vtbl_get_metadata(
    sixel_palette_t const *palette,
    sixel_palette_metadata_t *metadata);

static sixel_palette_vtbl_t const g_sixel_palette_vtbl = {
    sixel_palette_vtbl_ref,
    sixel_palette_vtbl_unref,
    sixel_palette_vtbl_init_entries,
    sixel_palette_vtbl_init_entries_float32,
    sixel_palette_vtbl_generate,
    sixel_palette_vtbl_get_entries,
    sixel_palette_vtbl_get_entries_float32,
    sixel_palette_vtbl_get_metadata
};

static sixel_atomic_u32_t g_sixel_palette_timeline_job_seq;

SIXEL_INTERNAL_API int
sixel_palette_timeline_next_job_id(void)
{
    unsigned int job_id;

    /*
     * Palette timeline rows share one process-wide id space.  Top-level build
     * spans and nested quantizer phases both allocate from this counter so
     * concurrent palette runs cannot reuse rows.
     */
    job_id = sixel_atomic_fetch_add_u32(&g_sixel_palette_timeline_job_seq, 1u);
    if (job_id > (unsigned int)INT_MAX) {
        return -1;
    }

    return (int)job_id;
}

/*
 * Quantizer engines wrap each palette solver behind a uniform interface so
 * palette.c can switch between the legacy 8bit implementations and future
 * RGBFLOAT32 variants.  The registry remains private to this translation unit;
 * callers simply ask for a model and optionally request float32 support.
 */
typedef SIXELSTATUS (*sixel_palette_quant_dispatch_fn)(
    sixel_palette_t *palette,
    void const *data,
    unsigned int length,
    int pixelformat,
    sixel_allocator_t *allocator,
    sixel_timeline_logger_t *logger,
    int *job_seq,
    char const *engine_name,
    sixel_palette_telemetry_t *telemetry);

/*
 * Dispatch adapters keep the function pointer signatures uniform and avoid
 * undefined behavior from casting between incompatible function types.
 */
static SIXELSTATUS
sixel_palette_build_kmeans_dispatch(sixel_palette_t *palette,
                                    void const *data,
                                    unsigned int length,
                                    int pixelformat,
                                    sixel_allocator_t *allocator,
                                    sixel_timeline_logger_t *logger,
                                    int *job_seq,
                                    char const *engine_name,
                                    sixel_palette_telemetry_t *telemetry)
{
    unsigned char const *bytes;

    bytes = (unsigned char const *)data;
    return sixel_palette_build_kmeans(palette,
                                      bytes,
                                      length,
                                      pixelformat,
                                      allocator,
                                      logger,
                                      job_seq,
                                      engine_name,
                                      telemetry);
}

static SIXELSTATUS
sixel_palette_build_kmeans_float32_dispatch(
    sixel_palette_t *palette,
    void const *data,
    unsigned int length,
    int pixelformat,
    sixel_allocator_t *allocator,
    sixel_timeline_logger_t *logger,
    int *job_seq,
    char const *engine_name,
    sixel_palette_telemetry_t *telemetry)
{
    float const *samples;

    samples = (float const *)data;
    return sixel_palette_build_kmeans_float32(palette,
                                              samples,
                                              length,
                                              pixelformat,
                                              allocator,
                                              logger,
                                              job_seq,
                                              engine_name,
                                              telemetry);
}

static SIXELSTATUS
sixel_palette_build_kcenter_dispatch(sixel_palette_t *palette,
                                     void const *data,
                                     unsigned int length,
                                     int pixelformat,
                                     sixel_allocator_t *allocator,
                                     sixel_timeline_logger_t *logger,
                                     int *job_seq,
                                     char const *engine_name,
                                     sixel_palette_telemetry_t *telemetry)
{
    unsigned char const *bytes;

    bytes = (unsigned char const *)data;
    return sixel_palette_build_kcenter(palette,
                                       bytes,
                                       length,
                                       pixelformat,
                                       allocator,
                                       logger,
                                       job_seq,
                                       engine_name,
                                       telemetry);
}

static SIXELSTATUS
sixel_palette_build_kcenter_float32_dispatch(
    sixel_palette_t *palette,
    void const *data,
    unsigned int length,
    int pixelformat,
    sixel_allocator_t *allocator,
    sixel_timeline_logger_t *logger,
    int *job_seq,
    char const *engine_name,
    sixel_palette_telemetry_t *telemetry)
{
    float const *samples;

    samples = (float const *)data;
    return sixel_palette_build_kcenter_float32(palette,
                                               samples,
                                               length,
                                               pixelformat,
                                               allocator,
                                               logger,
                                               job_seq,
                                               engine_name,
                                               telemetry);
}

static SIXELSTATUS
sixel_palette_build_kmedoids_dispatch(sixel_palette_t *palette,
                                      void const *data,
                                      unsigned int length,
                                      int pixelformat,
                                      sixel_allocator_t *allocator,
                                      sixel_timeline_logger_t *logger,
                                      int *job_seq,
                                      char const *engine_name,
                                      sixel_palette_telemetry_t *telemetry)
{
    unsigned char const *bytes;

    bytes = (unsigned char const *)data;
    return sixel_palette_build_kmedoids(palette,
                                        bytes,
                                        length,
                                        pixelformat,
                                        allocator,
                                        logger,
                                        job_seq,
                                        engine_name,
                                        telemetry);
}

static SIXELSTATUS
sixel_palette_build_kmedoids_float32_dispatch(
    sixel_palette_t *palette,
    void const *data,
    unsigned int length,
    int pixelformat,
    sixel_allocator_t *allocator,
    sixel_timeline_logger_t *logger,
    int *job_seq,
    char const *engine_name,
    sixel_palette_telemetry_t *telemetry)
{
    float const *samples;

    samples = (float const *)data;
    return sixel_palette_build_kmedoids_float32(palette,
                                                samples,
                                                length,
                                                pixelformat,
                                                allocator,
                                                logger,
                                                job_seq,
                                                engine_name,
                                                telemetry);
}

static SIXELSTATUS
sixel_palette_replace_heckbert_native(sixel_palette_t *palette,
    void const *data, unsigned int length, int pixelformat,
    sixel_allocator_t *allocator)
{
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    sixel_palette_storage_t *storage;
    sixel_palette_build_context_t const *context;
    sixel_palette_build_attempt_t const *attempt;
    unsigned int colors, distinct, i;
#if defined(HAVE_METAL)
    void *metal;
    float *entries;
#else
    float entries[3 * SIXEL_PALETTE_MAX];
#endif
    SIXELSTATUS status;

    storage = SIXEL_PALETTE_STORAGE(palette);
    context = SIXEL_PALETTE_CONTEXT(palette);
    attempt = context->attempt;
    /* For sRGB the caller must admit the staged solver even if it has a
     * native input buffer. Delta uses the reference Heckbert palette. */
    if (attempt == NULL ||
            (!attempt->gpu_heckbert_samples &&
             (attempt->metal_heckbert_input == NULL ||
              pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32)) ||
            context->force_palette || context->use_reversible ||
            context->method_for_largest != SIXEL_LARGE_NORM ||
            (context->method_for_rep != SIXEL_REP_AUTO &&
             context->method_for_rep != SIXEL_REP_AVERAGE_COLORS &&
             context->method_for_rep != SIXEL_REP_AVERAGE_PIXELS) ||
            sixel_resolve_final_merge_mode(context->final_merge_mode) !=
                SIXEL_FINAL_MERGE_NONE ||
            !attempt->heckbert.cut_sse || !attempt->heckbert.order_sse ||
            attempt->heckbert.weights[0] != 0.0)
        return SIXEL_FALSE;
#if defined(HAVE_METAL)
    status = sixel_palette_heckbert_metal_native(attempt->metal_heckbert_input,
        data, attempt->metal_heckbert_grid,
        length / (3u * sizeof(float)), pixelformat, storage->requested_colors,
        context->method_for_rep != SIXEL_REP_AVERAGE_PIXELS,
        &metal, &entries, &colors, &distinct);
    if (status != SIXEL_OK) return status;
    status = sixel_palette_set_entries_float32(palette, NULL, 0, 0, allocator);
    if (status == SIXEL_OK)
        status = sixel_palette_resize(palette, colors, 3, allocator);
    if (status != SIXEL_OK) {
        sixel_gpu_metal_release_frame_pixels(metal);
        return status;
    }
    storage->entries_float32 = entries;
    storage->entries_float32_size = colors * 3u * sizeof(float);
    storage->metal_entries_float32 = metal;
#else
    /* The compact stream includes any solid anchors appended by sampling.
     * Only the final palette crosses the fence for staged application. */
    status = sixel_palette_heckbert_vulkan_native(data,
        length / (3u * sizeof(float)), pixelformat, storage->requested_colors,
        context->method_for_rep != SIXEL_REP_AVERAGE_PIXELS,
        entries, &colors, &distinct);
    if (status != SIXEL_OK) return status;
    status = sixel_palette_resize(palette, colors, 3, allocator);
    if (status == SIXEL_OK)
        status = sixel_palette_set_entries_float32(palette, entries, colors,
            3 * sizeof(float), allocator);
    if (status != SIXEL_OK) return status;
#endif
    storage->float_depth = 3 * sizeof(float);
    storage->original_colors = distinct;
    for (i = 0; i < colors * 3u; ++i)
        storage->entries[i] = sixel_pixelformat_float_channel_to_byte(
            pixelformat, (int)(i % 3u), entries[i]);
    return SIXEL_OK;
#else
    (void)palette;
    (void)data;
    (void)length;
    (void)pixelformat;
    (void)allocator;
    return SIXEL_FALSE;
#endif
}

static SIXELSTATUS
sixel_palette_build_heckbert_dispatch(sixel_palette_t *palette,
                                      void const *data,
                                      unsigned int length,
                                      int pixelformat,
                                      sixel_allocator_t *allocator,
                                      sixel_timeline_logger_t *logger,
                                      int *job_seq,
                                      char const *engine_name,
                                      sixel_palette_telemetry_t *telemetry)
{
    sixel_heckbert_binning_request_t request;
    sixel_heckbert_histogram_t histogram = {0};
    sixel_palette_build_context_t const *context;
    sixel_allocator_t *work_allocator;
    int pixel_stride;
    unsigned int bytes_per_channel;
    double histogram_start, histogram_ms;
    SIXELSTATUS status;

    work_allocator = allocator != NULL ? allocator
        : SIXEL_PALETTE_STORAGE(palette)->allocator;
    if (work_allocator == NULL)
        return SIXEL_BAD_ARGUMENT;
    pixel_stride = sixel_helper_compute_depth(pixelformat);
    bytes_per_channel = SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat)
        ? (unsigned int)sizeof(float) : 1u;
    if (pixel_stride <= 0) {
        sixel_helper_set_additional_message(
            "sixel_palette_build_heckbert: invalid pixel format depth.");
        return SIXEL_BAD_ARGUMENT;
    }
    if ((unsigned int)pixel_stride % bytes_per_channel != 0u) {
        sixel_helper_set_additional_message(
            "sixel_palette_build_heckbert: unsupported pixel stride.");
        return SIXEL_BAD_ARGUMENT;
    }

    context = SIXEL_PALETTE_CONTEXT(palette);
    if (SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat)) {
        status = sixel_palette_replace_heckbert_native(palette, data, length,
            pixelformat, work_allocator);
        if (status != SIXEL_FALSE) return status;
    }
    request.data = data;
    request.length = length;
    request.pixel_stride = (unsigned int)pixel_stride;
    request.depth = request.pixel_stride / bytes_per_channel;
    request.pixelformat = pixelformat;
    request.reversible = context->use_reversible;
    request.lut_policy = context->lut_policy;
    request.requested_colors = SIXEL_PALETTE_STORAGE(palette)->requested_colors;
    request.statistics = sixel_palette_sample_statistics_for(
        context->attempt, data, length, pixelformat);
    histogram_start = telemetry != NULL ? sixel_timer_now() : 0.0;
    status = sixel_filter_run_heckbert_binning(&request, &histogram,
                                              work_allocator, logger);
    histogram_ms = telemetry != NULL
        ? (sixel_timer_now() - histogram_start) * 1000.0 : 0.0;
    if (status == SIXEL_OK) {
        status = sixel_palette_build_heckbert(palette, &histogram,
            request.depth, pixelformat, work_allocator, logger, job_seq,
            engine_name, telemetry);
        if (telemetry != NULL)
            telemetry->init_ms += histogram_ms;
    }
    sixel_allocator_free(work_allocator, histogram.table);
    return status;
}

typedef struct sixel_palette_quant_engine {
    char const *name;
    int quantize_model;
    int requires_float32;
    sixel_palette_quant_dispatch_fn build_fn;
} sixel_palette_quant_engine_t;

static sixel_palette_quant_engine_t const sixel_palette_quant_engines[] = {
    {
        "kmeans-float32",
        SIXEL_QUANTIZE_MODEL_KMEANS,
        1,
        sixel_palette_build_kmeans_float32_dispatch,
    },
    {
        "kmeans-legacy",
        SIXEL_QUANTIZE_MODEL_KMEANS,
        0,
        sixel_palette_build_kmeans_dispatch,
    },
    {
        "heckbert-float32",
        SIXEL_QUANTIZE_MODEL_MEDIANCUT,
        1,
        sixel_palette_build_heckbert_dispatch,
    },
    {
        "kmedoids-float32",
        SIXEL_QUANTIZE_MODEL_KMEDOIDS,
        1,
        sixel_palette_build_kmedoids_float32_dispatch,
    },
    {
        "kmedoids-legacy",
        SIXEL_QUANTIZE_MODEL_KMEDOIDS,
        0,
        sixel_palette_build_kmedoids_dispatch,
    },
    {
        "kcenter-float32",
        SIXEL_QUANTIZE_MODEL_KCENTER,
        1,
        sixel_palette_build_kcenter_float32_dispatch,
    },
    {
        "kcenter-legacy",
        SIXEL_QUANTIZE_MODEL_KCENTER,
        0,
        sixel_palette_build_kcenter_dispatch,
    },
    {
        "heckbert-legacy",
        SIXEL_QUANTIZE_MODEL_MEDIANCUT,
        0,
        sixel_palette_build_heckbert_dispatch,
    },
};

static size_t
sixel_palette_quant_engine_total(void)
{
    size_t total;

    total = sizeof(sixel_palette_quant_engines)
          / sizeof(sixel_palette_quant_engines[0]);
    return total;
}

static char const *
sixel_palette_merge_mode_name(int merge_mode)
{
    switch (merge_mode) {
    case SIXEL_FINAL_MERGE_WARD:
        return "ward";
    case SIXEL_FINAL_MERGE_AUTO:
        return "auto";
    case SIXEL_FINAL_MERGE_NONE:
    default:
        return "none";
    }
}

static void
sixel_palette_format_quant_message(
    char *buffer,
    size_t size,
    sixel_palette_quant_engine_t const *engine,
    sixel_palette_telemetry_t const *telemetry)
{
    char merge_desc[64];
    double init_ms;
    double iterate_ms;
    double merge_ms;
    double export_ms;
    unsigned int iterate_count;
    unsigned int merge_iterate_count;
    char const *merge_name;
    int merge_mode;

    if (buffer == NULL) {
        return;
    }

    init_ms = 0.0;
    iterate_ms = 0.0;
    merge_ms = 0.0;
    export_ms = 0.0;
    iterate_count = 0u;
    merge_iterate_count = 0u;
    merge_name = "none";
    merge_mode = SIXEL_FINAL_MERGE_NONE;
    if (telemetry != NULL) {
        init_ms = telemetry->init_ms;
        iterate_ms = telemetry->iterate_ms;
        merge_ms = telemetry->merge_ms;
        export_ms = telemetry->export_ms;
        iterate_count = telemetry->iterate_count;
        merge_iterate_count = telemetry->merge_iterate_count;
        merge_mode = telemetry->merge_mode;
    }
    merge_name = sixel_palette_merge_mode_name(merge_mode);
    if (merge_ms > 0.0 || merge_iterate_count > 0u
        || merge_mode != SIXEL_FINAL_MERGE_NONE) {
        (void)sixel_compat_snprintf(merge_desc,
                                    sizeof(merge_desc),
                                    "%s:%u/%.3fms",
                                    merge_name,
                                    merge_iterate_count,
                                    merge_ms);
    } else {
        (void)sixel_compat_snprintf(merge_desc,
                                    sizeof(merge_desc),
                                    "%s",
                                    merge_name);
    }

    (void)sixel_compat_snprintf(buffer,
                                size,
                                "engine=%s init=%.3fms iter=%u/%.3fms "
                                "merge=%s export=%.3fms",
                                engine != NULL ? engine->name : "",
                                init_ms,
                                iterate_count,
                                iterate_ms,
                                merge_desc,
                                export_ms);
}

/* Locate a quantizer engine that satisfies the model/format requirements. */
static sixel_palette_quant_engine_t const *
sixel_palette_quant_engine_lookup(int quantize_model,
                                  int needs_float32)
{
    sixel_palette_quant_engine_t const *engine;
    size_t index;
    size_t total;

    engine = NULL;
    total = sixel_palette_quant_engine_total();
    for (index = 0u; index < total; ++index) {
        engine = &sixel_palette_quant_engines[index];
        if (engine->quantize_model != quantize_model) {
            continue;
        }
        if (needs_float32 && !engine->requires_float32) {
            continue;
        }
        if (!needs_float32 && engine->requires_float32) {
            continue;
        }
        return engine;
    }

    return NULL;
}

static SIXELSTATUS
sixel_palette_quant_engine_run(sixel_palette_quant_engine_t const *engine,
                               sixel_palette_t *palette,
                               void const *data,
                               unsigned int length,
                               int pixelformat,
                               sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    sixel_timeline_logger_t *logger;
    char const *forced_failure;
    char const *post_build_failure;
    sixel_palette_telemetry_t telemetry;
    /*
     * Quantizer internals still accept an int pointer as the timeline logging
     * enable flag, but concrete ids now come from the shared atomic allocator.
     */
    int child_job_seq;
    int job_id;
    char span_message[192];

    status = SIXEL_LOGIC_ERROR;
    forced_failure = NULL;
    post_build_failure = NULL;
    if (engine == NULL || engine->build_fn == NULL) {
        return status;
    }
    forced_failure = sixel_test_environment_palette_quantizer_failure();
    if (forced_failure != NULL &&
            (strcmp(forced_failure, engine->name) == 0 ||
             (strcmp(forced_failure, "kmeans") == 0 &&
              engine->quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS))) {
        return SIXEL_RUNTIME_ERROR;
    }

    logger = NULL;
    (void)sixel_timeline_logger_prepare_env(allocator, &logger);
    job_id = sixel_palette_timeline_next_job_id();
    child_job_seq = 0;
    memset(&telemetry, 0, sizeof(telemetry));
    span_message[0] = '\0';

    sixel_timeline_logger_logf(logger,
                      "palette",
                      "palette/build",
                      "start",
                      job_id);

    status = engine->build_fn(palette,
                              data,
                              length,
                              pixelformat,
                              allocator,
                              logger,
                              &child_job_seq,
                              engine->name,
                              &telemetry);

    post_build_failure =
        sixel_test_environment_palette_quantizer_post_build_failure();
    if (SIXEL_SUCCEEDED(status) && post_build_failure != NULL &&
            strcmp(post_build_failure, engine->name) == 0) {
        status = SIXEL_RUNTIME_ERROR;
    }

    sixel_palette_format_quant_message(span_message,
                                       sizeof(span_message),
                                       engine,
                                       &telemetry);

    sixel_timeline_logger_logf(logger,
                      "palette",
                      "palette/build",
                      "finish",
                      job_id);

    sixel_timeline_logger_unref(logger);

    return status;
}

/* Solvers choose arithmetic from the actual input type. A float failure
 * must not retry byte storage, even without the native output cache.
 * Explicit snap still runs inside the builder. */
static SIXELSTATUS
sixel_palette_apply_typed_engine(sixel_palette_t *palette,
                                 int quantize_model,
                                 void const *data,
                                 unsigned int length,
                                 int pixelformat,
                                 sixel_allocator_t *allocator)
{
    sixel_palette_quant_engine_t const *engine;

    if (quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS &&
            SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat)) {
        /* Byte lookup caches cannot represent the Lloyd float coordinates. */
        SIXEL_PALETTE_CONTEXT(palette)->lut_policy = SIXEL_LUT_POLICY_NONE;
    }
    engine = sixel_palette_quant_engine_lookup(quantize_model,
        SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat));
    if (engine == NULL) {
        return SIXEL_LOGIC_ERROR;
    }
    return sixel_palette_quant_engine_run(engine, palette, data, length,
        pixelformat, allocator);
}

/* Palette orchestration delegates algorithm specifics to dedicated modules. */

/*
 * Resize the palette entry buffer.
 *
 * The helper keeps the allocation logic in a single place so both k-means and
 * median-cut paths can rely on the same growth strategy.  When the caller
 * requests a size of zero the buffer is released entirely.
 */
static SIXELSTATUS
sixel_palette_resize_entries(sixel_palette_t *palette,
                             unsigned int colors,
                             unsigned int depth,
                             sixel_allocator_t *allocator);

static SIXELSTATUS
sixel_palette_resize_entries_float32(sixel_palette_t *palette,
                                     unsigned int colors,
                                     unsigned int depth,
                                     sixel_allocator_t *allocator);

static void
sixel_palette_release_float32(sixel_palette_storage_t *storage,
    sixel_allocator_t *allocator)
{
#if defined(HAVE_METAL)
    if (storage->metal_entries_float32 != NULL) {
        sixel_gpu_metal_release_frame_pixels(storage->metal_entries_float32);
        storage->metal_entries_float32 = NULL;
    } else
#endif
    if (storage->entries_float32 != NULL)
        sixel_allocator_free(allocator, storage->entries_float32);
    storage->entries_float32 = NULL;
    storage->entries_float32_size = 0u;
}

SIXEL_INTERNAL_API void *
sixel_palette_metal_float32(sixel_palette_t const *palette,
    float const *entries)
{
#if defined(HAVE_METAL)
    sixel_palette_storage_t const *storage;

    if (palette != NULL && palette->vtbl == &g_sixel_palette_vtbl) {
        storage = SIXEL_PALETTE_STORAGE_CONST(palette);
        if (storage->entries_float32 == entries)
            return sixel_gpu_metal_frame_input(storage->metal_entries_float32);
    }
#else
    (void)palette;
    (void)entries;
#endif
    return NULL;
}

/* Invalidating working entries also invalidates their output interpretation.
 * Workers only borrow a completed cache; preparation and disposal are owned
 * by the palette's caller outside the parallel application interval. */
static void
sixel_palette_clear_output(sixel_palette_storage_t *storage)
{
    if (storage->output_icc_source != NULL) {
        sixel_allocator_free(storage->allocator, storage->output_icc_source);
        storage->output_icc_source = NULL;
    }
    sixel_cdef_free(storage->output_transform.srgb);
    sixel_cdef_free(storage->output_transform.device);
    storage->output_transform.srgb = NULL;
    storage->output_transform.device = NULL;
    storage->output_transform.builtin_space = SIXEL_COLORSPACE_SRGB;
    storage->output_rgb101_count = 0u;
    storage->output_hls_ready = 0;
    storage->output_native_rgb_space = 0;
}

static void
sixel_palette_dispose(sixel_palette_storage_t *storage)
{
    sixel_allocator_t *allocator;

    if (storage == NULL) {
        return;
    }

    allocator = storage->allocator;
    sixel_palette_clear_output(storage);
    if (storage->entries != NULL) {
        sixel_allocator_free(allocator, storage->entries);
        storage->entries = NULL;
    }
    sixel_palette_release_float32(storage, allocator);
}

static void
sixel_palette_vtbl_ref(sixel_palette_t *palette)
{
    sixel_palette_storage_t *storage;

    storage = NULL;
    if (palette != NULL) {
        storage = SIXEL_PALETTE_STORAGE(palette);
        (void)sixel_atomic_fetch_add_u32(&storage->ref, 1u);
    }
}

static void
sixel_palette_vtbl_unref(sixel_palette_t *palette)
{
    sixel_palette_storage_t *storage;
    sixel_allocator_t *allocator;
    unsigned int previous;

    storage = NULL;
    allocator = NULL;
    previous = 0u;
    if (palette == NULL) {
        return;
    }

    storage = SIXEL_PALETTE_STORAGE(palette);
    previous = sixel_atomic_fetch_sub_u32(&storage->ref, 1u);
    if (previous == 1u) {
        allocator = storage->allocator;
        sixel_palette_dispose(storage);
        storage->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, storage);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_palette_vtbl_init_entries(
    sixel_palette_t *palette,
    sixel_palette_entries_request_t const *request)
{
    if (request == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    return sixel_palette_set_entries(palette,
                                     request->entries,
                                     request->colors,
                                     request->depth,
                                     NULL);
}

static SIXELSTATUS
sixel_palette_vtbl_init_entries_float32(
    sixel_palette_t *palette,
    sixel_palette_float32_entries_request_t const *request)
{
    if (request == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    return sixel_palette_set_entries_float32(palette,
                                             request->entries,
                                             request->colors,
                                             request->depth,
                                             NULL);
}

static SIXELSTATUS
sixel_palette_vtbl_get_entries(
    sixel_palette_t const *palette,
    sixel_palette_entries_view_t *view)
{
    sixel_palette_storage_t const *storage;

    storage = NULL;
    if (palette == NULL || view == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    view->entries = storage->entries;
    view->entries_size = storage->entries_size;
    view->entry_count = storage->entry_count;
    view->depth = storage->depth;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_palette_vtbl_get_entries_float32(
    sixel_palette_t const *palette,
    sixel_palette_float32_entries_view_t *view)
{
    sixel_palette_storage_t const *storage;

    storage = NULL;
    if (palette == NULL || view == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    view->entries = storage->entries_float32;
    view->entries_size = storage->entries_float32_size;
    view->entry_count = storage->entry_count;
    view->depth = storage->float_depth;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_palette_vtbl_get_metadata(
    sixel_palette_t const *palette,
    sixel_palette_metadata_t *metadata)
{
    sixel_palette_storage_t const *storage;

    storage = NULL;
    if (palette == NULL || metadata == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    metadata->entry_count = storage->entry_count;
    metadata->requested_colors = storage->requested_colors;
    metadata->original_colors = storage->original_colors;
    metadata->depth = storage->depth;
    metadata->float_depth = storage->float_depth;
    return SIXEL_OK;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_factory_new(sixel_allocator_t *allocator, void **object)
{
    sixel_palette_storage_t *storage;

    storage = NULL;
    if (allocator == NULL || object == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *object = NULL;

    storage = (sixel_palette_storage_t *)
        sixel_allocator_malloc(allocator, sizeof(*storage));
    if (storage == NULL) {
        sixel_helper_set_additional_message(
            "sixel_palette_factory_new: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    storage->palette_interface.vtbl = &g_sixel_palette_vtbl;
    storage->ref = 1u;
    storage->allocator = allocator;
    storage->entries = NULL;
    storage->entries_size = 0u;
    storage->entries_float32 = NULL;
    storage->entries_float32_size = 0u;
    storage->metal_entries_float32 = NULL;
    storage->entry_count = 0u;
    storage->requested_colors = 0u;
    storage->original_colors = 0u;
    storage->depth = 0;
    storage->float_depth = 0;
    memset(&storage->build_attempt, 0, sizeof(storage->build_attempt));
    storage->build_attempt_active = 0;
    storage->build_context = NULL;
    storage->output_transform.srgb = NULL;
    storage->output_transform.device = NULL;
    storage->output_transform.builtin_space = SIXEL_COLORSPACE_SRGB;
    storage->output_rgb101_count = 0u;
    storage->output_hls_ready = 0;
    storage->output_native_rgb_space = 0;
    storage->output_icc_source = NULL;
    sixel_allocator_ref(allocator);

    *object = &storage->palette_interface;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_build_attempt_begin(
    sixel_palette_t *palette,
    sixel_palette_build_attempt_t const *attempt)
{
    sixel_palette_storage_t *storage;

    storage = NULL;
    if (palette == NULL || attempt == NULL ||
            attempt->reserved_colors >= SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->build_context != NULL ||
            storage->build_attempt_active != 0) {
        return SIXEL_LOGIC_ERROR;
    }
    storage->build_attempt = *attempt;
    storage->build_attempt_active = 1;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_build_attempt_finish(
    sixel_palette_t *palette,
    sixel_palette_build_attempt_t *attempt)
{
    sixel_palette_storage_t *storage;

    storage = NULL;
    if (palette == NULL || attempt == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->build_context != NULL ||
            storage->build_attempt_active == 0) {
        return SIXEL_LOGIC_ERROR;
    }
    *attempt = storage->build_attempt;
    memset(&storage->build_attempt, 0, sizeof(storage->build_attempt));
    storage->build_attempt_active = 0;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_palette_resize_entries(sixel_palette_t *palette,
                             unsigned int colors,
                             unsigned int depth,
                             sixel_allocator_t *allocator)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_palette_storage_t *storage;
    size_t required;
    size_t old_size;
    unsigned char *resized;

    storage = NULL;
    if (palette == NULL || allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);

    if (colors == 0u || depth == 0u) {
        if (storage->entries != NULL) {
            sixel_allocator_free(allocator, storage->entries);
            storage->entries = NULL;
        }
        storage->entries_size = 0u;
        return SIXEL_OK;
    }

    if ((size_t)colors > SIZE_MAX / depth) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    required = (size_t)colors * (size_t)depth;
    if (storage->entries != NULL && storage->entries_size >= required) {
        return SIXEL_OK;
    }

    old_size = storage->entries_size;
    if (storage->entries == NULL) {
        resized = (unsigned char *)sixel_allocator_malloc(allocator, required);
    } else {
        resized = (unsigned char *)sixel_allocator_realloc(allocator,
                                                           storage->entries,
                                                           required);
    }
    if (resized == NULL) {
        sixel_helper_set_additional_message(
            "sixel_palette_resize_entries: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    if (required > old_size) {
        memset(resized + old_size, 0, required - old_size);
    }

    storage->entries = resized;
    storage->entries_size = required;

    status = SIXEL_OK;

    return status;
}

static SIXELSTATUS
sixel_palette_resize_entries_float32(sixel_palette_t *palette,
                                     unsigned int colors,
                                     unsigned int depth,
                                     sixel_allocator_t *allocator)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_palette_storage_t *storage;
    size_t required_bytes;
    size_t old_bytes;
    float *resized;

    storage = NULL;
    if (palette == NULL || allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);

    if (colors == 0u || depth == 0u) {
        sixel_palette_release_float32(storage, allocator);
        return SIXEL_OK;
    }

    if ((size_t)colors > SIZE_MAX / depth) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    required_bytes = (size_t)colors * (size_t)depth;
    if (storage->entries_float32 != NULL
            && storage->entries_float32_size >= required_bytes) {
        return SIXEL_OK;
    }

#if defined(HAVE_METAL)
    if (storage->metal_entries_float32 != NULL) {
        if (storage->entries_float32 == NULL) {
            return SIXEL_LOGIC_ERROR;
        }
        old_bytes = storage->entries_float32_size;
        if (required_bytes <= SIXEL_PALETTE_MAX * 3u * sizeof(float)) {
            memset((unsigned char *)storage->entries_float32 + old_bytes, 0,
                required_bytes - old_bytes);
            storage->entries_float32_size = required_bytes;
            return SIXEL_OK;
        }
        resized = sixel_allocator_calloc(allocator, required_bytes, 1);
        if (resized == NULL) return SIXEL_BAD_ALLOCATION;
        memcpy(resized, storage->entries_float32, old_bytes);
        sixel_palette_release_float32(storage, allocator);
        storage->entries_float32 = resized;
        storage->entries_float32_size = required_bytes;
        return SIXEL_OK;
    }
#endif

    old_bytes = storage->entries_float32_size;
    if (storage->entries_float32 == NULL) {
        resized = (float *)sixel_allocator_malloc(allocator,
                                                  required_bytes);
    } else {
        resized = (float *)sixel_allocator_realloc(allocator,
                                                   storage->entries_float32,
                                                   required_bytes);
    }
    if (resized == NULL) {
        sixel_helper_set_additional_message(
            "sixel_palette_resize_entries_float32: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    if (required_bytes > old_bytes) {
        memset((unsigned char *)resized + old_bytes,
               0,
               required_bytes - old_bytes);
    }

    storage->entries_float32 = resized;
    storage->entries_float32_size = required_bytes;

    status = SIXEL_OK;

    return status;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_resize(sixel_palette_t *palette,
                     unsigned int colors,
                     int depth,
                     sixel_allocator_t *allocator)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_allocator_t *work_allocator;
    sixel_palette_storage_t *storage;

    storage = NULL;
    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);

    if (depth < 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    work_allocator = allocator;
    if (work_allocator == NULL) {
        work_allocator = storage->allocator;
    }
    if (work_allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_palette_resize_entries(palette,
                                          colors,
                                          (unsigned int)depth,
                                          work_allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    storage->entry_count = colors;
    storage->requested_colors = colors;
    storage->depth = depth;
    sixel_palette_clear_output(storage);

    return SIXEL_OK;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_set_entries(sixel_palette_t *palette,
                          unsigned char const *entries,
                          unsigned int colors,
                          int depth,
                          sixel_allocator_t *allocator)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_palette_storage_t *storage;
    size_t payload_size;

    storage = NULL;
    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);

    status = sixel_palette_resize(palette, colors, depth, allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    payload_size = (size_t)colors * (size_t)depth;
    if (entries != NULL && storage->entries != NULL && payload_size > 0u) {
        memcpy(storage->entries, entries, payload_size);
    }

    return SIXEL_OK;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_set_entries_float32(sixel_palette_t *palette,
                                  float const *entries,
                                  unsigned int colors,
                                  int depth,
                                  sixel_allocator_t *allocator)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_allocator_t *work_allocator;
    sixel_palette_storage_t *storage;
    size_t payload_size;

    storage = NULL;
    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);

    if (depth < 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    work_allocator = allocator;
    if (work_allocator == NULL) {
        work_allocator = storage->allocator;
    }
    if (work_allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (colors == 0u || depth == 0 || entries == NULL) {
        sixel_palette_clear_output(storage);
        sixel_palette_release_float32(storage, work_allocator);
        storage->float_depth = 0;
        return SIXEL_OK;
    }

    status = sixel_palette_resize_entries_float32(palette,
                                                  colors,
                                                  (unsigned int)depth,
                                                  work_allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    payload_size = (size_t)colors * (size_t)depth;
    if (payload_size > 0u && storage->entries_float32 != NULL) {
        memcpy(storage->entries_float32, entries, payload_size);
    }
    storage->entries_float32_size = payload_size;
    storage->float_depth = depth;
    sixel_palette_clear_output(storage);

    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_read_icc_sample(float *pixels, float const *source,
    sixel_palette_icc_samples_t const *icc,
    sixel_palette_icc_sample_cache_t *cache)
{
    double input[3];
    double output[3];
    float linear[3];
    SIXELSTATUS status;
    int c;

    if (!cache->valid ||
            memcmp(cache->input, source, sizeof(cache->input)) != 0) {
        if (icc->linearize) {
            /* Match the FP32 store in the CPU frame conversion. */
            status = sixel_color_linearize_rgbf32(linear, source, 1u);
            if (SIXEL_FAILED(status))
                return status;
        }
        for (c = 0; c < 3; ++c)
            input[c] = icc->linearize ? linear[c] : source[c];
        if (!sixel_cdef_convert_intermediate(icc->source, icc->destination,
                                             input, output)) {
            return SIXEL_BAD_INPUT;
        }
        for (c = 0; c < 3; ++c) {
            if (fabs(output[c]) > FLT_MAX)
                return SIXEL_BAD_INPUT;
        }
        memcpy(cache->input, source, sizeof(cache->input));
        for (c = 0; c < 3; ++c)
            cache->output[c] = (float)output[c];
        cache->valid = 1;
    }
    memcpy(pixels, cache->output, sizeof(cache->output));
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_read_icc_rgbf32(float *pixels, float const *source, size_t count,
    sixel_palette_icc_samples_t const *icc)
{
    sixel_palette_icc_sample_cache_t cache;
    SIXELSTATUS status;
    size_t i;

    cache.valid = 0;
    for (i = 0; i < count; ++i, pixels += 3, source += 3) {
        status = sixel_palette_read_icc_sample(pixels, source, icc, &cache);
        if (SIXEL_FAILED(status))
            return status;
    }
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_convert_icc_rgbf32(float *pixels, size_t count,
    sixel_color_def_t const *source, sixel_color_def_t const *destination)
{
    sixel_palette_icc_samples_t icc;

    icc.source = source;
    icc.destination = destination;
    icc.linearize = 0;
    return sixel_palette_read_icc_rgbf32(pixels, pixels, count, &icc);
}

/* Publish cover in both palette views only after the native repair and
 * all required allocations have succeeded. The float view is authoritative. */
static SIXELSTATUS
sixel_palette_repair_native(sixel_palette_t *palette,
                            sixel_palette_generate_request_t const *request,
                            sixel_palette_build_attempt_t const *attempt,
                            unsigned int *ncolors,
                            unsigned int capacity,
                            sixel_allocator_t *work_allocator)
{
    sixel_palette_storage_t *storage;
    SIXELSTATUS status;
    float repaired[SIXEL_PALETTE_MAX * 3];
    float const *samples;
    unsigned int repaired_count;
    unsigned int index;
    unsigned int channel;

    if (sixel_palette_cover_float_budget(sixel_palette_cover_policy(),
            *ncolors) == 0) {
        return SIXEL_OK;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->entries_float32 == NULL ||
            storage->entries_float32_size < (size_t)*ncolors * 3u *
                sizeof(float)) {
        return SIXEL_BAD_ARGUMENT;
    }
    memcpy(repaired, storage->entries_float32,
        (size_t)*ncolors * 3u * sizeof(float));
    samples = request->data;
    if (attempt != NULL && attempt->cover_icc != NULL) {
        /* The solver uses encoded ICC RGB. Cover operates in sRGB and
         * inserts colors which may be outside that ICC's device gamut. */
        status = sixel_palette_convert_icc_rgbf32(repaired, *ncolors,
            attempt->cover_icc, attempt->cover_linear);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        if (attempt->cover_samples != NULL) {
            samples = attempt->cover_samples;
        }
    }
    repaired_count = *ncolors;
    status = sixel_palette_cover_float(repaired, &repaired_count,
        samples, request->length,
        attempt != NULL ? attempt->construction_mask : NULL,
        attempt != NULL && attempt->construction_icc != NULL &&
            attempt->construction_icc->linearize,
        request->pixelformat, sixel_palette_cover_policy(),
        sixel_palette_cover_mode(),
        sixel_palette_cover_grow_enabled(),
        capacity,
        work_allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (repaired_count == 0u || repaired_count > SIXEL_PALETTE_MAX) {
        return SIXEL_LOGIC_ERROR;
    }
    /* Reserve both views before publishing either. A failed allocation
     * can grow capacity, but cannot leave mismatched palette contents. */
    status = sixel_palette_resize_entries(palette, repaired_count, 3,
        work_allocator);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_palette_resize_entries_float32(palette,
            repaired_count, 3u * sizeof(float), work_allocator);
    }
    if (SIXEL_FAILED(status)) {
        return status;
    }
    memcpy(storage->entries_float32, repaired,
        repaired_count * 3u * sizeof(float));
    for (index = 0; index < repaired_count; ++index) {
        for (channel = 0; channel < 3; ++channel) {
            storage->entries[index * 3u + channel] =
                sixel_pixelformat_float_channel_to_byte(
                    request->pixelformat, (int)channel,
                    repaired[index * 3u + channel]);
        }
    }
    *ncolors = repaired_count;
    return SIXEL_OK;
}

/*
 * sixel_palette_generate builds the palette entries inside the provided
 * sixel_palette_t instance.  The dispatcher consults the quantizer engine
 * registry to select the requested solver. All generators
 * choose arithmetic from the actual input type; a typed float failure is
 * returned without narrowing or trying another solver. True byte requests
 * retain their historical Heckbert fallback where binning permits it.
 *
 * The branches share cache management and policy post-processing helpers.
 * The palette object tracks the generated metadata so the caller can
 * publish it without recomputing.
 */
static SIXELSTATUS
sixel_palette_generate_internal(
    sixel_palette_t *palette,
    sixel_palette_generate_request_t const *request,
    int preserve_extended_rgb)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_palette_storage_t *storage;
    sixel_palette_build_context_t context;
    unsigned int ncolors = 0u;
    unsigned int origcolors = 0u;
    unsigned int depth = 0u;
    int result_depth;
    int effective_quantize_model;
    unsigned int snap_component;
    unsigned int color_capacity;
    sixel_allocator_t *work_allocator;
    sixel_palette_generate_request_t sampled_request;
    sixel_palette_generate_request_t const *original_request;
    float *snap_samples;
    double sample[3];
    unsigned int sample_index;
    unsigned int sample_channel;
    int snap_started;
    SIXELSTATUS snap_status;

    storage = NULL;
    original_request = request;
    snap_samples = NULL;
    snap_started = 0;
    memset(&context, 0, sizeof(context));
    effective_quantize_model = SIXEL_QUANTIZE_MODEL_AUTO;
    if (palette == NULL || request == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    sixel_palette_clear_output(storage);
    if (storage->build_context != NULL) {
        sixel_helper_set_additional_message(
            "sixel_palette_generate: palette build is already active.");
        return SIXEL_LOGIC_ERROR;
    }
    work_allocator = storage->allocator;
    if (work_allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    result_depth = sixel_helper_compute_depth(request->pixelformat);
    if (result_depth <= 0) {
        sixel_helper_set_additional_message(
            "sixel_palette_generate: invalid pixel format depth.");
        return SIXEL_BAD_ARGUMENT;
    }
    depth = (unsigned int)result_depth;
    context.requested_colors = request->requested_colors;
    context.method_for_largest = request->method_for_largest;
    context.method_for_rep = request->method_for_rep;
    context.quality_mode = request->quality_mode;
    context.force_palette = request->force_palette;
    /* Destination-aware stages preserve samples unless SAMPLE is explicit.
     * The common owner keeps final snap separate from solver-local hooks. */
    context.use_reversible = preserve_extended_rgb &&
        !sixel_palette_snap_destination_active() ? 0 : request->use_reversible;
    context.quantize_model = request->quantize_model;
    context.final_merge_mode = request->final_merge_mode;
    context.lut_policy = request->lut_policy;
    context.gpu_policy = request->gpu_policy;
    context.attempt = storage->build_attempt_active != 0
        ? &storage->build_attempt
        : NULL;
    /* Caller-owned slots are absent from every color calculation. This
     * attempt-local capacity also bounds cover growth on the byte path. */
    color_capacity = SIXEL_PALETTE_MAX;
    if (context.attempt != NULL) {
        color_capacity -= context.attempt->reserved_colors;
    }
    storage->requested_colors = request->requested_colors;
    storage->build_context = &context;

    status = sixel_palette_snap_begin(request->pixelformat,
        context.quantize_model, work_allocator,
        context.attempt != NULL && context.attempt->cover_icc != NULL);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    snap_started = 1;
    if (sixel_palette_snap_destination_active() &&
            sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_SAMPLE)) {
        snap_samples = sixel_allocator_malloc(work_allocator, request->length);
        if (snap_samples == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        memcpy(snap_samples, request->data, request->length);
        for (sample_index = 0u;
                sample_index < request->length / (3u * sizeof(float));
                ++sample_index) {
            for (sample_channel = 0u; sample_channel < 3u; ++sample_channel) {
                sample[sample_channel] =
                    snap_samples[sample_index * 3u + sample_channel];
            }
            sixel_palette_snap_triple(sample, 1, request->pixelformat,
                                       SIXEL_PALETTE_SNAP_STAGE_SAMPLE);
            status = sixel_palette_snap_status();
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            for (sample_channel = 0u; sample_channel < 3u; ++sample_channel) {
                snap_samples[sample_index * 3u + sample_channel] =
                    (float)sample[sample_channel];
            }
        }
        sampled_request = *request;
        sampled_request.data = (unsigned char const *)snap_samples;
        request = &sampled_request;
    }
    status = SIXEL_FALSE;

    if (context.quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS) {
        status = sixel_palette_apply_typed_engine(palette,
            context.quantize_model, request->data, request->length,
            request->pixelformat, work_allocator);
        if (SIXEL_SUCCEEDED(status)) {
            effective_quantize_model = SIXEL_QUANTIZE_MODEL_KMEANS;
            ncolors = storage->entry_count;
            origcolors = storage->original_colors;
            depth = (unsigned int)storage->depth;
            goto success;
        }
        /* FORCE must survive the byte dispatcher as well: trying another
         * CPU quantizer here would hide the selected GPU stage's failure. */
        if (SIXEL_WORKFORMAT_IS_FLOAT32(request->pixelformat) ||
                (context.gpu_policy == SIXEL_GPU_POLICY_FORCE &&
                 sixel_get_kmeans_backend() !=
                    SIXEL_PALETTE_KMEANS_BACKEND_CPU)) {
            goto end;
        }
    } else if (context.quantize_model == SIXEL_QUANTIZE_MODEL_KCENTER) {
        status = sixel_palette_apply_typed_engine(palette,
            context.quantize_model, request->data, request->length,
            request->pixelformat, work_allocator);
        if (SIXEL_SUCCEEDED(status)) {
            effective_quantize_model = SIXEL_QUANTIZE_MODEL_KCENTER;
            ncolors = storage->entry_count;
            origcolors = storage->original_colors;
            depth = (unsigned int)storage->depth;
            goto success;
        }
        if (SIXEL_WORKFORMAT_IS_FLOAT32(request->pixelformat)) {
            /* Preserve the original failure and the requested numeric type. */
            goto end;
        }
    } else if (context.quantize_model == SIXEL_QUANTIZE_MODEL_KMEDOIDS) {
        status = sixel_palette_apply_typed_engine(palette,
            context.quantize_model, request->data, request->length,
            request->pixelformat, work_allocator);
        if (SIXEL_SUCCEEDED(status)) {
            effective_quantize_model = SIXEL_QUANTIZE_MODEL_KMEDOIDS;
            ncolors = storage->entry_count;
            origcolors = storage->original_colors;
            depth = (unsigned int)storage->depth;
            goto success;
        }
        if (SIXEL_WORKFORMAT_IS_FLOAT32(request->pixelformat)) {
            /* Preserve the original failure and the requested numeric type. */
            goto end;
        }
    } else if (context.quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        status = sixel_palette_apply_typed_engine(palette,
            SIXEL_QUANTIZE_MODEL_MEDIANCUT, request->data, request->length,
            request->pixelformat, work_allocator);
        goto after_quantizer;
    }

    if (preserve_extended_rgb != 0) {
        goto end;
    }

    status = sixel_palette_apply_typed_engine(palette,
        SIXEL_QUANTIZE_MODEL_MEDIANCUT, request->data, request->length,
        request->pixelformat, work_allocator);
    if (SIXEL_SUCCEEDED(status)) {
        effective_quantize_model = SIXEL_QUANTIZE_MODEL_MEDIANCUT;
    }

after_quantizer:
    if (SIXEL_SUCCEEDED(status)) {
        effective_quantize_model = SIXEL_QUANTIZE_MODEL_MEDIANCUT;
    }
    if (SIXEL_FAILED(status)) {
        sixel_helper_set_additional_message(
            "sixel_palette_generate: color map construction failed.");
        goto end;
    }

    ncolors = storage->entry_count;
    origcolors = storage->original_colors;
    depth = (unsigned int)storage->depth;
    if (context.use_reversible && storage->entries != NULL) {
        sixel_palette_snap_entries(storage->entries, storage->entries_float32,
                                   ncolors, request->pixelformat);
    }
    status = SIXEL_OK;

success:
    request = original_request;
    snap_status = sixel_palette_snap_status();
    if (SIXEL_FAILED(snap_status)) {
        status = snap_status;
        goto end;
    }
    /* Bound both the active count and its three-channel byte length before
     * snap or cover copies a solver result to a fixed-size palette. */
    if (SIXEL_SUCCEEDED(status) &&
            (ncolors > color_capacity || ncolors > SIXEL_PALETTE_MAX)) {
        status = SIXEL_BAD_INPUT;
        goto end;
    }
    if (SIXEL_SUCCEEDED(status) && preserve_extended_rgb) {
        if (request->use_reversible) {
            status = sixel_palette_snap_native(storage->entries_float32,
                ncolors, request->pixelformat);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            /* Refresh only the compatibility view, never round the native
             * result through bytes before working-space conversion. */
            for (snap_component = 0; snap_component < ncolors * 3u;
                    ++snap_component) {
                storage->entries[snap_component] =
                    sixel_pixelformat_float_channel_to_byte(
                        request->pixelformat, (int)(snap_component % 3u),
                        storage->entries_float32[snap_component]);
            }
        }
        /* Cover follows final snap. Its new anchors and funded midpoints
         * retain their coordinates unless the caller explicitly selects
         * application preparation below. Never rebuild this typed palette
         * from the RGB101 compatibility cache. */
        status = sixel_palette_repair_native(palette, request, context.attempt,
            &ncolors, color_capacity, work_allocator);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        if (sixel_palette_snap_destination_active()) {
            status = sixel_palette_snap_stage_entries(
                storage->entries_float32, ncolors, request->pixelformat,
                SIXEL_PALETTE_SNAP_STAGE_APPLY);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            for (snap_component = 0u; snap_component < ncolors * 3u;
                    ++snap_component) {
                storage->entries[snap_component] =
                    sixel_pixelformat_float_channel_to_byte(
                        request->pixelformat, (int)(snap_component % 3u),
                        storage->entries_float32[snap_component]);
            }
        }
    }
    /*
     * Legacy byte repair follows the same source-coverage objective. The
     * nearest-entry threshold is a heuristic, not a convex-hull test; neither
     * repair pass guarantees that every source color becomes reachable.
     */
    if (SIXEL_SUCCEEDED(status) && storage->entries != NULL
            && storage->entries_float32 == NULL) {
        unsigned char anchors[SIXEL_PALETTE_COVER_ANCHOR_MAX * 3u];
        unsigned int anchor_count;
        unsigned int budget;

        /*
         * Soft takes its anchors out of the samples the solver was given, so
         * every anchor is a color the image actually contains.  The samples
         * are still in the request, so this needs no plumbing.
         */
        anchor_count = 0u;
        budget = sixel_palette_cover_budget(sixel_palette_cover_policy(),
                                            ncolors);
        if (budget > SIXEL_PALETTE_COVER_ANCHOR_MAX) {
            budget = SIXEL_PALETTE_COVER_ANCHOR_MAX;
        }
        if (sixel_palette_cover_mode() == SIXEL_PALETTE_COVER_MODE_SOFT
                && sixel_palette_cover_candidates_supported(
                       request->pixelformat)) {
            /*
             * Soft owns the outcome once the format is readable, INCLUDING
             * the outcome of finding nothing to do.  Falling back to hard on
             * an empty candidate list would put the cube lattice on exactly
             * the images the palette already covers -- the ones the cube is
             * worst for.
             */
            if (budget > 0u) {
                anchor_count = sixel_palette_cover_collect_candidates(
                    request->data,
                    request->length,
                    request->pixelformat,
                    storage->entries,
                    ncolors,
                    (int)depth,
                    anchors,
                    budget,
                    work_allocator);
            }
            if (sixel_palette_cover_grow_enabled()
                    && ncolors < color_capacity) {
                unsigned int room;
                unsigned int i;

                room = color_capacity - ncolors;
                if (room > anchor_count) {
                    room = anchor_count;
                }
                if (SIXEL_SUCCEEDED(sixel_palette_resize_entries(
                            palette, ncolors + room, depth, work_allocator))
                        && storage->entries != NULL) {
                    for (i = 0u; i < room; ++i) {
                        memcpy(storage->entries
                                   + (size_t)(ncolors + i) * (size_t)depth,
                               anchors + (size_t)i * 3u,
                               3u);
                    }
                    ncolors += room;
                }
            }
            /*
             * Whatever did not fit as a new entry is funded by merging, the
             * same way cover_grow=0 funds everything.
             */
            sixel_palette_cover_place(storage->entries,
                                      ncolors,
                                      (int)depth,
                                      anchors,
                                      anchor_count);
        } else if (sixel_palette_cover_grow_enabled()
                && ncolors < color_capacity) {
            /*
             * Growing spends no existing entry, so the anchors cost nothing in
             * quality -- but it hands back more colors than the caller asked
             * for, which is only safe when they opted in.  A caller that named
             * a color count because that is all their terminal has must not be
             * handed extra registers.
             */
            unsigned char extra[SIXEL_PALETTE_COVER_ANCHOR_MAX * 3u];
            unsigned int room;
            unsigned int added;

            room = color_capacity - ncolors;
            if (room > SIXEL_PALETTE_COVER_ANCHOR_MAX) {
                room = SIXEL_PALETTE_COVER_ANCHOR_MAX;
            }
            added = sixel_palette_cover_missing_anchors(
                storage->entries,
                ncolors,
                (int)depth,
                sixel_palette_cover_policy(),
                extra,
                room);
            if (added > 0u
                    && SIXEL_SUCCEEDED(sixel_palette_resize_entries(
                           palette, ncolors + added, depth, work_allocator))
                    && storage->entries != NULL) {
                unsigned int i;

                for (i = 0u; i < added; ++i) {
                    memcpy(storage->entries
                               + (size_t)(ncolors + i) * (size_t)depth,
                           extra + (size_t)i * 3u,
                           3u);
                }
                ncolors += added;
            }
            /*
             * Growing is capped by the ceiling, not by the anchor count, so a
             * palette that starts near SIXEL_PALETTE_MAX has room for only the
             * first few.  Merge for whatever is still missing: without this,
             * asking to grow a 250-color palette bought seven corners and lost
             * the faces and edges that merging alone would have placed, making
             * cover_grow=1 strictly worse than cover_grow=0.
             */
            (void)sixel_palette_cover_anchor_rgb888(storage->entries,
                                                    ncolors,
                                                    (int)depth);
        } else {
            (void)sixel_palette_cover_anchor_rgb888(storage->entries,
                                                    ncolors,
                                                    (int)depth);
        }
    }

    storage->entry_count = ncolors;
    storage->original_colors = origcolors;
    storage->depth = (int)depth;

end:
    sixel_allocator_free(work_allocator, snap_samples);
    if (snap_started) {
        snap_status = sixel_palette_snap_end();
        if (SIXEL_FAILED(snap_status) && SIXEL_SUCCEEDED(status)) {
            status = snap_status;
        }
    }
    if (SIXEL_SUCCEEDED(status) && context.attempt != NULL) {
        context.attempt->quantize_model = effective_quantize_model;
    }
    storage->build_context = NULL;
    return status;
}

static SIXELSTATUS
sixel_palette_vtbl_generate(
    sixel_palette_t *palette,
    sixel_palette_generate_request_t const *request)
{
    return sixel_palette_generate_internal(palette, request, 0);
}

SIXELSTATUS
sixel_palette_generate_extended(
    sixel_palette_t *palette,
    sixel_palette_generate_request_t const *request)
{
    sixel_palette_storage_t *storage;

    if (palette == NULL || request == NULL || request->prefer_float32 == 0 ||
            (request->quantize_model != SIXEL_QUANTIZE_MODEL_KMEANS &&
             request->quantize_model != SIXEL_QUANTIZE_MODEL_KCENTER &&
             request->quantize_model != SIXEL_QUANTIZE_MODEL_KMEDOIDS &&
             request->quantize_model != SIXEL_QUANTIZE_MODEL_MEDIANCUT) ||
            (request->use_reversible &&
             !sixel_palette_snap_destination_active() &&
             sixel_palette_should_snap(
                 SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_PRE)) ||
            (sixel_resolve_final_merge_mode(request->final_merge_mode) !=
                 SIXEL_FINAL_MERGE_NONE &&
             sixel_resolve_final_merge_mode(request->final_merge_mode) !=
                 SIXEL_FINAL_MERGE_WARD) ||
            !SIXEL_WORKFORMAT_IS_FLOAT32(request->pixelformat)) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->build_attempt_active == 0 ||
            (request->quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS &&
             sixel_get_kmeans_feedback_mode() !=
                SIXEL_PALETTE_KMEANS_FEEDBACK_OFF)) {
        return SIXEL_BAD_ARGUMENT;
    }
    /* The opt-in is a call argument, not retained instance or thread state.
     * Every return clears the ordinary attempt-local build context. */
    return sixel_palette_generate_internal(palette, request, 1);
}

/* Legacy byte access is mutable. Matching compatibility bytes do not own
 * precision: keep every original float fraction, including signed and
 * extended coordinates. A mismatch denotes an actual byte edit, so rebuild
 * the complete view before either lookup or output can consume it. */
SIXELSTATUS
sixel_palette_reconcile_bytes(sixel_palette_t *palette, int pixelformat)
{
    sixel_palette_storage_t *storage;
    size_t index;
    size_t count;
    int changed;
    int channel;

    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->entries_float32 == NULL) {
        return SIXEL_OK;
    }
    count = (size_t)storage->entry_count * 3u;
    if (storage->entries == NULL || storage->depth != 3 ||
            storage->float_depth != (int)(3u * sizeof(float)) ||
            count / 3u != storage->entry_count ||
            count > SIZE_MAX / sizeof(float) ||
            storage->entries_size < count ||
            storage->entries_float32_size < count * sizeof(float)) {
        return SIXEL_BAD_ARGUMENT;
    }
    changed = 0;
    for (index = 0u; index < count; ++index) {
        if (!isfinite(storage->entries_float32[index])) {
            return SIXEL_BAD_INPUT;
        }
        channel = (int)(index % 3u);
        if (storage->entries[index] !=
                sixel_pixelformat_float_channel_to_byte(pixelformat,
                    channel, storage->entries_float32[index])) {
            changed = 1;
        }
    }
    if (changed) {
        for (index = 0u; index < count; ++index) {
            storage->entries_float32[index] = sixel_pixelformat_byte_to_float(
                pixelformat, (int)(index % 3u), storage->entries[index]);
        }
        sixel_palette_clear_output(storage);
    }
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_round_to_bytes(sixel_palette_t *palette, int pixelformat)
{
    SIXELSTATUS status;
    sixel_palette_storage_t *storage;
    size_t index;
    size_t count;

    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->entries_float32 == NULL) {
        return SIXEL_OK;
    }
    /* Accept the mutable byte view first, as lookup always would. */
    status = sixel_palette_reconcile_bytes(palette, pixelformat);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    count = (size_t)storage->entry_count * 3u;
    for (index = 0u; index < count; ++index) {
        storage->entries[index] = sixel_pixelformat_float_channel_to_byte(
            pixelformat, (int)(index % 3u), storage->entries_float32[index]);
    }
    sixel_palette_clear_output(storage);
    sixel_palette_release_float32(storage, storage->allocator);
    storage->float_depth = 0;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_prepare_rgb101(sixel_palette_t *palette, int source_colorspace,
                             int output_definition)
{
    return sixel_palette_prepare_output(palette, source_colorspace,
        output_definition, SIXEL_COLORSPACE_SRGB);
}

/* Share the wire rounding boundary with progressive candidate formation.
 * RGB101 uses the transformed double; HLS uses the float output view that
 * the existing serializer consumes. Neither changes working coordinates. */
static void
sixel_palette_output_channels(double const rgb[3], unsigned char codes[3],
                               float shadow[3])
{
    int channel;
    double value;

    for (channel = 0; channel < 3; ++channel) {
        value = rgb[channel];
        if (value < 0) {
            value = 0;
        } else if (value > 1) {
            value = 1;
        }
        shadow[channel] = (float)value;
        codes[channel] = (unsigned char)(value * 100 + 0.5);
    }
}

SIXELSTATUS
sixel_palette_prepare_output(sixel_palette_t *palette, int source_colorspace,
                             int output_definition, int output_colorspace)
{
    return sixel_palette_prepare_output_definition(palette, source_colorspace,
        output_definition, output_colorspace, NULL);
}

/* Use the same arithmetic for register preparation and delta's forward
 * comparison. Keep the builtin path as a direct kernel call in the loop. */
#if HAVE_FUNC_ATTRIBUTE_ALWAYS_INLINE
__attribute__((always_inline))
#endif
static inline int
sixel_palette_transform_to_output(
    sixel_palette_output_transform_t const *transform, double out[3],
    double const in[3], int workspace)
{
    double gamma[3];
    double xyz[3];

    if (transform->device == NULL) {
        return sixel_color_convert_output(out, in, workspace,
                                          transform->builtin_space);
    }
    return sixel_color_convert(gamma, in, workspace, SIXEL_COLORSPACE_SRGB) &&
        sixel_cdef_to_xyz(transform->srgb, gamma, xyz,
                          SIXEL_CMS_INTENT_RELATIVE_COLORIMETRIC) &&
        sixel_cdef_from_xyz(transform->device, xyz, out,
                            SIXEL_CMS_INTENT_RELATIVE_COLORIMETRIC);
}

SIXELSTATUS
sixel_palette_prepare_output_definition(sixel_palette_t *palette,
    int source_colorspace, int output_definition, int output_colorspace,
    sixel_color_def_t const *definition)
{
    sixel_palette_storage_t *storage;
    sixel_palette_output_transform_t transform;
    SIXELSTATUS status;
    unsigned char codes[SIXEL_PALETTE_MAX * 3];
    float output_rgb[SIXEL_PALETTE_MAX * 3];
    double source[3];
    double xyz[3];
    double output[3];
    unsigned int index;
    unsigned int channel;
    unsigned int offset;
#if defined(HAVE_METAL)
    sixel_heckbert_native_rgb101_t const *gpu;
    unsigned int repaired;
#endif

    if (palette == NULL ||
            (output_colorspace != SIXEL_COLORSPACE_SRGB &&
             output_colorspace != SIXEL_COLORSPACE_SRGB_LINEAR &&
             output_colorspace != SIXEL_COLORSPACE_SMPTEC) ||
            (output_definition != SIXEL_PALETTE_OUTPUT_LEGACY &&
             output_colorspace != SIXEL_COLORSPACE_SRGB) ||
            (definition != NULL &&
             output_definition != SIXEL_NAMED_COLOR_COUNT) ||
            (definition == NULL &&
             sixel_cdef_named_name(output_definition) == NULL) ||
            (source_colorspace != SIXEL_COLORSPACE_SRGB &&
             source_colorspace != SIXEL_COLORSPACE_SRGB_LINEAR &&
             source_colorspace != SIXEL_COLORSPACE_OKLAB &&
             source_colorspace != SIXEL_COLORSPACE_LAB_D65 &&
             source_colorspace != SIXEL_COLORSPACE_DIN99D)) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage->entries == NULL || storage->entries_float32 == NULL ||
            storage->entry_count == 0u ||
            storage->entry_count > SIXEL_PALETTE_MAX ||
            storage->depth != 3 ||
            storage->float_depth != (int)(3u * sizeof(float)) ||
            storage->entries_float32_size <
                storage->entry_count * 3u * sizeof(float)) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = SIXEL_BAD_ALLOCATION;
    transform.srgb = NULL;
    transform.device = NULL;
    transform.builtin_space = output_colorspace;
#if defined(HAVE_METAL)
    if (storage->metal_entries_float32 != NULL &&
            source_colorspace != SIXEL_COLORSPACE_SRGB &&
            output_colorspace == SIXEL_COLORSPACE_SRGB &&
            output_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
            definition == NULL) {
        gpu = (void const *)(storage->entries_float32 +
            SIXEL_PALETTE_MAX * 3u);
        repaired = 0;
        for (index = 0; index < storage->entry_count; ++index) {
            offset = index * 3u;
            if ((gpu[index].code >> 24u) ==
                    (0x80u | (unsigned int)source_colorspace) &&
                    memcmp(gpu[index].coordinates,
                           storage->entries_float32 + offset,
                           sizeof(gpu[index].coordinates)) == 0) {
                for (channel = 0; channel < 3; ++channel)
                    codes[offset + channel] =
                        (unsigned char)(gpu[index].code >> (8u * channel));
                continue;
            }
            for (channel = 0; channel < 3; ++channel)
                source[channel] = storage->entries_float32[offset + channel];
            if (!sixel_color_convert_output(output, source,
                    source_colorspace, output_colorspace))
                return SIXEL_BAD_INPUT;
            sixel_palette_output_channels(output, codes + offset,
                                          output_rgb + offset);
            ++repaired;
        }
        sixel_palette_clear_output(storage);
        memcpy(storage->output_rgb101, codes, storage->entry_count * 3u);
        storage->output_rgb101_count = storage->entry_count;
        storage->output_native_rgb_space = source_colorspace;
        sixel_trace_topic_message("palette_resident",
            "LSXHBOKRGB1|colors=%u|cpu_rechecks=%u|workspace=%s",
            storage->entry_count, repaired,
            sixel_color_geometry(source_colorspace)->name);
        return SIXEL_OK;
    }
#endif
    if (output_definition != SIXEL_PALETTE_OUTPUT_LEGACY) {
        transform.srgb = sixel_cdef_name("srgb");
        transform.device = definition != NULL ? sixel_cdef_clone(definition)
            : sixel_cdef_name(sixel_cdef_named_name(output_definition));
        if (transform.srgb == NULL || transform.device == NULL) {
            goto end;
        }
    }
    status = SIXEL_BAD_INPUT;
    for (index = 0u; index < storage->entry_count; ++index) {
        offset = index * 3u;
        for (channel = 0u; channel < 3u; ++channel) {
            source[channel] = storage->entries_float32[offset + channel];
        }
        if (!sixel_palette_transform_to_output(&transform, output, source,
                                               source_colorspace)) {
            goto end;
        }
        /* Quantize only the serialized view. Snap policy owns changes to
         * the working palette; caching wire codes must not enable snapping
         * implicitly or replace the palette used for lookup and diffusion. */
        sixel_palette_output_channels(output, codes + offset,
                                       output_rgb + offset);
        if (transform.device != NULL) {
            /* Verify that the device can evaluate the rounded register. */
            for (channel = 0u; channel < 3u; ++channel) {
                output[channel] =
                    ((codes[offset + channel] * 255 + 50) / 100) / 255.0;
            }
            if (!sixel_cdef_to_xyz(transform.device, output, xyz,
                    SIXEL_CMS_INTENT_RELATIVE_COLORIMETRIC)) {
                goto end;
            }
        }
    }
    /* Publish only after every transform succeeds. Keep both working views
     * unchanged, including extended coordinates and unsnapped centroids.
     * Cached codes retain the same indices; no later reordering is allowed. */
    sixel_palette_clear_output(storage);
    storage->output_transform = transform;
    transform.srgb = NULL;
    transform.device = NULL;
    memcpy(storage->output_rgb101, codes, storage->entry_count * 3u);
    memcpy(storage->output_rgb_float, output_rgb,
        storage->entry_count * 3u * sizeof(float));
    storage->output_rgb101_count = storage->entry_count;
    status = SIXEL_OK;
end:
    sixel_cdef_free(transform.srgb);
    sixel_cdef_free(transform.device);
    return status;
}

/* Score a register using device-to-PCS evaluation of the actual wire code.
 * A profile can have independent forward and reverse LUTs. */
static int
sixel_palette_icc_code_color(sixel_palette_t const *palette,
    unsigned char const code[3], int space,
    sixel_color_def_t const *cluster_icc, double rgb[3])
{
    double device[3];
    double xyz[3];

    device[0] = code[0] / 100.0;
    device[1] = code[1] / 100.0;
    device[2] = code[2] / 100.0;
    if (cluster_icc != NULL) {
        return sixel_cdef_to_xyz(
            SIXEL_PALETTE_STORAGE_CONST(palette)->output_transform.device,
            device, xyz, SIXEL_CMS_INTENT_RELATIVE_COLORIMETRIC) &&
            sixel_cdef_from_xyz_intermediate(cluster_icc, xyz, rgb);
    }
    return sixel_palette_from_output(palette, rgb, device, space);
}

static double
sixel_palette_icc_distance(double const a[3], double const b[3])
{
    double x;
    double y;
    double z;

    x = a[0] - b[0];
    y = a[1] - b[1];
    z = a[2] - b[2];
    return x * x + y * y + z * z;
}

/* Test the independently rounded tuple and its immediate axial neighbors.
 * Keep the initial tuple on ties, particularly with a many-to-one LUT. */
static int
sixel_palette_select_icc_code(sixel_palette_t const *palette,
    unsigned char code[3], double const target[3], int space,
    sixel_color_def_t const *cluster_icc)
{
    unsigned char candidate[3];
    unsigned char selected[3];
    double actual[3];
    double best;
    double distance;
    int channel;
    int direction;
    int component;

    if (!sixel_palette_icc_code_color(palette, code, space, cluster_icc,
                                      actual)) {
        return 0;
    }
    best = sixel_palette_icc_distance(target, actual);
    memcpy(selected, code, sizeof(selected));
    for (channel = 0; channel < 3; ++channel) {
        memcpy(candidate, code, sizeof(candidate));
        for (direction = -1; direction <= 1; direction += 2) {
            component = code[channel] + direction;
            if (component < 0 || component > 100) {
                continue;
            }
            candidate[channel] = (unsigned char)component;
            if (sixel_palette_icc_code_color(palette, candidate, space,
                                             cluster_icc, actual)) {
                distance = sixel_palette_icc_distance(target, actual);
                /* Interpolating equal LUT entries can leave a few ulps. */
                if (distance < best - 64 * DBL_EPSILON * fmax(1.0, best)) {
                    best = distance;
                    memcpy(selected, candidate, sizeof(selected));
                }
            }
        }
    }
    memcpy(code, selected, sizeof(selected));
    return 1;
}

SIXELSTATUS
sixel_palette_apply_icc_registers(sixel_palette_t *palette, int workspace,
    int clustering, struct sixel_color_def const *cluster_icc,
    int palette_type, unsigned int first, unsigned int end)
{
    sixel_palette_storage_t *storage;
    sixel_palette_icc_source_t *original;
    unsigned char codes[SIXEL_PALETTE_MAX * 3];
    float values[SIXEL_PALETTE_MAX * 3];
    unsigned char const *wire;
    double source[3];
    double target[3];
    double working[3];
    SIXELSTATUS status;
    size_t offset;
    size_t count;
    int channel;
    int format;

    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    count = storage->output_rgb101_count * 3u;
    if (storage->output_transform.device == NULL ||
            storage->output_icc_source != NULL ||
            count == 0u ||
            storage->output_rgb101_count != storage->entry_count ||
            first > end || end > storage->entry_count) {
        return SIXEL_BAD_ARGUMENT;
    }
    memcpy(codes, storage->output_rgb101, count);
    if (palette_type == SIXEL_PALETTETYPE_HLS) {
        status = sixel_palette_prepare_hls(palette);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        wire = storage->output_hls_rgb101;
    } else {
        wire = codes;
    }
    format = sixel_pixelformat_for_colorspace(workspace, 1);
    for (offset = 0u; offset < count; offset += 3u) {
        if (wire == codes && offset / 3u >= first && offset / 3u < end) {
            for (channel = 0; channel < 3; ++channel) {
                source[channel] = storage->entries_float32[offset + channel];
            }
            if (cluster_icc != NULL) {
                if (!sixel_color_convert(working, source, workspace,
                        SIXEL_COLORSPACE_SRGB) ||
                        !sixel_cdef_convert_intermediate(
                            storage->output_transform.srgb, cluster_icc,
                            working, target)) {
                    return SIXEL_BAD_INPUT;
                }
            } else if (!sixel_color_convert(target, source, workspace,
                                             clustering)) {
                return SIXEL_BAD_INPUT;
            }
            if (!sixel_palette_select_icc_code(palette, codes + offset,
                    target, clustering, cluster_icc)) {
                return SIXEL_BAD_INPUT;
            }
        }
        if (!sixel_palette_icc_code_color(palette, wire + offset, workspace,
                                           NULL, working)) {
            return SIXEL_BAD_INPUT;
        }
        for (channel = 0; channel < 3; ++channel) {
            if (!isfinite(working[channel]) ||
                    fabs(working[channel]) > FLT_MAX) {
                return SIXEL_BAD_INPUT;
            }
            values[offset + channel] = (float)working[channel];
        }
    }
    original = sixel_allocator_malloc(storage->allocator, sizeof(*original));
    if (original == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    memcpy(original->bytes, storage->entries, count);
    memcpy(original->floats, storage->entries_float32, count * sizeof(float));
    storage->output_icc_source = original;

    /* Keep indices, the HLS source and the chosen RGB codes intact. Updating
     * through the generic entries setter would discard the wire cache. */
    memcpy(storage->output_rgb101, codes, count);
    memcpy(storage->entries_float32, values, count * sizeof(float));
    for (offset = 0u; offset < count; ++offset) {
        storage->entries[offset] = sixel_pixelformat_float_channel_to_byte(
            format, (int)(offset % 3u), values[offset]);
    }
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_copy_output_cache(sixel_palette_t *destination,
                                sixel_palette_t const *source)
{
    sixel_palette_storage_t *dst;
    sixel_palette_storage_t const *src;
    sixel_color_def_t *srgb;
    sixel_color_def_t *device;
    sixel_palette_icc_source_t *original;
    size_t count;

    if (destination == NULL || source == NULL || destination == source) {
        return SIXEL_BAD_ARGUMENT;
    }
    dst = SIXEL_PALETTE_STORAGE(destination);
    src = SIXEL_PALETTE_STORAGE_CONST(source);
    if (src->output_transform.device == NULL ||
            src->output_icc_source == NULL ||
            src->output_rgb101_count == 0u ||
            src->output_rgb101_count != dst->entry_count) {
        return SIXEL_BAD_ARGUMENT;
    }
    srgb = sixel_cdef_clone(src->output_transform.srgb);
    device = sixel_cdef_clone(src->output_transform.device);
    original = sixel_allocator_malloc(dst->allocator, sizeof(*original));
    if (srgb == NULL || device == NULL || original == NULL) {
        sixel_cdef_free(srgb);
        sixel_cdef_free(device);
        sixel_allocator_free(dst->allocator, original);
        return SIXEL_BAD_ALLOCATION;
    }
    sixel_palette_clear_output(dst);
    count = src->output_rgb101_count * 3u;
    memcpy(original->bytes, src->output_icc_source->bytes, count);
    memcpy(original->floats, src->output_icc_source->floats,
           count * sizeof(float));
    dst->output_icc_source = original;
    memcpy(dst->output_rgb101, src->output_rgb101, count);
    memcpy(dst->output_rgb_float, src->output_rgb_float, count * sizeof(float));
    if (src->output_hls_ready) {
        memcpy(dst->output_hls_rgb101, src->output_hls_rgb101, count);
    }
    dst->output_hls_ready = src->output_hls_ready;
    dst->output_rgb101_count = src->output_rgb101_count;
    dst->output_transform.builtin_space = src->output_transform.builtin_space;
    dst->output_transform.srgb = srgb;
    dst->output_transform.device = device;
    return SIXEL_OK;
}

int
sixel_palette_get_icc_source(sixel_palette_t const *palette,
    unsigned char const **bytes, float const **floats)
{
    sixel_palette_icc_source_t const *source;

    source = SIXEL_PALETTE_STORAGE_CONST(palette)->output_icc_source;
    if (source == NULL) {
        return 0;
    }
    *bytes = source->bytes;
    *floats = source->floats;
    return 1;
}

SIXELSTATUS
sixel_palette_get_rgb101(sixel_palette_t const *palette,
                         unsigned char const **entries, unsigned int *count)
{
    sixel_palette_storage_t const *storage;

    if (palette == NULL || entries == NULL || count == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *entries = NULL;
    *count = 0u;
    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    if (storage->output_rgb101_count == 0u ||
            storage->output_rgb101_count != storage->entry_count) {
        return SIXEL_LOGIC_ERROR;
    }
    *entries = storage->output_rgb101;
    *count = storage->output_rgb101_count;
    return SIXEL_OK;
}

/* HLS alone needs the unrounded destination RGB. Prepare that view
 * before handing it to a consumer if the GPU supplied only RGB101. */
static SIXELSTATUS
sixel_palette_materialize_output_rgb(sixel_palette_storage_t *storage)
{
    double source[3], output[3];
    unsigned int index, channel;
    unsigned char codes[3];

    if (!storage->output_native_rgb_space) return SIXEL_OK;
    for (index = 0; index < storage->output_rgb101_count; ++index) {
        for (channel = 0; channel < 3; ++channel)
            source[channel] = storage->entries_float32[3u * index + channel];
        if (!sixel_color_convert_output(output, source,
                storage->output_native_rgb_space, SIXEL_COLORSPACE_SRGB))
            return SIXEL_BAD_INPUT;
        sixel_palette_output_channels(output, codes,
            storage->output_rgb_float + 3u * index);
    }
    storage->output_native_rgb_space = 0;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_prepare_hls(sixel_palette_t *palette)
{
    sixel_palette_storage_t *storage;
    unsigned char const *codes;
    unsigned int count;
    unsigned int i;
    int n;
    int hls[3];
    double rgb[3];
    SIXELSTATUS status;

    status = sixel_palette_get_rgb101(palette, &codes, &count);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (!storage->output_hls_ready) {
        status = sixel_palette_materialize_output_rgb(storage);
        if (status != SIXEL_OK) return status;
        for (i = 0u; i < count; ++i) {
            for (n = 0; n < 3; ++n) {
                rgb[n] = storage->output_rgb_float[i * 3u + n];
            }
            sixel_color_rgb_to_hls(hls, rgb);
            sixel_color_hls_to_rgb101(storage->output_hls_rgb101 + i * 3u,
                hls);
        }
        storage->output_hls_ready = 1;
    }
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_get_hls_rgb101(sixel_palette_t const *palette,
                             unsigned char const **entries,
                             unsigned int *count)
{
    SIXELSTATUS status;

    status = sixel_palette_get_rgb101(palette, entries, count);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    *entries = NULL;
    *count = 0u;
    if (!SIXEL_PALETTE_STORAGE_CONST(palette)->output_hls_ready) {
        return SIXEL_LOGIC_ERROR;
    }
    *entries = SIXEL_PALETTE_STORAGE_CONST(palette)->output_hls_rgb101;
    *count = SIXEL_PALETTE_STORAGE_CONST(palette)->output_rgb101_count;
    return SIXEL_OK;
}

/* HLS consumes destination RGB before percentage rounding. Its lifetime
 * and invalidation match RGB101, while neither view modifies working RGB. */
SIXELSTATUS
sixel_palette_get_output_rgb(sixel_palette_t *palette,
                             float const **entries, unsigned int *count)
{
    unsigned char const *codes;
    SIXELSTATUS status;

    if (entries == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *entries = NULL;
    status = sixel_palette_get_rgb101(palette, &codes, count);
    if (status == SIXEL_OK)
        status = sixel_palette_materialize_output_rgb(
            SIXEL_PALETTE_STORAGE(palette));
    if (status == SIXEL_OK)
        *entries = SIXEL_PALETTE_STORAGE_CONST(palette)->output_rgb_float;
    return status;
}

int
sixel_palette_output_is_p3(sixel_palette_t const *palette)
{
    sixel_palette_storage_t const *storage;

    if (palette == NULL) {
        return 0;
    }
    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    return storage->output_rgb101_count != 0u &&
        storage->output_transform.device != NULL;
}

int
sixel_palette_output_is_gamma(sixel_palette_t const *palette)
{
    sixel_palette_storage_t const *storage;

    if (palette == NULL) {
        return 0;
    }
    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    return storage->output_rgb101_count != 0u &&
        storage->output_transform.device == NULL &&
        storage->output_transform.builtin_space == SIXEL_COLORSPACE_SRGB;
}

int
sixel_palette_to_output(sixel_palette_t const *palette, double out[3],
                        double const in[3], int workspace)
{
    sixel_palette_storage_t const *storage;

    if (palette == NULL || out == NULL || in == NULL) {
        return 0;
    }
    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    if (storage->output_rgb101_count == 0u) {
        return 0;
    }
    return sixel_palette_transform_to_output(&storage->output_transform,
                                             out, in, workspace);
}

int
sixel_palette_from_output(sixel_palette_t const *palette, double out[3],
                          double const in[3], int workspace)
{
    sixel_palette_storage_t const *storage;
    double xyz[3];
    double gamma[3];

    if (palette == NULL || out == NULL || in == NULL) {
        return 0;
    }
    storage = SIXEL_PALETTE_STORAGE_CONST(palette);
    if (storage->output_rgb101_count == 0u) {
        return 0;
    }
    if (storage->output_transform.device == NULL) {
        return sixel_color_from_output(out, in,
            storage->output_transform.builtin_space, workspace);
    }
    /* Use the same immutable definitions in reverse. In particular, P3
     * primaries may become negative/over-one sRGB: do not project to bytes
     * or clamp before the working-space residual has been computed. */
    if (!sixel_cdef_to_xyz(storage->output_transform.device, in, xyz,
                          SIXEL_CMS_INTENT_RELATIVE_COLORIMETRIC) ||
            !sixel_cdef_from_xyz(storage->output_transform.srgb, xyz, gamma,
                                SIXEL_CMS_INTENT_RELATIVE_COLORIMETRIC)) {
        return 0;
    }
    return sixel_color_convert(out, gamma, SIXEL_COLORSPACE_SRGB, workspace);
}

int
sixel_palette_decode_output(sixel_palette_t const *palette,
                             unsigned char const rgb[3], int workspace,
                             float working[3])
{
    double input[3];
    double converted[3];
    float result[3];
    int channel;

    if (rgb == NULL || working == NULL) {
        return 0;
    }
    for (channel = 0; channel < 3; ++channel) {
        input[channel] = rgb[channel] / 255.0;
    }
    if (!sixel_palette_from_output(palette, converted, input, workspace)) {
        return 0;
    }
    for (channel = 0; channel < 3; ++channel) {
        if (!isfinite(converted[channel]) ||
                fabs(converted[channel]) > FLT_MAX) {
            return 0;
        }
        result[channel] = (float)converted[channel];
    }
    memcpy(working, result, sizeof(result));
    return 1;
}

int
sixel_palette_project_output(sixel_palette_t const *palette,
                              float const source[3], int workspace,
                              int palette_type,
                              sixel_palette_emitted_color_t *emitted)
{
    sixel_palette_emitted_color_t result;
    double input[3];
    double converted[3];
    float shadow[3];
    unsigned char codes[3];
    int channel;

    if (source == NULL || emitted == NULL ||
            (palette_type != SIXEL_PALETTETYPE_AUTO &&
             palette_type != SIXEL_PALETTETYPE_RGB &&
             palette_type != SIXEL_PALETTETYPE_HLS)) {
        return 0;
    }
    for (channel = 0; channel < 3; ++channel) {
        if (!isfinite(source[channel])) {
            return 0;
        }
        input[channel] = source[channel];
    }
    if (!sixel_palette_to_output(palette, converted, input, workspace)) {
        return 0;
    }
    for (channel = 0; channel < 3; ++channel) {
        if (!isfinite(converted[channel])) {
            return 0;
        }
    }
    sixel_palette_output_channels(converted, codes, shadow);
    memset(&result, 0, sizeof(result));
    result.type = palette_type == SIXEL_PALETTETYPE_HLS ? 1 : 2;
    if (result.type == 1) {
        for (channel = 0; channel < 3; ++channel) {
            converted[channel] = shadow[channel];
        }
        sixel_color_rgb_to_hls(result.fields, converted);
        sixel_color_hls_to_rgb101(codes, result.fields);
    } else {
        for (channel = 0; channel < 3; ++channel) {
            result.fields[channel] = codes[channel];
        }
    }
    for (channel = 0; channel < 3; ++channel) {
        result.rgb[channel] = (unsigned char)((codes[channel] * 255u + 50u)
                                               / 100u);
    }
    if (!sixel_palette_decode_output(palette, result.rgb, workspace,
                                     result.working)) {
        return 0;
    }
    *emitted = result;
    return 1;
}

/* emacs Local Variables:      */
/* Map the continuous application palette before lookup borrows it. Wire
 * quantization remains separate, and entry order/duplicates remain intact. */
/* Publish mapped continuous entries with a consistent byte view. */
static void
sixel_palette_publish_mapped(sixel_palette_storage_t *storage,
                            float const *mapped, unsigned int count,
                            int pixelformat)
{
    unsigned int i;
    int c;

    sixel_palette_clear_output(storage);
    memcpy(storage->entries_float32, mapped, count * 3u * sizeof(float));
    /* Mutable byte access has a reconciliation contract: stale bytes would
     * be interpreted as a caller edit and destroy the mapped float view. */
    for (i = 0; i < count; ++i) {
        for (c = 0; c < 3; ++c) {
            storage->entries[i * 3u + (unsigned int)c] =
                sixel_pixelformat_float_channel_to_byte(pixelformat, c,
                    mapped[i * 3u + (unsigned int)c]);
        }
    }
}

SIXELSTATUS
sixel_palette_map_gamut(sixel_palette_t *palette,
                        sixel_gamut_t const *mapper, int colorspace,
                        int pixelformat)
{
    sixel_palette_storage_t *storage;
    float mapped[SIXEL_PALETTE_MAX * 3];
    double input[3];
    double output[3];
    unsigned int i;
    unsigned int count;
    int c;

    if (mapper == NULL) {
        return SIXEL_OK;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage == NULL || storage->entries_float32 == NULL ||
            storage->entries == NULL || storage->depth != 3 ||
            storage->float_depth != 3 * (int)sizeof(float) ||
            storage->entry_count > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_INPUT;
    }
    /* Use one count for the initialized prefix and its publication. */
    count = storage->entry_count;
    for (i = 0; i < count; ++i) {
        for (c = 0; c < 3; ++c) {
            input[c] = storage->entries_float32[i * 3u + (unsigned int)c];
        }
        if (!sixel_gamut_apply(mapper, input, output, colorspace)) {
            return SIXEL_BAD_INPUT;
        }
        for (c = 0; c < 3; ++c) {
            if (!isfinite(output[c]) || fabs(output[c]) > FLT_MAX) {
                return SIXEL_BAD_INPUT;
            }
            mapped[i * 3u + (unsigned int)c] = (float)output[c];
        }
    }
    sixel_palette_publish_mapped(storage, mapped, count, pixelformat);
    return SIXEL_OK;
}

SIXELSTATUS
sixel_palette_map_aim(sixel_palette_t *palette,
                      sixel_target_color_t *target, int colorspace,
                      int pixelformat)
{
    sixel_palette_storage_t *storage;
    float mapped[SIXEL_PALETTE_MAX * 3];
    SIXELSTATUS status;

    if (target == NULL) {
        return SIXEL_OK;
    }
    storage = SIXEL_PALETTE_STORAGE(palette);
    if (storage == NULL || storage->entries_float32 == NULL ||
            storage->entries == NULL || storage->depth != 3 ||
            storage->float_depth != 3 * (int)sizeof(float) ||
            storage->entry_count > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_INPUT;
    }
    if (storage->entry_count == 0u) {
        return SIXEL_OK;
    }
    memcpy(mapped, storage->entries_float32,
        storage->entry_count * 3u * sizeof(float));
    /* Diffusion measures its residual against these entries. Under clip an
     * entry outside the -U gamut is not what the receiver shows, and
     * pairing it with a shown aim would feed the clipped-away difference
     * back as error. The aim makes the entry the shown color. */
    status = sixel_target_color_map_rgbf32(target, mapped,
        (size_t)storage->entry_count, colorspace, NULL, 0u);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    sixel_palette_publish_mapped(storage, mapped, storage->entry_count,
                                 pixelformat);
    return SIXEL_OK;
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
