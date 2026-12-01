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

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "planner-feedback.h"
#include "encoder-band-schedule.h"
#include "gpu-statistics.h"
#include "options.h"
#include "threading.h"
#include "timer.h"

#if SIXEL_ENABLE_THREADS && defined(SIXEL_THREADING_WIN32)
#define SIXEL_PLANNER_WIN32_LOCK 1
#elif SIXEL_ENABLE_THREADS || defined(HAVE_METAL) || defined(HAVE_VULKAN) || \
    defined(HAVE_WEBGPU)
#include <pthread.h>
#include "pthread-once.h"
#define SIXEL_PLANNER_PTHREAD_LOCK 1
#endif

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

/* Concurrent CPU encodes also share the band scheduler. The lock is needed
 * independently of GPU support whenever the CPU band workers are enabled. */
#if defined(SIXEL_PLANNER_WIN32_LOCK)
static SRWLOCK g_sixel_planner_lock = SRWLOCK_INIT;
#elif defined(SIXEL_PLANNER_PTHREAD_LOCK)
static pthread_mutex_t g_sixel_planner_lock;
SIXEL_PTHREAD_ONCE_DECLARE(g_sixel_planner_once);

static void
sixel_planner_lock_init(void)
{
    /* Some pthread headers use partial aggregate initializers for mutexes.
     * Initialize through the API so strict builds use the same lock. */
    if (pthread_mutex_init(&g_sixel_planner_lock, NULL) != 0) {
        abort();
    }
}
#endif

static void
sixel_planner_lock(void)
{
#if defined(SIXEL_PLANNER_WIN32_LOCK)
    AcquireSRWLockExclusive(&g_sixel_planner_lock);
#elif defined(SIXEL_PLANNER_PTHREAD_LOCK)
    if (pthread_once(&g_sixel_planner_once, sixel_planner_lock_init) != 0 ||
            pthread_mutex_lock(&g_sixel_planner_lock) != 0) {
        abort();
    }
#endif
}

static void
sixel_planner_unlock(void)
{
#if defined(SIXEL_PLANNER_WIN32_LOCK)
    ReleaseSRWLockExclusive(&g_sixel_planner_lock);
#elif defined(SIXEL_PLANNER_PTHREAD_LOCK)
    if (pthread_mutex_unlock(&g_sixel_planner_lock) != 0) {
        abort();
    }
#endif
}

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

void
sixel_planner_feedback_palette_init(sixel_planner_palette_t *state)
{
    memset(state, 0, sizeof(*state));
    state->reevaluate_interval = SIXEL_PLANNER_PALETTE_M;
    state->decision = "warmup";
}

double
sixel_planner_feedback_palette_wait(double preprocess_done,
    double palette_done, double previous_emit_end)
{
    double ready;

    ready = preprocess_done > previous_emit_end
        ? preprocess_done : previous_emit_end;
    return palette_done > ready && ready > 0.0
        ? palette_done - ready : 0.0;
}

static double
sixel_planner_palette_median(double const *values)
{
    double sorted[SIXEL_PLANNER_PALETTE_K];
    double value;
    int i;
    int j;

    memcpy(sorted, values, sizeof(sorted));
    for (i = 1; i < SIXEL_PLANNER_PALETTE_K; ++i) {
        value = sorted[i];
        for (j = i; j > 0 && sorted[j - 1] > value; --j) {
            sorted[j] = sorted[j - 1];
        }
        sorted[j] = value;
    }
    return sorted[SIXEL_PLANNER_PALETTE_K / 2];
}

/* A is the incumbent, B the challenger. Opposite adjacent-pair orders
 * reduce content-trend bias without comparing separated content windows. */
static int
sixel_planner_palette_mode(sixel_planner_palette_t const *state, int step)
{
    return state->chosen ^ (step % 4 == 1 || step % 4 == 2);
}

int
sixel_planner_feedback_palette_next(sixel_planner_palette_t const *state)
{
    return state->probe
        ? sixel_planner_palette_mode(state, state->step + 1) : state->chosen;
}

int
sixel_planner_feedback_palette_boundary(
    sixel_planner_palette_t const *state, double wait)
{
    (void)wait;
    return state->probe &&
        state->step + 1 == SIXEL_PLANNER_PALETTE_PROBE_FRAMES;
}

