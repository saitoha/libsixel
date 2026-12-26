/* SPDX-License-Identifier: MIT */
int band_batch_late(int);

int
test_schedule_0033_late_first_band(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return band_batch_late(0);
}
