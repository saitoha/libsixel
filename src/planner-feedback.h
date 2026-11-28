/* SPDX-License-Identifier: MIT */
/*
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

#ifndef LIBSIXEL_PLANNER_FEEDBACK_H
#define LIBSIXEL_PLANNER_FEEDBACK_H

#include <sixel.h>

/*
 * The planner owns every placement decision drawn from measured costs.
 * A stage never keeps its own statistics: it asks for the placement of one
 * unit of work before starting it, does what it was told, and reports what
 * that unit cost. Keeping the state in one place lets the decisions of
 * different stages be weighed against each other instead of each stage
 * reacting to the others' effects.
 *
 * The state is process-wide, like the device statistics it complements,
 * because the stages that consult it run on one shared device and some of
 * them have no handle back to the encoder that started them.
 */

typedef enum sixel_planner_stage {
    /* Serial WebGPU SIXEL body spelling, paced by measured chain costs
     * once per frame. */
    SIXEL_PLANNER_STAGE_WEBGPU_BODY = 0,
    /* Vulkan stages placed from the shared device load, in the order in
     * which spare device time admits them. */
    SIXEL_PLANNER_STAGE_VULKAN_BODY_SPELL,
    SIXEL_PLANNER_STAGE_VULKAN_SAMPLE,
    SIXEL_PLANNER_STAGE_VULKAN_HECKBERT,
    SIXEL_PLANNER_STAGE_COUNT
} sixel_planner_stage_t;

typedef enum sixel_planner_placement {
    SIXEL_PLANNER_PLACE_CPU = 0,     /* run on the CPU; nothing to report */
    SIXEL_PLANNER_PLACE_GPU,         /* try the device; report its cost */
    SIXEL_PLANNER_PLACE_MEASURE_CPU  /* run on the CPU and report its time */
} sixel_planner_placement_t;

/* A change of working set invalidates what the planner learned about it. */
typedef struct sixel_planner_work {
    int width;
    int height;
    int ncolors;
} sixel_planner_work_t;

typedef struct sixel_planner_report {
    sixel_planner_placement_t placement;  /* the placement that was run */
    int failed;                           /* the device declined or failed */
    double seconds;                       /* chain time of a completed run */
} sixel_planner_report_t;

/* Decide where one unit of work runs under gpu_policy. Thread-safe. A
 * paced stage passes its working set; a load-placed stage passes NULL and
 * reports nothing, since the planner reads the device load itself. */
SIXEL_INTERNAL_API sixel_planner_placement_t
sixel_planner_feedback_place(sixel_planner_stage_t stage, int gpu_policy,
    sixel_planner_work_t const *work);

/* Record the cost of a unit placed by sixel_planner_feedback_place(). A
 * report for a working set the planner has since left is ignored. */
SIXEL_INTERNAL_API void
sixel_planner_feedback_report(sixel_planner_stage_t stage,
    sixel_planner_work_t const *work, sixel_planner_report_t const *report);

/* The shared device load window, for diagnostics. */
SIXEL_INTERNAL_API void
sixel_planner_feedback_load(double *load, int *windows, int *admitted);

/* Place a load-placed stage from an explicit device observation instead of
 * the process statistics. Tests use this to drive the window directly. */
SIXEL_INTERNAL_API sixel_planner_placement_t
sixel_planner_feedback_place_observed(sixel_planner_stage_t stage,
    int gpu_policy, unsigned long long busy_ns, unsigned long long wall_ns);

/* Bands one parallel encode job takes in the next frame: 1, 2 or 4. The
 * caller still clamps it to what is published and queued. */
SIXEL_INTERNAL_API int
sixel_planner_feedback_band_quantum(void);

/* Report one frame's summed job time over its bands; zero seconds marks a
 * failed frame or a missing clock and returns to single-band jobs. */
SIXEL_INTERNAL_API void
sixel_planner_feedback_report_bands(double seconds, int bands);

/* Forget every stage's history. Tests use this between scenarios. */
SIXEL_INTERNAL_API void
sixel_planner_feedback_reset(void);

/*
 * palette=auto: the planner chooses between frame and latest palette
 * behavior for one encoding session from paired completion intervals.
 * Unlike the device placements above, this history belongs to a session,
 * not to the process: the intervals it compares are those of one ordered
 * emission lane, and two concurrent sessions must not vote in each other's
 * probes. The session embeds the state and passes it to every call.
 */


/* Five ABBA blocks provide five local, order-balanced contrasts. Their
 * median tolerates two contaminated blocks; the MAD sets a relative noise
 * margin. The 3% floor admits modest stable gains while guarding against
 * the roughly 2% fixed-mode repeat variation.
 * Forty chosen frames bound retry latency; only decisive confirmations
 * double the interval, up to 320. These are heuristics, not confidence
 * intervals or promises about every workload. */
#define SIXEL_PLANNER_PALETTE_K 5
#define SIXEL_PLANNER_PALETTE_PROBE_FRAMES (4 * SIXEL_PLANNER_PALETTE_K)
#define SIXEL_PLANNER_PALETTE_M 40
#define SIXEL_PLANNER_PALETTE_MAX_INTERVAL 320
#define SIXEL_PLANNER_PALETTE_MARGIN 0.03

/* Only the ordered emission owner reads or changes this state. Preparation
 * receives a frozen mode, including predictable transitions within a probe. */
typedef struct sixel_planner_palette {
    double differences[SIXEL_PLANNER_PALETTE_K];
    double block[4];
    int waits[SIXEL_PLANNER_PALETTE_K];
    double measured;
    double mad;
    double margin;
    int count;
    int cursor;
    int step;
    int pairs;
    int elapsed;
    int reevaluate_interval;
    int evaluated;
    int chosen;
    int effective;
    int probe;
    unsigned int probes;
    unsigned int switches;
    unsigned int transitions;
    char const *decision;
} sixel_planner_palette_t;

SIXEL_INTERNAL_API void
sixel_planner_feedback_palette_init(sixel_planner_palette_t *state);
/* The wait is only max(0, palette_done - max(preprocess_done, emit_end)).
 * Preprocessing time alone must never trigger a latest probe. */
SIXEL_INTERNAL_API double
sixel_planner_feedback_palette_wait(double preprocess_done,
    double palette_done, double previous_emit_end);
/* Only the final probe completion needs a hold. Interior ABBA modes are
 * known before measuring the current interval, so preparation can overlap. */
SIXEL_INTERNAL_API int
sixel_planner_feedback_palette_boundary(
    sixel_planner_palette_t const *state, double wait);
SIXEL_INTERNAL_API int
sixel_planner_feedback_palette_next(sixel_planner_palette_t const *state);
/* Durations are inputs, allowing deterministic tests without a fake sleep.
 * An invalid/unavailable monotonic interval cannot influence a decision. */
SIXEL_INTERNAL_API void
sixel_planner_feedback_palette_observe(sixel_planner_palette_t *state,
    double interval, double wait);

#endif /* LIBSIXEL_PLANNER_FEEDBACK_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