static void
sixel_planner_palette_decide(sixel_planner_palette_t *state)
{
    double deviations[SIXEL_PLANNER_PALETTE_K];
    int i;

    state->decision = "uncertain";
    if (state->pairs == SIXEL_PLANNER_PALETTE_K) {
        state->measured = sixel_planner_palette_median(state->differences);
        for (i = 0; i < SIXEL_PLANNER_PALETTE_K; ++i) {
            deviations[i] = fabs(state->differences[i] - state->measured);
        }
        state->mad = sixel_planner_palette_median(deviations);
        state->margin = SIXEL_PLANNER_PALETTE_MARGIN + 2.0 * state->mad;
        if (state->measured > state->margin) {
            state->chosen = !state->chosen;
            state->reevaluate_interval = SIXEL_PLANNER_PALETTE_M;
            ++state->switches;
            state->decision = state->chosen ? "switch-latest" : "switch-frame";
        } else if (state->measured < -state->margin) {
            state->decision = state->chosen ? "keep-latest" : "keep-frame";
            if (state->evaluated && state->reevaluate_interval <
                    SIXEL_PLANNER_PALETTE_MAX_INTERVAL) {
                state->reevaluate_interval *= 2;
            }
        }
    }
    state->probe = 0;
    state->evaluated = 1;
    state->elapsed = 0;
    state->count = 0;
    state->cursor = 0;
}

void
sixel_planner_feedback_palette_observe(sixel_planner_palette_t *state,
    double interval, double wait)
{
    double first;
    double second;
    int i;
    int waiting;
    int next;

    state->decision = "sample";
    if (state->probe) {
        /* Even invalid clocks advance the preannounced schedule. A block
         * containing one cannot vote, and an incomplete probe cannot decide
         * or back off. No speculative job depends on clock validity. */
        state->block[state->step % 4] = interval;
        if (state->step % 4 == 3) {
            for (i = 0; i < 4; ++i) {
                if (!(state->block[i] > 0.0) || !isfinite(state->block[i])) {
                    break;
                }
            }
            if (i == 4) {
                /* Scale each pair before division to avoid overflow. Each
                 * signed contrast is 2*(A-B)/(A+B); averaging AB and BA
                 * balances order and keeps all comparisons dimensionless. */
                first = state->block[0] / fmax(state->block[0],
                    state->block[1]);
                second = state->block[1] / fmax(state->block[0],
                    state->block[1]);
                state->differences[state->pairs] =
                    (first - second) / (first + second);
                first = state->block[3] / fmax(state->block[3],
                    state->block[2]);
                second = state->block[2] / fmax(state->block[3],
                    state->block[2]);
                state->differences[state->pairs++] +=
                    (first - second) / (first + second);
            }
        }
        ++state->step;
        if (state->step == SIXEL_PLANNER_PALETTE_PROBE_FRAMES) {
            sixel_planner_palette_decide(state);
        }
        next = state->probe
            ? sixel_planner_palette_mode(state, state->step) : state->chosen;
        state->transitions += state->effective != next;
        state->effective = next;
        return;
    }
    if (!(interval > 0.0) || !isfinite(interval)) {
        state->decision = "clock-unavailable";
        return;
    }
    state->waits[state->cursor] = wait > 0.0;
    state->cursor = (state->cursor + 1) % SIXEL_PLANNER_PALETTE_K;
    if (state->count < SIXEL_PLANNER_PALETTE_K) {
        ++state->count;
    }
    /* Saturate on long sessions while waiting for a usable frame window. */
    if (state->elapsed < state->reevaluate_interval) {
        ++state->elapsed;
    }
    if (state->count < SIXEL_PLANNER_PALETTE_K ||
            (state->evaluated &&
             state->elapsed < state->reevaluate_interval)) {
        return;
    }
    waiting = 0;
    for (i = 0; i < SIXEL_PLANNER_PALETTE_K; ++i) {
        waiting |= state->waits[i];
    }
    if (!state->chosen && !waiting) {
        state->decision = "skip-no-wait";
        /* No critical palette wait decisively rules out useful overlap.
         * Keep the initial window rolling until the first wait appears. */
        if (state->evaluated && state->reevaluate_interval <
                SIXEL_PLANNER_PALETTE_MAX_INTERVAL) {
            state->reevaluate_interval *= 2;
        }
        state->elapsed = 0;
        return;
    }
    state->probe = 1;
    ++state->probes;
    state->step = 0;
    state->pairs = 0;
    state->measured = state->mad = state->margin = 0.0;
    state->decision = "probe-paired";
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
