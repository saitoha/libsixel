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
#include "encoder-band-schedule.h"
#include "gpu-statistics.h"
#include "options.h"
#include "timer.h"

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

/*
 * Load-placed stages share one window over the device's busy time, so they
 * cannot reach opposite conclusions from the same load. Spare time admits
 * them one window at a time in stage order and a busy device sends back the
 * last admitted first, instead of moving every stage at once and pushing
 * the load straight across the other threshold.
 *
 * The order puts first the stage that removes the most CPU work for the
 * least device work: body spelling reuses the spans already composed on
 * the device and spares every encode worker its emission, whereas the
 * sample scan and the Heckbert solve add device passes of their own.
 */
static sixel_gpu_headroom_t g_sixel_planner_load;
static int g_sixel_planner_admitted;

/* Parallel band admission: how many published bands one encode job takes. */
static sixel_band_schedule_t g_sixel_planner_bands;

#define SIXEL_PLANNER_LOAD_FIRST SIXEL_PLANNER_STAGE_VULKAN_BODY_SPELL
#define SIXEL_PLANNER_LOAD_STAGES \
    (SIXEL_PLANNER_STAGE_COUNT - SIXEL_PLANNER_LOAD_FIRST)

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

static int
sixel_planner_stage_is_loaded(sixel_planner_stage_t stage)
{
    return stage >= SIXEL_PLANNER_LOAD_FIRST &&
        stage < SIXEL_PLANNER_STAGE_COUNT;
}

/* Called with the lock held. busy_ns and wall_ns are a device observation;
 * available is zero when the device has published no statistics. */
static sixel_planner_placement_t
sixel_planner_place_loaded(sixel_planner_stage_t stage, int gpu_policy,
    int available, unsigned long long busy_ns, unsigned long long wall_ns)
{
    sixel_gpu_headroom_t *load;
    int windows;

    /* OFFLOAD asks for the device to carry the work even while it is busy,
     * so the load never sends a stage back to the CPU. */
    if (gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) {
        return SIXEL_PLANNER_PLACE_GPU;
    }
    load = &g_sixel_planner_load;
    if (!available) {
        memset(load, 0, sizeof(*load));
        g_sixel_planner_admitted = 0;
        return SIXEL_PLANNER_PLACE_CPU;
    }
    /* Several stages observe the device within one frame. An observation
     * no later than the previous one adds nothing, and must not restart
     * the window as a clock step backwards would. */
    if (load->last_wall_ns == 0 || wall_ns > load->last_wall_ns) {
        windows = load->windows;
        (void)sixel_gpu_headroom_step(load, SIXEL_GPU_POLICY_AUTO,
            busy_ns, wall_ns);
        if (load->windows == 0) {
            g_sixel_planner_admitted = 0;
        } else if (load->windows != windows) {
            /* Round the thresholds to the precision of the stored load,
             * as the single-stage rule does. */
            if (load->windows >= 2 && load->load < 0.50) {
                if (g_sixel_planner_admitted < SIXEL_PLANNER_LOAD_STAGES)
                    ++g_sixel_planner_admitted;
            } else if (load->load > (double)0.70) {
                if (g_sixel_planner_admitted > 0)
                    --g_sixel_planner_admitted;
            }
        }
    }
    return (int)(stage - SIXEL_PLANNER_LOAD_FIRST) < g_sixel_planner_admitted
        ? SIXEL_PLANNER_PLACE_GPU : SIXEL_PLANNER_PLACE_CPU;
}

/* Profiling distorts measured costs and wall-time windows, so tests can
 * pin the automatic choice. Returns -1 when nothing is pinned. A paced
 * stage pins only AUTO; a load-placed stage also pins FORCE, which keeps
 * its load check. OFF and OFFLOAD are never overridden. */
static int
sixel_planner_pin(sixel_planner_stage_t stage, int gpu_policy)
{
    char const *pin;

    if (gpu_policy != SIXEL_GPU_POLICY_AUTO &&
            !(gpu_policy == SIXEL_GPU_POLICY_FORCE &&
              sixel_planner_stage_is_loaded(stage))) {
        return -1;
    }
    pin = sixel_test_environment_gpu_headroom();
    if (pin != NULL && strcmp(pin, "gpu") == 0) {
        return 1;
    }
    if (pin != NULL && strcmp(pin, "cpu") == 0) {
        return 0;
    }
    return -1;
}

