/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "tests/_support/lso2-gpu/fixture.h"
#include "tests/_support/lso2-gpu/expected.h"
#if defined(HAVE_METAL)
#include "src/dither-policy-lso2-metal-8bit.h"
#endif

/* Prepare, run and destroy one plan per frame, as playback does. Only the
 * first plan may request residency for the reused state planes. */
int
test_lso2_gpu_residency_reuse(int argc, char **argv)
{
#if defined(HAVE_METAL)
    lso2_gpu_fixture_t f;
    unsigned int requests;
    int outcome;
    int frame;

    (void)argc;
    (void)argv;
    requests = 0;
    for (frame = 0; frame < 3; ++frame) {
        outcome = lso2_gpu_fixture_open(&f, 1);
        if (outcome != 0) goto end;
        outcome = 1;
        LSO2_GPU_CHECK(lso2_gpu_fixture_prepare(&f) == SIXEL_OK);
        LSO2_GPU_CHECK(lso2_gpu_fixture_run(&f) == SIXEL_OK);
        LSO2_GPU_CHECK(memcmp(f.image->indexes, lso2_gpu_expected_standard,
            LSO2_GPU_PIXELS) == 0);
        lso2_gpu_fixture_close(&f);
        if (frame == 0) {
            requests = sixel_lso2_metal_8bit_residency_requests();
            /* Other devices and older systems have no residency sets. */
            if (requests == 0) return 77;
        }
        if (sixel_lso2_metal_8bit_residency_requests() != requests) {
            fprintf(stderr, "frame %d requested residency again\n", frame);
            return 1;
        }
    }
    return 0;
end:
    lso2_gpu_fixture_close(&f);
    return outcome;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
