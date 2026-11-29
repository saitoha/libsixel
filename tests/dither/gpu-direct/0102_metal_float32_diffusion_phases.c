/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "src/bluenoise_64x64.h"
#include "src/lso2-gpu-coefficients.h"
#include "src/gpu-palette.h"

#if defined(HAVE_METAL)
enum { phased_test_width = 69, phased_test_height = 67 };
enum { phased_test_colors = 3 };
enum { phased_test_count = phased_test_width * phased_test_height };

typedef struct phased_test_method {
    int method;
    unsigned int taps;
    int dx[12], dy[12];
    float weights[12];
} phased_test_method_t;

static const phased_test_method_t phased_test_methods[] = {
    { SIXEL_DIFFUSE_ATKINSON, 6,
       { 1, 2, -1, 0, 1, 0 },
       { 0, 0, 1, 1, 1, 2 },
       { 1.0f / 8.0f, 1.0f / 8.0f, 1.0f / 8.0f, 1.0f / 8.0f, 1.0f / 8.0f,
         1.0f / 8.0f } },
    { SIXEL_DIFFUSE_JAJUNI, 12,
       { 1, 2, -2, -1, 0, 1, 2, -2, -1, 0, 1, 2 },
       { 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2 },
       { 7.0f / 48.0f, 5.0f / 48.0f, 3.0f / 48.0f, 5.0f / 48.0f, 7.0f /
         48.0f, 5.0f / 48.0f, 3.0f / 48.0f, 1.0f / 48.0f, 3.0f / 48.0f, 5.0f
         / 48.0f, 3.0f / 48.0f, 1.0f / 48.0f } },
    { SIXEL_DIFFUSE_STUCKI, 12,
       { 1, 2, -2, -1, 0, 1, 2, -2, -1, 0, 1, 2 },
       { 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2 },
       { 8.0f / 42.0f, 4.0f / 42.0f, 2.0f / 42.0f, 4.0f / 42.0f, 8.0f /
         42.0f, 4.0f / 42.0f, 2.0f / 42.0f, 1.0f / 42.0f, 2.0f / 42.0f, 4.0f
         / 42.0f, 2.0f / 42.0f, 1.0f / 42.0f } },
    { SIXEL_DIFFUSE_BURKES, 7,
       { 1, 2, -2, -1, 0, 1, 2 },
       { 0, 0, 1, 1, 1, 1, 1 },
       { 1.0f / 4.0f, 1.0f / 8.0f, 1.0f / 16.0f, 1.0f / 8.0f, 1.0f / 4.0f,
         1.0f / 8.0f, 1.0f / 16.0f } },
    { SIXEL_DIFFUSE_SIERRA1, 3,
       { 1, -1, 0 },
       { 0, 1, 1 },
       { 1.0f / 2.0f, 1.0f / 4.0f, 1.0f / 4.0f } },
    { SIXEL_DIFFUSE_SIERRA2, 7,
       { 1, 2, -2, -1, 0, 1, 2 },
       { 0, 0, 1, 1, 1, 1, 1 },
       { 4.0f / 16.0f, 3.0f / 16.0f, 1.0f / 16.0f, 2.0f / 16.0f, 3.0f /
         16.0f, 2.0f / 16.0f, 1.0f / 16.0f } },
    { SIXEL_DIFFUSE_SIERRA3, 10,
       { 1, 2, -2, -1, 0, 1, 2, -1, 0, 1 },
       { 0, 0, 1, 1, 1, 1, 1, 2, 2, 2 },
       { 5.0f / 32.0f, 3.0f / 32.0f, 2.0f / 32.0f, 4.0f / 32.0f, 5.0f /
         32.0f, 4.0f / 32.0f, 2.0f / 32.0f, 2.0f / 32.0f, 3.0f / 32.0f, 2.0f
         / 32.0f } },
    { SIXEL_DIFFUSE_LSO2, 6,
       { 1, 4, -1, 0, 1, 0 },
       { 0, 0, 1, 1, 1, 4 },
       { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f } }
};

static unsigned int
phased_test_phase(int x, int y)
{
    return sixel_bn64[((y + 7) & 63) * 64 + ((x + 43) & 63)] / 64U;
}

static sixel_index_t
phased_test_nearest(float const *q, float const *palette, int colors)
{
    int i, c, index;
    double gap, sum, best;

    best = 1.0e100;
    index = 0;
    for (i = 0; i < colors; ++i) {
        sum = 0.0;
        for (c = 0; c < 3; ++c) {
            gap = (double)q[c] - palette[i * 3 + c];
            sum += gap * gap;
        }
        if (sum < best) {
            best = sum;
            index = i;
        }
    }
    return (sixel_index_t)index;
}

/* Keep two state arrays so each phase observes a stable view of its
 * neighbors. Merge a phase's new residuals only when the phase completes. */