static sixel_planner_placement_t
sixel_planner_place_from(sixel_planner_stage_t stage, int gpu_policy,
    sixel_planner_work_t const *work, int observed,
    unsigned long long busy_ns, unsigned long long wall_ns)
{
    sixel_planner_placement_t placement;
    sixel_gpu_statistics_t statistics;
    int pinned;
    int available;

    if ((int)stage < 0 || stage >= SIXEL_PLANNER_STAGE_COUNT ||
            gpu_policy == SIXEL_GPU_POLICY_OFF ||
            (!sixel_planner_stage_is_loaded(stage) && work == NULL)) {
        return SIXEL_PLANNER_PLACE_CPU;
    }
    pinned = sixel_planner_pin(stage, gpu_policy);
    if (pinned == 0) {
        return SIXEL_PLANNER_PLACE_CPU;
    }
    if (pinned == 1) {
        if (sixel_planner_stage_is_loaded(stage)) {
            return SIXEL_PLANNER_PLACE_GPU;
        }
        /* A pinned device measures nothing, like OFFLOAD. */
        gpu_policy = SIXEL_GPU_POLICY_OFFLOAD;
    }
    available = 1;
    if (sixel_planner_stage_is_loaded(stage) && !observed) {
        /* Missing statistics keep the stage on the CPU. */
        memset(&statistics, 0, sizeof(statistics));
        available = sixel_gpu_get_statistics(&statistics) == SIXEL_OK &&
            statistics.available &&
            strcmp(statistics.backend, "vulkan") == 0;
        busy_ns = statistics.busy_nanoseconds;
        wall_ns = (unsigned long long)(sixel_timer_monotonic() * 1e9);
    }
    sixel_planner_lock();
    if (sixel_planner_stage_is_loaded(stage)) {
        placement = sixel_planner_place_loaded(stage, gpu_policy,
            available, busy_ns, wall_ns);
    } else {
        placement = sixel_planner_place_paced(
            &g_sixel_planner_stages[stage], gpu_policy, work);
    }
    sixel_planner_unlock();
    return placement;
}

sixel_planner_placement_t
sixel_planner_feedback_place(sixel_planner_stage_t stage, int gpu_policy,
    sixel_planner_work_t const *work)
{
    return sixel_planner_place_from(stage, gpu_policy, work, 0, 0, 0);
}

sixel_planner_placement_t
sixel_planner_feedback_place_observed(sixel_planner_stage_t stage,
    int gpu_policy, unsigned long long busy_ns, unsigned long long wall_ns)
{
    if (!sixel_planner_stage_is_loaded(stage)) {
        return SIXEL_PLANNER_PLACE_CPU;
    }
    return sixel_planner_place_from(stage, gpu_policy, NULL, 1,
        busy_ns, wall_ns);
}

void
sixel_planner_feedback_load(double *load, int *windows, int *admitted)
{
    sixel_planner_lock();
    if (load != NULL) *load = g_sixel_planner_load.load;
    if (windows != NULL) *windows = g_sixel_planner_load.windows;
    if (admitted != NULL) *admitted = g_sixel_planner_admitted;
    sixel_planner_unlock();
}

void
sixel_planner_feedback_report(sixel_planner_stage_t stage,
    sixel_planner_work_t const *work, sixel_planner_report_t const *report)
{
    sixel_planner_stage_state_t *state;

    if ((int)stage < 0 || stage >= SIXEL_PLANNER_STAGE_COUNT ||
            sixel_planner_stage_is_loaded(stage) ||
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
sixel_band_schedule_observe(sixel_band_schedule_t *schedule,
    double seconds, int bands)
{
    double sample;
    double target;
    int desired;

    target = 0.000200;
    if (!(seconds > 0.0) || seconds > 60.0 || bands < 1) {
        schedule->seconds_per_band = 0.0;
        schedule->quantum = 1;
        schedule->light_frames = 0;
        return;
    }
    sample = seconds / bands;
    if (!(schedule->seconds_per_band > 0.0)) {
        schedule->seconds_per_band = sample;
    } else {
        schedule->seconds_per_band +=
            (sample - schedule->seconds_per_band) * 0.25;
    }
    if (schedule->quantum < 1) schedule->quantum = 1;
    /* A sudden expensive scene shrinks immediately. Expansion requires two
     * light observations and headroom, so alternating costs do not chatter. */
    desired = schedule->quantum;
    while (desired > 1 && (sample * desired > target * 1.2 ||
            schedule->seconds_per_band * desired > target)) {
        desired /= 2;
    }
    if (desired < schedule->quantum) {
        schedule->quantum = desired;
        schedule->light_frames = 0;
    } else if (desired < 4 &&
            sample * (desired * 2) < target * 0.8 &&
            schedule->seconds_per_band * (desired * 2) < target * 0.8) {
        if (++schedule->light_frames == 2) {
            schedule->quantum *= 2;
            schedule->light_frames = 0;
        }
    } else {
        schedule->light_frames = 0;
    }
}

int
sixel_planner_feedback_band_quantum(void)
{
    int quantum;

    sixel_planner_lock();
    quantum = g_sixel_planner_bands.quantum;
    sixel_planner_unlock();
    return quantum;
}

void
sixel_planner_feedback_report_bands(double seconds, int bands)
{
    sixel_planner_lock();
    sixel_band_schedule_observe(&g_sixel_planner_bands, seconds, bands);
    sixel_planner_unlock();
}

void
sixel_planner_feedback_reset(void)
{
    sixel_planner_lock();
    memset(g_sixel_planner_stages, 0, sizeof(g_sixel_planner_stages));
    memset(&g_sixel_planner_load, 0, sizeof(g_sixel_planner_load));
    g_sixel_planner_admitted = 0;
    memset(&g_sixel_planner_bands, 0, sizeof(g_sixel_planner_bands));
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
