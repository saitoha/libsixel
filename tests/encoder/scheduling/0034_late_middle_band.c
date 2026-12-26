/* SPDX-License-Identifier: MIT */
int band_batch_late(int);

int
test_schedule_0034_late_middle_band(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return band_batch_late(7);
}
