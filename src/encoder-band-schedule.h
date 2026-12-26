/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_ENCODER_BAND_SCHEDULE_H
#define LIBSIXEL_ENCODER_BAND_SCHEDULE_H

#include <sixel.h>

/* The planner owns this history, independently of the thread pool and of
 * any one encoder core. The target bounds one job's estimated work; it is
 * not a video frame-rate assumption. Invalid clocks and failed frames return
 * to single-band admission. A core keeps only the quantum the planner gave
 * it for the current frame. */
typedef struct sixel_band_schedule {
    double seconds_per_band;
    int quantum;
    int light_frames;
} sixel_band_schedule_t;

/* Fold one frame's encode time into the history. The planner owns the
 * history that the encoder consults; see planner-feedback.h. */
SIXEL_INTERNAL_API void
sixel_band_schedule_observe(sixel_band_schedule_t *schedule,
    double seconds, int bands);

/* Serial library amalgamations have no worker queue. The scheduling
 * tests exercise the arithmetic independently of worker availability. */
#if SIXEL_ENABLE_THREADS || !defined(SIXEL_AMALGAMATION) || \
    defined(BUILD_TEST_RUNNER)
static inline int
sixel_band_schedule_span(sixel_band_schedule_t const *schedule,
    int ready, int remaining, int workers, int queue_bands)
{
    int span;

    span = schedule->quantum;
    if (span != 2 && span != 4) span = 1;
    /* Never hold published bands for a future producer callback. At the tail,
     * retain at least one job per worker instead of stranding available CPUs.
     * Division avoids overflow for large explicit worker reservations. */
    while (span > 1 && (span > ready || span > queue_bands ||
            remaining / span < workers)) {
        span /= 2;
    }
    return span;
}
#endif

#endif