static void
phased_test_reference(float const *pixels, float const *palette,
                  int colors, int serpentine,
                  phased_test_method_t const *method,
                  int attenuate, sixel_index_t *indexes)
{
    float state[phased_test_count][3], next[phased_test_count][3], q[3];
    int pass, i, x, y, sx, sy, c, sender;
    unsigned int tap;
    float error, weight;
    double gain;
    unsigned int row;

    for (pass = -1; pass < 8; ++pass) {
        for (i = 0; i < phased_test_count; ++i) {
            x = i % phased_test_width;
            y = i / phased_test_width;
            if (pass >= 0 && phased_test_phase(x, y) != (unsigned int)pass % 4U)
                continue;
            for (c = 0; c < 3; ++c) {
                q[c] = 0.0f;
                for (tap = 0; pass >= 0 && tap < method->taps; ++tap) {
                    sy = y - method->dy[tap];
                    sx = x - (serpentine && sy % 2 != 0 ? -1 : 1) *
                        method->dx[tap];
                    if (sy < 0 || sx < 0 || sx >= phased_test_width) continue;
                    sender = sy * phased_test_width + sx;
                    error = state[sender][c];
                    weight = method->weights[tap];
                    if (method->method == SIXEL_DIFFUSE_LSO2) {
                        row = (unsigned int)fminf(
                            floorf(fabsf(error) * 255.0f + 0.5f), 255.0f);
                        weight = (float)lso2_gpu_ratios[row][tap] /
                            (float)lso2_gpu_ratios[row][6];
                        if (attenuate && row < 32U) {
                            gain = row < 8U ? 0.6 :
                                0.6 + 0.4 * (double)(row - 8U) / 24.0;
                            weight = (float)((double)weight * gain);
                        }
                    }
                    q[c] += error * weight;
                }
                q[c] += pixels[i * 3 + c];
            }
            indexes[i] = phased_test_nearest(q, palette, colors);
            for (c = 0; c < 3; ++c)
                next[i][c] = q[c] - palette[indexes[i] * 3 + c];
        }
        for (i = 0; i < phased_test_count; ++i) {
            if (pass < 0 || phased_test_phase(i % phased_test_width,
                    i / phased_test_width) == (unsigned int)pass % 4U) {
                memcpy(state[i], next[i], sizeof(state[i]));
            }
        }
    }
}
#endif

int
test_metal_float32_diffusion_phases(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static float const initial_palette[] = {
        0.125f, 0.375f, 0.250f,
        0.875f, 0.250f, 0.500f,
        0.375f, 0.875f, 0.875f
    };
    static int const scans[] = { SIXEL_SCAN_RASTER, SIXEL_SCAN_SERPENTINE };
    static int const tile_sizes[] = { 16, 33, 256 };
    float pixels[phased_test_count * 3], palette[256 * 3];
    sixel_index_t expect[phased_test_count], actual[phased_test_count];
    sixel_gpu_palette_request_t request;
    sixel_dither_policy_options_t options;
    phased_test_method_t const *method;
    unsigned int i, scan, hash, d, pass, passes;
    int gain, gain_variants, ordered, blockcull;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    ordered = argc == 2 && strcmp(argv[1], "--ordered") == 0;
    blockcull = argc == 2 && strcmp(argv[1], "--blockcull") == 0;
    memset(&options, 0, sizeof(options));
    options.clamp_policy = SIXEL_DITHER_CLAMP_NONE;
    options.clamp_threshold = 1.01;
    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.lut_policy = blockcull ? SIXEL_LUT_POLICY_BLOCKCULL :
        ordered ? SIXEL_LUT_POLICY_ORDERED : SIXEL_LUT_POLICY_NONE;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.dest = actual;
    request.pixels = (unsigned char const *)pixels;
    request.pixel_count = phased_test_count;
    request.palette_float = palette;
    request.palette_float_size = sizeof(palette);
    request.palette_float_depth = 3 * (int)sizeof(float);
    request.width = phased_test_width;
    request.height = phased_test_height;
    request.ncolors = ordered ? 33 : phased_test_colors;
    request.atkinson_fp32_options = &options;
    request.jajuni_fp32_options = &options;
    request.stucki_fp32_options = &options;
    request.burkes_fp32_options = &options;
    request.sierra1_fp32_options = &options;
    request.sierra2_fp32_options = &options;
    request.sierra3_fp32_options = &options;
    request.lso2_fp32_options = &options;
    hash = 1;
    for (i = 0; i < phased_test_count * 3U; ++i) {
        hash = hash * 1664525U + 1013904223U;
        pixels[i] = (float)(hash >> 8) * 0x1.4p-24f - 0.125f;
    }

    memcpy(palette, initial_palette, sizeof(initial_palette));
    for (i = phased_test_colors * 3U; i < sizeof(palette) / sizeof(*palette);
            ++i) {
        hash = hash * 1664525U + 1013904223U;
        palette[i] = (float)(hash >> 8) * 0x1p-24f;
    }

    passes = blockcull ? sizeof(tile_sizes) / sizeof(*tile_sizes) : 1U;
    for (pass = 0; pass < passes; ++pass) {
        if (blockcull) request.ncolors = tile_sizes[pass];
        for (d = 0; d < sizeof(phased_test_methods) /
                sizeof(*phased_test_methods); ++d) {
            method = phased_test_methods + d;
            request.method_for_diffuse = method->method;
            gain_variants = method->method == SIXEL_DIFFUSE_LSO2 ? 2 : 1;
            for (gain = 0; gain < gain_variants; ++gain) {
                options.lso2_gain = gain == 0 ? SIXEL_LSO2_GAIN_STANDARD :
                                                SIXEL_LSO2_GAIN_SMALL_ERROR;
                for (scan = 0; scan < sizeof(scans) / sizeof(*scans); ++scan) {
                    if (method->method == SIXEL_DIFFUSE_LSO2 && scan == 0) {
                        continue;
                    }
                    request.method_for_scan = scans[scan];
                    phased_test_reference(pixels, palette, request.ncolors,
                                           scan != 0U, method, gain != 0,
                                           expect);
                    if (sixel_gpu_palette_apply(&request) != SIXEL_OK ||
                        memcmp(expect, actual, sizeof(actual)) != 0) {
                        fprintf(stderr,
                            "Phased method %d differs for scan %d, gain %d, "
                            "%d colors\n", method->method, scans[scan], gain,
                            request.ncolors);
                        return 1;
                    }
                }
            }
        }
    }
    return 0;
#else
    return 77;
#endif
}
