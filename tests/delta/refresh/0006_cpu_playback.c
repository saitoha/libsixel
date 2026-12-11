/* SPDX-License-Identifier: MIT */
#include <string.h>

int test_delta_refresh(int mode);

int
test_refresh_0006(int argc, char **argv)
{
    return test_delta_refresh(argc > 1 &&
        strcmp(argv[1], "mixed-clustering") == 0 ? 11 : 6);
}
