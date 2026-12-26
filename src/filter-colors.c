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

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

/* STDC_HEADERS */
#include <stdlib.h>

#include <sixel.h>
#include "frame.h"

#include "filter-colors.h"
#include "filter.h"
#include "frame-normalize.h"
#include "loader-common.h"
#include "pixelformat.h"
#include "timer.h"

/*
 * Snapshot of the conversion target. Stored separately so filters created via
 * the factory keep a stable configuration even if the caller's stack
 * variables go out of scope before evaluation.
 */
typedef struct sixel_filter_colors_state {
    sixel_filter_colors_config_t config;
} sixel_filter_colors_state_t;

static SIXELSTATUS
sixel_filter_colors_apply(sixel_filter_t *filter,
      sixel_allocator_t *allocator,
      sixel_timeline_logger_t *logger);

static void
sixel_filter_colors_dispose(sixel_filter_t *filter);

static sixel_filter_vtbl_t const sixel_filter_colors_vtbl = {
    "colorspace",
    SIXEL_FILTER_KIND_COLORS,
    sixel_filter_colors_apply,
    sixel_filter_colors_dispose,
    NULL,
    NULL,
    NULL
};

SIXELSTATUS
sixel_filter_colors_convert(const sixel_filter_colors_config_t *config,
                            sixel_frame_t *frame,
                            sixel_timeline_logger_t *logger)
{
    SIXELSTATUS status;
    int target_pixelformat;
    int source_pixelformat;
    int source_colorspace;
    int target_colorspace;
    int trace;
    double start;

    if (config == NULL || frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    target_colorspace = config->target_colorspace;

    if (logger != NULL) {
        source_pixelformat = sixel_frame_format(frame);
        source_colorspace = sixel_frame_get_colorspace(frame);
        target_pixelformat =
            config->target_layout == SIXEL_PIXELFORMAT_RGBFLOAT32
            ? sixel_pixelformat_for_colorspace(target_colorspace, 1)
            : config->target_layout;
        sixel_timeline_logger_logf(logger,
                          "filter",
                          "worker",
                          "colorspace-start",
                          -1,
                          -1,
                          0,
                          0,
                          sixel_frame_get_width(frame),
                          sixel_frame_get_height(frame),
                          "src=format%d colorspace%d dst=format%d colorspace%d",
                          source_pixelformat,
                          source_colorspace,
                          target_pixelformat,
                          target_colorspace);
    }

    trace = sixel_trace_topic_is_enabled("workspace");
    start = trace ? sixel_timer_monotonic() : 0.0;
    status = SIXEL_FALSE;
    if ((config->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         config->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        config->target_layout == SIXEL_PIXELFORMAT_RGBFLOAT32) {
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
        status = sixel_frame_convert_vulkan_workspace(frame, target_colorspace,
            config->allow_large_srgb_frame);
#else
        if (target_colorspace == SIXEL_COLORSPACE_SRGB)
            status = sixel_frame_convert_metal_srgb(frame,
                config->allow_large_srgb_frame);
        else
            status = sixel_frame_convert_metal_workspace(frame,
                target_colorspace, config->allow_large_srgb_frame);
#endif
    }
    if (status != SIXEL_OK) {
        status = sixel_frame_convert_pixels(frame, config->target_layout,
                                            target_colorspace);
    }
    if (trace) {
        sixel_trace_topic_message("workspace",
            "colors %dx%d target=%d/%d ms=%.3f",
            sixel_frame_get_width(frame), sixel_frame_get_height(frame),
            config->target_layout, target_colorspace,
            1000.0 * (sixel_timer_monotonic() - start));
    }
    if (SIXEL_SUCCEEDED(status) && logger != NULL) {
        sixel_timeline_logger_logf(logger,
                          "filter",
                          "worker",
                          "colorspace-finish",
                          -1,
                          -1,
                          0,
                          0,
                          sixel_frame_get_width(frame),
                          sixel_frame_get_height(frame),
                          "result=format%d colorspace%d",
                          sixel_frame_format(frame),
                          sixel_frame_get_colorspace(frame));
    }

    return status;
}

static SIXELSTATUS
sixel_filter_colors_apply(sixel_filter_t *filter,
                          sixel_allocator_t *allocator,
                          sixel_timeline_logger_t *logger)
{
    SIXELSTATUS status;
    sixel_filter_colors_state_t *state;
    sixel_frame_t *input_frame;

    (void)allocator;

    status = SIXEL_FALSE;
    state = NULL;
    input_frame = NULL;

    if (filter == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    state = (sixel_filter_colors_state_t *)filter->userdata;
    if (state == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (filter->input.slot == NULL || filter->output.slot == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    input_frame = *(filter->input.slot);
    if (input_frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_filter_colors_convert(
        &state->config, input_frame, logger);
    if (SIXEL_SUCCEEDED(status)) {
        *(filter->output.slot) = input_frame;
        filter->progress.total_units = sixel_frame_get_height(input_frame);
        filter->progress.completed_units = filter->progress.total_units;
        sixel_filter_update_progress(
            filter, filter->progress.completed_units);
    }

    return status;
}

static void
sixel_filter_colors_dispose(sixel_filter_t *filter)
{
    sixel_filter_colors_state_t *state;

    state = NULL;

    if (filter == NULL) {
        return;
    }

    state = (sixel_filter_colors_state_t *)filter->userdata;
    if (state != NULL) {
        free(state);
    }
}

SIXELSTATUS
sixel_filter_colors_init(sixel_filter_t *filter,
                         const sixel_filter_colors_config_t *config)
{
    SIXELSTATUS status;
    sixel_filter_colors_state_t *state;

    status = SIXEL_FALSE;
    state = NULL;

    if (filter == NULL || config == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    state = (sixel_filter_colors_state_t *)calloc(
        1u, sizeof(sixel_filter_colors_state_t));
    if (state == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }

    state->config = *config;

    status = sixel_filter_init_with_vtbl(
        filter,
        &sixel_filter_colors_vtbl,
        state);
    if (SIXEL_FAILED(status)) {
        free(state);
        return status;
    }

    filter->flags |= SIXEL_FILTER_FLAG_FLOAT32_TILES;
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
