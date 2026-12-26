/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/colorspace.h"
#include "src/filter-colors-vulkan-float32.h"
#include "src/gpu-compute-vulkan.h"
#include "src/refresh-spatial.h"
#endif

int
test_frame_vulkan_float32_colors(int argc, char **argv)
{
#if defined(HAVE_VULKAN)
    enum { W = 271, H = 253, N = W * H };
    static unsigned char rgb[3*N], scratch[4*N];
    static float samples[3*N], result[3*N];
    uint32_t expected[128], actual[128], state;
    sixel_vk_runtime_t *runtime;
    int ready, space, i, c;
    double in[3], out[3];
    float ref;

    if (argc != 2) return 1;
    space = atoi(argv[1]);
    sixel_vk_lock();
    runtime = sixel_vk_runtime_get_locked();
    ready = runtime && runtime->shader_float64;
    sixel_vk_unlock();
    if (!ready) return 77;
    state = 42;
    for (i = 0; i < N * 3; ++i) {
        state = state * 1664525u + 1013904223u;
        /* Smooth left half, texture on the right and a partial edge. */
        rgb[i] = i / 3 % W < W / 2 ? (unsigned char)(i / 3 / W) :
            (unsigned char)(state >> 24);
        samples[i] = (float)rgb[i] / 255.0f;
    }
    if (space == -1) {
        for (i = 0; i < 3*N; ++i)
            samples[i] = (i - N) / (float)N;
        if (sixel_filter_colors_vulkan_float32(samples, result, N,
                SIXEL_COLORSPACE_SRGB, 1) != SIXEL_OK) return 1;
        for (i = 0; i < 3*N; ++i) {
            ref = (float)sixel_color_encode_srgb(samples[i]);
            if (result[i] != ref) return 1;
        }
        return 0;
    }
    if (space == -2) {
        sixel_refresh_spatial_build(rgb, W, H, scratch, expected);
        for (space = 0; space <= 5; ++space) {
            if (!sixel_color_geometry(space)) continue;
            if (sixel_filter_colors_vulkan_float32(rgb, result, N, space, 0)
                    != SIXEL_OK ||
                    sixel_refresh_vulkan_float32(result, W, H, space, actual)
                    != SIXEL_OK ||
                    memcmp(expected, actual, sizeof(actual)) != 0) {
                fprintf(stderr, "Activity mismatch in space %d\n", space);
                return 1;
            }
        }
        return 0;
    }
    if (sixel_filter_colors_vulkan_float32(rgb, result, N, space, 0)
            != SIXEL_OK) return 1;
    for (i = 0; i < N; ++i) {
        for (c = 0; c < 3; ++c) in[c] = samples[i * 3 + c];
        if (!sixel_color_convert(out, in, SIXEL_COLORSPACE_SRGB, space))
            return 1;
        for (c = 0; c < 3; ++c) {
            ref = (float)out[c];
            if (ref != result[3 * i + c]) {
                fprintf(stderr, "Pixel %d channel %d: %a vs %a\n", i, c,
                    (double)ref, (double)result[3 * i + c]);
                return 1;
            }
        }
    }
    return 0;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
