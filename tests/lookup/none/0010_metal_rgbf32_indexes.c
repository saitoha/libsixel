/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <stdio.h>
#include <string.h>

#include "src/gpu-palette.h"

int
test_none_metal_rgbf32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static float const palette[] = {
        -0.125f, 0.0f, 0.0f,
        -0.1240234375f, 0.0f, 0.0f,
        1.0f, 0.0f, 0.0f,
        1.25f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0x1.000002p+0f, 0.0f,
    };
    static float const pixels[] = {
        -0.125f, 0.0f, 0.0f,
        -0.1240234375f, 0.0f, 0.0f,
        -0.12451171875f, 0.0f, 0.0f,
        1.2f, 0.0f, 0.0f,
        1.0f, 0x1.000002p+0f, 0.0f,
        FLT_MAX, 0.0f, 0.0f,
    };
    static sixel_index_t const expected[] = { 0, 1, 0, 3, 5, 0 };
    sixel_index_t indexes[sizeof(expected)];
    sixel_gpu_palette_request_t request;
    size_t i;

    if (!sixel_gpu_palette_metal_rgbf32_is_available()) {
        return 77;
    }
    if (argc == 2 && strcmp(argv[1], "--probe") == 0) {
        return 0;
    }

    /* Two colors fit inside one byte step. The midpoint is an exact tie,
     * the fifth query differs only in FP64, and the last overflows FP32. */
    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.dest = indexes;
    request.pixels = (unsigned char const *)pixels;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.width = (int)sizeof(expected);
    request.height = 1;
    request.pixel_count = sizeof(expected);
    request.palette_float = palette;
    request.palette_float_size = sizeof(palette);
    request.palette_float_depth = 3 * (int)sizeof(float);
    request.ncolors = (int)(sizeof(palette) / (3U * sizeof(float)));
    request.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    request.lut_policy = SIXEL_LUT_POLICY_NONE;
    if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        return 1;
    }
    for (i = 0; i < sizeof(expected); ++i) {
        if (indexes[i] != expected[i]) {
            fprintf(stderr, "index %u: expected %u, got %u\n",
                    (unsigned int)i, (unsigned int)expected[i],
                    (unsigned int)indexes[i]);
            return 1;
        }
    }
    return 0;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
