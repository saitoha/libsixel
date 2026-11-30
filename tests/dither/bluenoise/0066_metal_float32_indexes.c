/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "src/dither.h"
#include "src/gpu-palette.h"
#include "src/palette.h"

#if defined(HAVE_METAL)
static int
test_blue_indexes(int lut_policy)
{
    enum { width = 67, height = 66, count = width * height };
    enum { map_width = width - 1, map_height = height - 1 };
    static float const palette[] = {
        0.5f, 0.25f, -0.125f,
        0x1.000002p-1f, 0.25f, -0.125f,
        0x1.000002p-1f, 0.25f, -0.125f,
        1.25f, -0.25f, 0.75f,
        -0.5f, 0.0f, 0.0f,
    };
    static float const samples[][3] = {
        { 0.5f, 0.25f, -0.125f },
        { 0x1.000002p-1f, 0.25f, -0.125f },
        { 1.2f, -0.25f, 0.75f },
        { -0.4f, 0.0f, 0.0f },
        { FLT_MAX, 0.0f, 0.0f },
    };
    static int const policies[] = {
        SIXEL_GPU_POLICY_OFF, SIXEL_GPU_POLICY_OFF, SIXEL_GPU_POLICY_FORCE
    };
    sixel_dither_t *dither;
    sixel_allocator_t *allocator;
    sixel_palette_float32_entries_request_t entries;
    unsigned char bytes[15] = { 0 };
    unsigned char *gradient;
    sixel_index_t *indexes[3] = { NULL, NULL, NULL };
    float pixels[3 * count];
    unsigned int i, c, pass;
    SIXELSTATUS status;
    int result;

    allocator = NULL;
    dither = NULL;
    gradient = NULL;
    result = 1;
    status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
    if (status != SIXEL_OK) return 1;
    if (sixel_dither_new(&dither, 5, allocator) != SIXEL_OK) goto end;
    sixel_dither_set_palette(dither, bytes);
    sixel_dither_set_diffusion_type(dither, SIXEL_DIFFUSE_BLUENOISE_DITHER);
    sixel_dither_set_lut_policy(dither, lut_policy);
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_RGBFLOAT32);
    dither->prefer_float32 = 1;
    dither->use_rgb101_palette = 1;
    dither->bluenoise_strength_override = 1;
    dither->bluenoise_strength = 0.43f;
    dither->bluenoise_channel_override = 1;
    dither->bluenoise_channel_rgb = 1;
    dither->bluenoise_phase_override = 1;
    dither->bluenoise_phase_x = INT_MIN + 7;
    dither->bluenoise_phase_y = -129;
    dither->bluenoise_gradient_factor_override = 1;
    dither->bluenoise_gradient_factor = 1.25f;
    entries.entries = palette;
    entries.colors = 5;
    entries.depth = 3 * (int)sizeof(float);
    if (dither->palette->vtbl->init_entries_float32(dither->palette,
            &entries) != SIXEL_OK ||
            sixel_palette_prepare_rgb101(dither->palette,
                SIXEL_COLORSPACE_SRGB, SIXEL_PALETTE_OUTPUT_LEGACY) !=
                    SIXEL_OK) {
        goto end;
    }

    for (i = 0; i < count; ++i)
        for (c = 0; c < 3; ++c)
            pixels[3U * i + c] = samples[i % 5][c];
    /* The first red tap pair produces a negative shift at this phase.
     * Full attenuation keeps the first query on the higher red entry. */
    pixels[0] = 0.505f;

    /* Palette application consumes its gradient hint. Install the same
     * map for both backends after measuring the unattenuated CPU result. */
    for (pass = 0; pass < 3; ++pass) {
        if (pass != 0U) {
            gradient = sixel_allocator_malloc(allocator,
                map_width * map_height);
            if (gradient == NULL) goto end;
            for (i = 0; i < map_width * map_height; ++i)
                gradient[i] = (unsigned char)((i * 47U) & 255U);
            gradient[0] = 255U;
            if (sixel_dither_set_bluenoise_gradient_map_hint(dither, gradient,
                    map_width * map_height, map_width, map_height) !=
                        SIXEL_OK) {
                goto end;
            }
            gradient = NULL;
        }
        dither->gpu_policy = policies[pass];
        indexes[pass] = sixel_dither_apply_palette(dither,
            (unsigned char *)pixels, width, height);
        if (indexes[pass] == NULL) goto end;
    }
    if (memcmp(indexes[0], indexes[1], count * sizeof(sixel_index_t)) == 0) {
        fprintf(stderr, "gradient map did not change CPU indexes\n");
        goto end;
    }
    for (i = 0; i < count; ++i) {
        if (indexes[1][i] != indexes[2][i]) {
            fprintf(stderr, "index %u: CPU %u, Metal %u\n", i,
                (unsigned int)indexes[1][i], (unsigned int)indexes[2][i]);
            goto end;
        }
    }
    result = 0;
end:
    if (result != 0)
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
    if (gradient != NULL) sixel_allocator_free(allocator, gradient);
    for (pass = 0; pass < 3; ++pass)
        if (indexes[pass] != NULL)
            sixel_allocator_free(allocator, indexes[pass]);
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return result;
}
#endif

int
test_bluenoise_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (argc == 2 && strcmp(argv[1], "--ordered") == 0)
        return test_blue_indexes(SIXEL_LUT_POLICY_ORDERED);
    return test_blue_indexes(SIXEL_LUT_POLICY_NONE) ||
        test_blue_indexes(SIXEL_LUT_POLICY_5BIT) ||
        test_blue_indexes(SIXEL_LUT_POLICY_6BIT) ||
        test_blue_indexes(SIXEL_LUT_POLICY_GRIDLUT);
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
