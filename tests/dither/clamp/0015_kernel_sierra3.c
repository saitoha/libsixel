/* SPDX-License-Identifier: MIT */
#include <stdlib.h>
#include "../../_support/processing/dither/clamp/clamp_test_common.h"
int
test_clamp_0015(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (clamp_test_kernel(7) != EXIT_SUCCESS)
        return EXIT_FAILURE;
    return clamp_test_kernel(20);
}
