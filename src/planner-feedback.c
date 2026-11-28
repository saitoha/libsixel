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

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <string.h>

#include "planner-feedback.h"
#include "options.h"

/* A CPU chain below this never tries the device. On an M3 Max (Dawn over
 * Metal) the fastest WebGPU body chain, a 512 x 512 frame, took 4.3 ms: two
 * readbacks behind palette application and the body passes. */
#define SIXEL_PLANNER_CPU_FLOOR 0.004
/* Frames spent on one side before the CPU chain is measured again. */
#define SIXEL_PLANNER_SPAN 15
/* Device frames that finish first-use allocation and compilation before the
 * steady-state comparison applies. */
#define SIXEL_PLANNER_WARM_FRAMES 2
/* Consecutive device frames no faster than the CPU chain that return the
 * stage to the CPU. One slow frame is not a trend: device times of a
 * 1920 x 1080 frame spread from 6.7 to 10 ms around a CPU chain of 10 ms. */
#define SIXEL_PLANNER_SLOW_FRAMES 2

typedef struct sixel_planner_stage_state {
    sixel_planner_work_t work;
    int known;        /* work holds the current working set */
    int policy;       /* policy of the last placement */
    int frames;       /* >0 device frames left, <0 parked CPU frames */
    int warm;         /* device frames completed on this working set */
    int slow;         /* consecutive device frames no faster than the CPU */
    int cold;         /* the next CPU measurement is a first use */
    double cpu_seconds;
} sixel_planner_stage_state_t;

static sixel_planner_stage_state_t
    g_sixel_planner_stages[SIXEL_PLANNER_STAGE_COUNT];

/* Native GPU hosts and Emscripten provide the pthread mutex API, including
 * the synchronous stubs in a thread-disabled Wasm build. Without a GPU
 * backend no stage consults the planner concurrently. */
#if defined(HAVE_METAL) || defined(HAVE_VULKAN) || defined(HAVE_WEBGPU)
#include <pthread.h>

static pthread_mutex_t g_sixel_planner_lock = PTHREAD_MUTEX_INITIALIZER;

static void
sixel_planner_lock(void)
{
    (void)pthread_mutex_lock(&g_sixel_planner_lock);
}

static void
sixel_planner_unlock(void)
{
    (void)pthread_mutex_unlock(&g_sixel_planner_lock);
}
#else
static void
sixel_planner_lock(void)
{
}

static void
sixel_planner_unlock(void)
{
}
#endif

static int
sixel_planner_same_work(sixel_planner_work_t const *left,
    sixel_planner_work_t const *right)
{
    return left->width == right->width && left->height == right->height &&
        left->ncolors == right->ncolors;
}

/*
 * One frame-paced stage. Under AUTO the CPU chain is measured, then the
 * device carries the next SPAN frames while it stays faster; a CPU chain
 * below the floor parks the stage on the CPU for SPAN frames instead.
 * FORCE and OFFLOAD ask for the device to carry the work rather than for
 * the faster chain, so they measure nothing. A device failure parks the
 * stage on the CPU for SPAN frames under every policy.
 */
static sixel_planner_placement_t
sixel_planner_place_paced(sixel_planner_stage_state_t *state, int gpu_policy,
    sixel_planner_work_t const *work)
{
    if (!state->known || !sixel_planner_same_work(&state->work, work)) {
        memset(state, 0, sizeof(*state));
        state->work = *work;
        state->known = 1;
        /* The first emission of a working set pays for cold caches and
         * buffer growth: a 640 x 480 photograph measured 7.4 ms against a
         * steady 3.0 ms. Decide only from a warm measurement. */
        state->cold = 1;
    }
    state->policy = gpu_policy;
    if (state->frames < 0) {
        ++state->frames;
        return SIXEL_PLANNER_PLACE_CPU;
    }
    if (gpu_policy != SIXEL_GPU_POLICY_AUTO) {
        return SIXEL_PLANNER_PLACE_GPU;
    }
    if (state->frames == 0) {
        return SIXEL_PLANNER_PLACE_MEASURE_CPU;
    }
    --state->frames;
    return SIXEL_PLANNER_PLACE_GPU;
}

static void
sixel_planner_report_paced(sixel_planner_stage_state_t *state,
    sixel_planner_report_t const *report)
{
    if (report->placement == SIXEL_PLANNER_PLACE_MEASURE_CPU) {
        if (report->failed) {
            return;
        }
        if (state->cold) {
            /* Leaving frames at zero measures the next frame instead. */
            state->cold = 0;
            return;
        }
        state->cpu_seconds = report->seconds;
        state->slow = 0;
        state->frames = report->seconds >= SIXEL_PLANNER_CPU_FLOOR
            ? SIXEL_PLANNER_SPAN : -SIXEL_PLANNER_SPAN;
        return;
    }
    if (report->placement != SIXEL_PLANNER_PLACE_GPU) {
        return;
    }
    if (report->failed) {
        state->frames = -SIXEL_PLANNER_SPAN;
        return;
    }
    if (state->policy != SIXEL_GPU_POLICY_AUTO) {
        /* No comparison: the CPU chain is never measured. */
    } else if (state->warm < SIXEL_PLANNER_WARM_FRAMES) {
        ++state->warm;
    } else if (report->seconds < state->cpu_seconds) {
        state->slow = 0;
    } else if (++state->slow >= SIXEL_PLANNER_SLOW_FRAMES) {
        state->frames = -SIXEL_PLANNER_SPAN;
    }
}

sixel_planner_placement_t
sixel_planner_feedback_place(sixel_planner_stage_t stage, int gpu_policy,
    sixel_planner_work_t const *work)
{
    sixel_planner_placement_t placement;

    char const *pin;

    if ((int)stage < 0 || stage >= SIXEL_PLANNER_STAGE_COUNT ||
            work == NULL || gpu_policy == SIXEL_GPU_POLICY_OFF) {
        return SIXEL_PLANNER_PLACE_CPU;
    }
    /* Profiling distorts measured costs, so tests can pin the automatic
     * choice. A pinned device measures nothing, like OFFLOAD; an explicit
     * policy is never overridden. */
    if (gpu_policy == SIXEL_GPU_POLICY_AUTO) {
        pin = sixel_test_environment_gpu_headroom();
        if (pin != NULL && strcmp(pin, "cpu") == 0) {
            return SIXEL_PLANNER_PLACE_CPU;
        }
        if (pin != NULL && strcmp(pin, "gpu") == 0) {
            gpu_policy = SIXEL_GPU_POLICY_OFFLOAD;
        }
    }
    sixel_planner_lock();
    placement = sixel_planner_place_paced(&g_sixel_planner_stages[stage],
        gpu_policy, work);
    sixel_planner_unlock();
    return placement;
}

void
sixel_planner_feedback_report(sixel_planner_stage_t stage,
    sixel_planner_work_t const *work, sixel_planner_report_t const *report)
{
    sixel_planner_stage_state_t *state;

    if ((int)stage < 0 || stage >= SIXEL_PLANNER_STAGE_COUNT ||
            work == NULL || report == NULL) {
        return;
    }
    sixel_planner_lock();
    state = &g_sixel_planner_stages[stage];
    if (state->known && sixel_planner_same_work(&state->work, work)) {
        sixel_planner_report_paced(state, report);
    }
    sixel_planner_unlock();
}

void
sixel_planner_feedback_reset(void)
{
    sixel_planner_lock();
    memset(g_sixel_planner_stages, 0, sizeof(g_sixel_planner_stages));
    sixel_planner_unlock();
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
