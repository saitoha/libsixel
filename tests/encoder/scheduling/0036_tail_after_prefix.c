/* SPDX-License-Identifier: MIT */
int band_batch_hold(int, int, int);

int
test_schedule_0036_tail_after_prefix(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return band_batch_hold(7, 8, 1);
}
