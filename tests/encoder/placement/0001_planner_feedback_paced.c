/* SPDX-License-Identifier: MIT */
/* Drive the planner's frame-paced placement with synthetic costs. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <sixel.h>
#include "src/planner-feedback.h"

#define STAGE SIXEL_PLANNER_STAGE_WEBGPU_BODY

static sixel_planner_work_t const work = { 1024, 1024, 16 };

static sixel_planner_placement_t
place(int policy, sixel_planner_work_t const *unit)
{
    return sixel_planner_feedback_place(STAGE, policy, unit);
}

static void
report(sixel_planner_work_t const *unit, sixel_planner_placement_t placement,
    int failed, double seconds)
{
    sixel_planner_report_t result;

    result.placement = placement;
    result.failed = failed;
    result.seconds = seconds;
    sixel_planner_feedback_report(STAGE, unit, &result);
}

/* Place one frame and report it with the given chain times. */
static sixel_planner_placement_t
frame(int policy, double cpu, double gpu)
{
    sixel_planner_placement_t placement;

    placement = place(policy, &work);
    if (placement == SIXEL_PLANNER_PLACE_MEASURE_CPU) {
        report(&work, placement, 0, cpu);
    } else if (placement == SIXEL_PLANNER_PLACE_GPU) {
        report(&work, placement, 0, gpu);
    }
    return placement;
}

int
test_planner_feedback_paced(int argc, char **argv)
{
    static sixel_planner_work_t const other = { 640, 480, 16 };
    sixel_planner_placement_t placement;
    int i;

    (void)argc;
    (void)argv;
    sixel_planner_feedback_reset();
    if (place(SIXEL_GPU_POLICY_OFF, &work) != SIXEL_PLANNER_PLACE_CPU)
        return 1;
    /* The cold first measurement is discarded and repeated. */
    if (frame(SIXEL_GPU_POLICY_AUTO, 0.020, 0.0) !=
            SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 2;
    if (frame(SIXEL_GPU_POLICY_AUTO, 0.010, 0.0) !=
            SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 3;
    /* A warm chain above the floor admits the device for fifteen frames;
     * the first two device frames are warm-up and are not compared. */
    for (i = 0; i < 15; ++i) {
        placement = frame(SIXEL_GPU_POLICY_AUTO, 0.0, i < 2 ? 0.050 : 0.005);
        if (placement != SIXEL_PLANNER_PLACE_GPU)
            return 4;
    }
    if (frame(SIXEL_GPU_POLICY_AUTO, 0.010, 0.0) !=
            SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 5;
    /* One slow device frame is tolerated; two in a row park on the CPU. */
    if (frame(SIXEL_GPU_POLICY_AUTO, 0.0, 0.012) != SIXEL_PLANNER_PLACE_GPU ||
            frame(SIXEL_GPU_POLICY_AUTO, 0.0, 0.005) !=
                SIXEL_PLANNER_PLACE_GPU ||
            frame(SIXEL_GPU_POLICY_AUTO, 0.0, 0.012) !=
                SIXEL_PLANNER_PLACE_GPU ||
            frame(SIXEL_GPU_POLICY_AUTO, 0.0, 0.012) !=
                SIXEL_PLANNER_PLACE_GPU)
        return 6;
    for (i = 0; i < 15; ++i) {
        if (frame(SIXEL_GPU_POLICY_AUTO, 0.0, 0.0) != SIXEL_PLANNER_PLACE_CPU)
            return 7;
    }
    /* A warm chain below the floor keeps the CPU for fifteen frames. */
    if (frame(SIXEL_GPU_POLICY_AUTO, 0.003, 0.0) !=
            SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 8;
    for (i = 0; i < 15; ++i) {
        if (frame(SIXEL_GPU_POLICY_AUTO, 0.0, 0.0) != SIXEL_PLANNER_PLACE_CPU)
            return 9;
    }
    if (place(SIXEL_GPU_POLICY_AUTO, &work) != SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 10;
    /* A report for a working set the planner has left changes nothing,
     * and a new working set starts cold. */
    if (place(SIXEL_GPU_POLICY_AUTO, &other) !=
            SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 11;
    report(&work, SIXEL_PLANNER_PLACE_MEASURE_CPU, 0, 0.010);
    report(&other, SIXEL_PLANNER_PLACE_MEASURE_CPU, 0, 0.010);
    if (place(SIXEL_GPU_POLICY_AUTO, &other) !=
            SIXEL_PLANNER_PLACE_MEASURE_CPU)
        return 12;
    /* FORCE measures nothing and ignores slow frames, but a device
     * failure parks it on the CPU for fifteen frames. */
    sixel_planner_feedback_reset();
    for (i = 0; i < 20; ++i) {
        if (frame(SIXEL_GPU_POLICY_FORCE, 0.0, 1.0) != SIXEL_PLANNER_PLACE_GPU)
            return 13;
    }
    report(&work, SIXEL_PLANNER_PLACE_GPU, 1, 0.0);
    for (i = 0; i < 15; ++i) {
        if (place(SIXEL_GPU_POLICY_FORCE, &work) != SIXEL_PLANNER_PLACE_CPU)
            return 14;
    }
    if (place(SIXEL_GPU_POLICY_OFFLOAD, &work) != SIXEL_PLANNER_PLACE_GPU)
        return 15;
    sixel_planner_feedback_reset();
    return 0;
}

#undef STAGE
