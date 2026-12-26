/* SPDX-License-Identifier: MIT */
int lso2_gpu_playback_byte_weight(void);

int
test_lso2_gpu_byte_weight_playback(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return lso2_gpu_playback_byte_weight();
}
