/* SPDX-License-Identifier: MIT */
int band_batch_hold(int, int, int);

int
test_schedule_0035_tail_short_queue(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return band_batch_hold(7, 1, 0);
}
