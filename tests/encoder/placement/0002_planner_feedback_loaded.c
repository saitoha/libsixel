/* SPDX-License-Identifier: MIT */
/* Drive the planner's shared device-load window with synthetic loads. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <sixel.h>
#include "src/planner-feedback.h"

static unsigned long long loaded_busy;
static unsigned long long loaded_wall;

/* One observation from each load-placed stage per frame; returns the
 * number of those stages placed on the device. Every frame must place a
 * prefix of the stage order, so stages never disagree about the load. */
static int
loaded_frame(int policy, unsigned long long busy_step)
{
    int stage;
    int gpu;
    int count;
    int previous;

    count = 0;
    previous = 1;
    for (stage = SIXEL_PLANNER_STAGE_VULKAN_BODY_SPELL;
            stage < SIXEL_PLANNER_STAGE_COUNT; ++stage) {
        loaded_busy += busy_step / 3ULL;
        loaded_wall += 10000000ULL / 3ULL;
        gpu = sixel_planner_feedback_place_observed(
            (sixel_planner_stage_t)stage, policy, loaded_busy, loaded_wall) ==
            SIXEL_PLANNER_PLACE_GPU;
        if (gpu && !previous)
            return -1;
        previous = gpu;
        count += gpu;
    }
    return count;
}

/* Run frames at one load until the admitted count changes or n frames
 * pass; returns the count of device stages in the last frame. */
static int
loaded_run(int policy, unsigned long long busy_step, int n)
{
    int count;
    int i;

    count = 0;
    for (i = 0; i < n; ++i) {
        count = loaded_frame(policy, busy_step);
        if (count < 0)
            return -1;
    }
    return count;
}

int
test_planner_feedback_loaded(int argc, char **argv)
{
    double load;
    int windows;
    int admitted;
    int count;
    int i;

    (void)argc;
    (void)argv;
    sixel_planner_feedback_reset();
    loaded_busy = 0;
    loaded_wall = 1000000000ULL;
    if (sixel_planner_feedback_place_observed(
            SIXEL_PLANNER_STAGE_VULKAN_SAMPLE, SIXEL_GPU_POLICY_OFF,
            loaded_busy, loaded_wall) != SIXEL_PLANNER_PLACE_CPU)
        return 1;
    if (sixel_planner_feedback_place_observed(
            SIXEL_PLANNER_STAGE_VULKAN_HECKBERT, SIXEL_GPU_POLICY_OFFLOAD,
            loaded_busy, loaded_wall) != SIXEL_PLANNER_PLACE_GPU)
        return 2;
    /* A paced stage is not placed from an observation. */
    if (sixel_planner_feedback_place_observed(
            SIXEL_PLANNER_STAGE_WEBGPU_BODY, SIXEL_GPU_POLICY_OFFLOAD,
            loaded_busy, loaded_wall) != SIXEL_PLANNER_PLACE_CPU)
        return 3;
    /* An idle device admits one stage per window, in stage order, from
     * the second window on. Eight observations span about 27 ms. */
    if (loaded_run(SIXEL_GPU_POLICY_AUTO, 2000000ULL, 1) != 0)
        return 4;
    sixel_planner_feedback_load(&load, &windows, &admitted);
    if (windows != 0 || admitted != 0)
        return 5;
    for (i = 1; i <= 3; ++i) {
        count = loaded_run(SIXEL_GPU_POLICY_AUTO, 2000000ULL, 3);
        sixel_planner_feedback_load(&load, &windows, &admitted);
        if (count < 0 || admitted != (windows >= 2 ? windows - 1 : 0))
            return 6;
    }
    count = loaded_run(SIXEL_GPU_POLICY_AUTO, 2000000ULL, 12);
    sixel_planner_feedback_load(&load, &windows, &admitted);
    if (count != 3 || admitted != 3)
        return 7;
    /* A loaded_busy device sends the last admitted stage back first, one per
     * window, never every stage at once. */
    count = loaded_run(SIXEL_GPU_POLICY_AUTO, 9500000ULL, 3);
    if (count < 2)
        return 8;
    count = loaded_run(SIXEL_GPU_POLICY_AUTO, 9500000ULL, 30);
    sixel_planner_feedback_load(&load, &windows, &admitted);
    if (count != 0 || admitted != 0 || !(load > 0.70))
        return 9;
    /* A repeated or earlier clock reading is not an observation and must
     * not restart the window. */
    sixel_planner_feedback_load(&load, &windows, &admitted);
    i = windows;
    (void)sixel_planner_feedback_place_observed(
        SIXEL_PLANNER_STAGE_VULKAN_SAMPLE, SIXEL_GPU_POLICY_AUTO,
        loaded_busy, loaded_wall);
    (void)sixel_planner_feedback_place_observed(
        SIXEL_PLANNER_STAGE_VULKAN_SAMPLE, SIXEL_GPU_POLICY_AUTO,
        loaded_busy, loaded_wall - 1ULL);
    sixel_planner_feedback_load(&load, &windows, &admitted);
    if (windows != i)
        return 10;
    /* OFF on one stage leaves the shared window alone. */
    (void)sixel_planner_feedback_place_observed(
        SIXEL_PLANNER_STAGE_VULKAN_BODY_SPELL, SIXEL_GPU_POLICY_OFF,
        loaded_busy, loaded_wall + 1ULL);
    sixel_planner_feedback_load(&load, &windows, &admitted);
    if (windows != i)
        return 11;
    sixel_planner_feedback_reset();
    return 0;
}
