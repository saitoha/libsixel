/* SPDX-License-Identifier: MIT */
/* The planner keeps one band history for every parallel encoder core. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <sixel.h>
#include "src/planner-feedback.h"

int
test_planner_feedback_bands(int argc, char **argv)
{
    int i;

    (void)argc;
    (void)argv;
    sixel_planner_feedback_reset();
    if (sixel_planner_feedback_band_quantum() > 1)
        return 1;
    /* Light frames from any core widen the jobs every core takes next. */
    for (i = 0; i < 4; ++i)
        sixel_planner_feedback_report_bands(0.00032, 16);
    if (sixel_planner_feedback_band_quantum() != 4)
        return 2;
    /* An expensive frame shrinks them at once. */
    sixel_planner_feedback_report_bands(0.016, 16);
    if (sixel_planner_feedback_band_quantum() != 1)
        return 3;
    /* A frame that did not complete clears the history, so light frames
     * widen the jobs again as from a cold start. */
    sixel_planner_feedback_report_bands(0.0, 0);
    for (i = 0; i < 4; ++i)
        sixel_planner_feedback_report_bands(0.00032, 16);
    if (sixel_planner_feedback_band_quantum() != 4)
        return 4;
    /* A frame that did not complete returns to single-band jobs. */
    sixel_planner_feedback_report_bands(0.0, 0);
    if (sixel_planner_feedback_band_quantum() != 1)
        return 5;
    sixel_planner_feedback_reset();
    return 0;
}
