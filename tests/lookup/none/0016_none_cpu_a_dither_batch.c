/* SPDX-License-Identifier: MIT */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/simd-config.h"

#include "src/cpu.h"
#include "src/dither.h"
#include "src/options.h"

enum {
    NONE_POSITIONAL_WIDTH = 70,
    NONE_POSITIONAL_HEIGHT = 7,
    NONE_POSITIONAL_PIXELS = NONE_POSITIONAL_WIDTH * NONE_POSITIONAL_HEIGHT
};

static int
none_cpu_dither_indexes(sixel_allocator_t *allocator, int method, int scan,
                        unsigned char *palette,
                        unsigned char const *pixels,
                        unsigned char const *mask,
                        sixel_index_t *indexes)
{
    sixel_dither_t *dither;
    sixel_index_t *result;
    unsigned char *gradient;
    unsigned char working[NONE_POSITIONAL_PIXELS * 3];
    size_t i;
    int ok;

    if (SIXEL_FAILED(sixel_dither_new(&dither, SIXEL_PALETTE_MAX,
                                     allocator))) {
        return 0;
    }
    dither->gpu_policy = SIXEL_GPU_POLICY_OFF;
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_RGB888);
    sixel_dither_set_palette(dither, palette);
    sixel_dither_set_lut_policy(dither, SIXEL_LUT_POLICY_NONE);
    sixel_dither_set_diffusion_type(dither, method);
    sixel_dither_set_diffusion_scan(dither, scan);
    if (mask != NULL) {
        sixel_dither_set_pipeline_transparent_mask_hint(
            dither, mask, NONE_POSITIONAL_PIXELS, 0);
    }

    if (method == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
        /* Exercise the integer query path with a coordinate-dependent
         * gradient as well as the ordered blue-noise sample. */
        gradient = sixel_allocator_malloc(allocator, NONE_POSITIONAL_PIXELS);
        if (gradient == NULL) {
            sixel_dither_unref(dither);
            return 0;
        }
        for (i = 0; i < NONE_POSITIONAL_PIXELS; ++i) {
            gradient[i] = (unsigned char)(i * 47U);
        }
        dither->bluenoise_gradient_factor_override = 1;
        dither->bluenoise_gradient_factor = 1.25f;
        if (SIXEL_FAILED(sixel_dither_set_bluenoise_gradient_map_hint(
                dither, gradient, NONE_POSITIONAL_PIXELS,
                NONE_POSITIONAL_WIDTH, NONE_POSITIONAL_HEIGHT))) {
            sixel_allocator_free(allocator, gradient);
            sixel_dither_unref(dither);
            return 0;
        }
    }

    /* Error diffusion may update its working RGB buffer in place. */
    memcpy(working, pixels, sizeof(working));
    result = sixel_dither_apply_palette(dither, working, NONE_POSITIONAL_WIDTH,
                                        NONE_POSITIONAL_HEIGHT);
    ok = result != NULL;
    if (ok) {
        memcpy(indexes, result, NONE_POSITIONAL_PIXELS);
        sixel_allocator_free(allocator, result);
    }
    sixel_dither_unref(dither);
    return ok;
}

int
test_lookup_none_cpu_dither_exact(int argc, char **argv)
{
    static char const *const caps[] = {"scalar", "dotprod", "i8mm"};
    static int const scans[] = {SIXEL_SCAN_RASTER, SIXEL_SCAN_SERPENTINE};
    sixel_allocator_t *allocator;
    unsigned char palette[SIXEL_PALETTE_MAX * 3];
    unsigned char pixels[NONE_POSITIONAL_PIXELS * 3];
    sixel_index_t reference[2][NONE_POSITIONAL_PIXELS];
    sixel_index_t actual[NONE_POSITIONAL_PIXELS];
    unsigned char mask[NONE_POSITIONAL_PIXELS];
    size_t i, mode, scan;
    int fence;
    unsigned int seed;
    int enabled[3] = {1, 0, 0};
    int method, ok, point_case;

    if (argc != 2) {
        return EXIT_FAILURE;
    }
    if (strcmp(argv[1], "a_dither") == 0) {
        method = SIXEL_DIFFUSE_A_DITHER;
    } else if (strcmp(argv[1], "x_dither") == 0) {
        method = SIXEL_DIFFUSE_X_DITHER;
    } else if (strcmp(argv[1], "bluenoise") == 0) {
        method = SIXEL_DIFFUSE_BLUENOISE_DITHER;
    } else if (strcmp(argv[1], "fs") == 0) {
        method = SIXEL_DIFFUSE_FS;
    } else if (strcmp(argv[1], "lso2") == 0) {
        method = SIXEL_DIFFUSE_LSO2;
    } else {
        return EXIT_FAILURE;
    }
    point_case = method == SIXEL_DIFFUSE_FS || method == SIXEL_DIFFUSE_LSO2;
#if SIXEL_SIMD_NEON_DOTPROD
    enabled[1] = sixel_cpu_neon_dotprod_available();
#endif
#if SIXEL_SIMD_NEON_I8MM
    enabled[2] = !point_case && sixel_cpu_neon_i8mm_available();
#endif
    if ((!enabled[1] && !enabled[2]) || (point_case && !enabled[1])) {
        return 77;
    }
    if (!point_case) {
        fprintf(stderr, "positional-simd=%s\n", enabled[1] && enabled[2]
                ? "both" : enabled[1] ? "dotprod" : "i8mm");
    }

    seed = 39U;
    for (i = 0; i < sizeof(palette); ++i) {
        seed = seed * 1664525U + 1013904223U;
        palette[i] = (unsigned char)(seed >> 24);
    }
    for (i = 0; i < sizeof(pixels); ++i) {
        seed = seed * 1664525U + 1013904223U;
        pixels[i] = (unsigned char)(seed >> 24);
    }
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) {
        return EXIT_FAILURE;
    }

    ok = 0;
    memset(mask, 0, sizeof(mask));
    mask[NONE_POSITIONAL_WIDTH + 1] = 1;
    for (fence = 0; fence <= 1; ++fence) {
        if (fence) {
            fputs("positional-mask=begin\n", stderr);
        }
        for (mode = 0; mode < sizeof(caps) / sizeof(caps[0]); ++mode) {
            if (!enabled[mode]) {
                continue;
            }
            if (SIXEL_FAILED(sixel_option_apply_runtime_policy_argument(
                    caps[mode], SIXEL_OPTION_SCOPE_ENCODER, NULL, 0))) {
                goto end;
            }
            if (point_case) {
                fprintf(stderr, "point-%s cap=%s\n",
                        fence ? "masked" : "opaque", caps[mode]);
            }
            for (scan = 0; scan < sizeof(scans) / sizeof(scans[0]); ++scan) {
                if (!none_cpu_dither_indexes(allocator, method, scans[scan],
                                             palette, pixels,
                                             fence ? mask : NULL, actual)
                        || (fence && actual[NONE_POSITIONAL_WIDTH + 1] != 0)) {
                    goto end;
                }
                if (mode == 0) {
                    memcpy(reference[scan], actual, sizeof(actual));
                } else if (memcmp(reference[scan], actual,
                                  sizeof(actual)) != 0) {
                    fprintf(stderr, "%s %s scan=%d differs from scalar\n",
                            argv[1], caps[mode], scans[scan]);
                    goto end;
                }
            }
        }
    }
    ok = 1;
end:
    sixel_allocator_unref(allocator);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
