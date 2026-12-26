/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "src/bluenoise_64x64.h"
#include "src/lso2-device-coefficients.h"
#include "src/gpu-palette.h"

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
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
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    { SIXEL_DIFFUSE_FS, 4, { 1, -1, 0, 1 }, { 0, 1, 1, 1 },
        { 7.0f / 16, 3.0f / 16, 5.0f / 16, 1.0f / 16 } },
#endif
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
    return sixel_bn64[((y + 7) & 63) * 64 + ((x + 43) & 63)] / 64u;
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
                  int attenuate, unsigned char const *mask,
                  sixel_index_t *indexes)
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
            if (pass >= 0 && phased_test_phase(x, y) != (unsigned int)pass % 4u)
                continue;
            if (mask && mask[i]) {
                indexes[i] = 255;
                memset(next[i], 0, sizeof(next[i]));
                continue;
            }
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
                        if (attenuate && row < 32u) {
                            gain = row < 8u ? 0.6 :
                                0.6 + 0.4 * (double)(row - 8u) / 24.0;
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
                    i / phased_test_width) == (unsigned int)pass % 4u) {
                memcpy(state[i], next[i], sizeof(state[i]));
            }
        }
    }
}

/* RGB-ordered FP32 sums select register 1. Metal's dot rounds them to a
 * tie on some GPUs. A single pixel isolates this choice from its neighbors. */
static int
phased_test_cell_rounding(int policy, int method,
    sixel_dither_policy_options_t const *options)
{
    static float const pixels[] = {
        0x1.24d254p-1f, 0x1.4aa156p-2f, 0x1.ddd8a6p-2f
    };
    static float const palette[] = {
        0x1.4958bcp-1f, 0x1.1b0ccp-6f, 0x1.954bfp-3f,
        0x1.004beep-1f, 0x1.41c8fp-1f, 0x1.7885aap-1f
    };
    sixel_gpu_palette_request_t request;
    sixel_index_t index;

    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.lut_policy = policy;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.dest = &index;
    request.pixels = (unsigned char const *)pixels;
    request.pixel_count = 1;
    request.palette_float = palette;
    request.palette_float_size = sizeof(palette);
    request.palette_float_depth = 3 * (int)sizeof(float);
    request.width = 1;
    request.height = 1;
    request.ncolors = 2;
    request.method_for_diffuse = method;
    request.fs_fp32_options = options;
    request.atkinson_fp32_options = options;
    request.method_for_scan = method == SIXEL_DIFFUSE_LSO2
        ? SIXEL_SCAN_SERPENTINE : SIXEL_SCAN_RASTER;
    request.jajuni_fp32_options = options;
    request.stucki_fp32_options = options;
    request.burkes_fp32_options = options;
    request.sierra1_fp32_options = options;
    request.sierra2_fp32_options = options;
    request.sierra3_fp32_options = options;
    request.lso2_fp32_options = options;
    return sixel_gpu_palette_apply(&request) == SIXEL_OK && index == 1;
}

static int
phased_test_run_frame(int policy, unsigned char const *mask)
{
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
    int gain, gain_variants, ordered, blockcull, cell, point;
    SIXELSTATUS status;

    ordered = policy == SIXEL_LUT_POLICY_ORDERED;
    blockcull = policy == SIXEL_LUT_POLICY_BLOCKCULL;
    point = policy == SIXEL_LUT_POLICY_EYTZINGER ||
        policy == SIXEL_LUT_POLICY_VPTREE || policy == SIXEL_LUT_POLICY_RBC ||
        policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
        policy == SIXEL_LUT_POLICY_DELAUNAY;
    cell = policy == SIXEL_LUT_POLICY_5BIT || policy == SIXEL_LUT_POLICY_6BIT ||
        policy == SIXEL_LUT_POLICY_GRIDLUT ||
        policy == SIXEL_LUT_POLICY_CERTLUT || point;
    memset(&options, 0, sizeof(options));
    options.clamp_policy = SIXEL_DITHER_CLAMP_NONE;
    options.clamp_threshold = 1.01;
    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.dest = actual;
    if (mask) {
        request.transparent_mask = mask;
        request.transparent_keycolor = 255;
        request.transparent_mask_size = phased_test_count;
    }
    request.pixels = (unsigned char const *)pixels;
    request.pixel_count = phased_test_count;
    request.palette_float = palette;
    request.palette_float_size = sizeof(palette);
    request.palette_float_depth = 3 * (int)sizeof(float);
    request.width = phased_test_width;
    request.height = phased_test_height;
    request.fs_fp32_options = &options;
    request.atkinson_fp32_options = &options;
    request.jajuni_fp32_options = &options;
    request.stucki_fp32_options = &options;
    request.burkes_fp32_options = &options;
    request.sierra1_fp32_options = &options;
    request.sierra2_fp32_options = &options;
    request.sierra3_fp32_options = &options;
    request.lso2_fp32_options = &options;
    hash = 1;
    for (i = 0; i < phased_test_count * 3u; ++i) {
        hash = hash * 1664525u + 1013904223u;
        pixels[i] = (float)(hash >> 8) * 0x1.4p-24f - 0.125f;
    }

    memcpy(palette, initial_palette, sizeof(initial_palette));
    for (i = phased_test_colors * 3u; i < sizeof(palette) / sizeof(*palette);
            ++i) {
        hash = hash * 1664525u + 1013904223u;
        palette[i] = (float)(hash >> 8) * 0x1p-24f;
    }

    request.lut_policy = policy;
    if (cell && policy != SIXEL_LUT_POLICY_CERTLUT && !point &&
            !phased_test_cell_rounding(policy, SIXEL_DIFFUSE_JAJUNI,
                                       &options)) {
        fprintf(stderr, "Cell lookup %d changes the FP32 nearest tie\n",
            policy);
        return 1;
    }
    passes = (blockcull || cell) ?
        sizeof(tile_sizes) / sizeof(*tile_sizes) : 1u;
    for (pass = 0; pass < passes; ++pass) {
        request.ncolors = ordered ? 33 : (blockcull || cell)
            ? tile_sizes[pass] : phased_test_colors;
        for (d = 0; d < sizeof(phased_test_methods) /
                sizeof(*phased_test_methods); ++d) {
            method = phased_test_methods + d;
            if ((policy == SIXEL_LUT_POLICY_CERTLUT || point) &&
                    pass == 0u && !phased_test_cell_rounding(policy,
                        method->method, &options)) {
                fprintf(stderr, "Lookup %d changes an FP32 nearest tie "
                    "for method %d\n", policy, method->method);
                return 1;
            }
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
                                           scan != 0u, method, gain != 0,
                                           mask, expect);
                    status = sixel_gpu_palette_apply(&request);
                    if (status != SIXEL_OK) {
                        fprintf(stderr, "%s\n",
                                sixel_helper_get_additional_message());
                        if (blockcull && status == SIXEL_NOT_IMPLEMENTED)
                            return 77;
                        return 1;
                    }
                    if (memcmp(expect, actual, sizeof(actual)) != 0) {
                        fprintf(stderr,
                            "Lookup %d, phased method %d differs for "
                            "scan %d, gain %d, %d colors\n",
                            request.lut_policy, method->method,
                            scans[scan], gain, request.ncolors);
                        return 1;
                    }
                }
            }
        }
    }
    return 0;
}

static int
phased_test_run(int policy)
{
    return phased_test_run_frame(policy, NULL);
}
#endif

int
test_metal_float32_diffusion_phases(int argc, char **argv)
{
    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (argc == 2 && strcmp(argv[1], "--ordered") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_ORDERED);
    if (argc == 2 && strcmp(argv[1], "--blockcull") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_BLOCKCULL);
    if (argc == 2 && strcmp(argv[1], "--gridlut") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_GRIDLUT);
    if (argc == 2 && strcmp(argv[1], "--certlut") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_CERTLUT);
    if (argc == 2 && strcmp(argv[1], "--eytzinger") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_EYTZINGER);
    if (argc == 2 && strcmp(argv[1], "--vptree") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_VPTREE);
    if (argc == 2 && strcmp(argv[1], "--rbc") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_RBC);
    if (argc == 2 && strcmp(argv[1], "--mahalanobis") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_MAHALANOBIS);
    if (argc == 2 && strcmp(argv[1], "--delaunay") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_DELAUNAY);
    return phased_test_run(SIXEL_LUT_POLICY_NONE) ||
        phased_test_run(SIXEL_LUT_POLICY_5BIT) ||
        phased_test_run(SIXEL_LUT_POLICY_6BIT) ||
        phased_test_run(SIXEL_LUT_POLICY_GRIDLUT) ||
        phased_test_run(SIXEL_LUT_POLICY_CERTLUT) ||
        phased_test_run(SIXEL_LUT_POLICY_EYTZINGER) ||
        phased_test_run(SIXEL_LUT_POLICY_VPTREE) ||
        phased_test_run(SIXEL_LUT_POLICY_RBC) ||
        phased_test_run(SIXEL_LUT_POLICY_MAHALANOBIS) ||
        phased_test_run(SIXEL_LUT_POLICY_DELAUNAY);
#else
    return 77;
#endif
}

int
test_vulkan_float32_diffusion_phases(int argc, char **argv)
{
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    unsigned char mask[phased_test_count];
    unsigned int i;
    sixel_gpu_device_interface_t *device;
    SIXELSTATUS status;

    status = sixel_gpu_device_acquire(&device);
    if (status == SIXEL_FEATURE_ERROR) return 77;
    if (status != SIXEL_OK) return 1;
    device->vtbl->unref(device);
    if (argc == 2 && strcmp(argv[1], "--masked") == 0) {
        /* Exercise non-unit flags and the final partial mask word. */
        for (i = 0; i < phased_test_count; ++i)
            mask[i] = i % 7u == 0u ? 0x80 : 0;
        mask[phased_test_count - 1] = 1;
        return phased_test_run_frame(SIXEL_LUT_POLICY_NONE, mask);
    }
    if (argc == 2 && strcmp(argv[1], "--5bit") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_5BIT);
    if (argc == 2 && strcmp(argv[1], "--6bit") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_6BIT);
    if (argc == 2 && strcmp(argv[1], "--gridlut") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_GRIDLUT);
    if (argc == 2 && strcmp(argv[1], "--certlut") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_CERTLUT);
    if (argc == 2 && strcmp(argv[1], "--eytzinger") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_EYTZINGER);
    if (argc == 2 && strcmp(argv[1], "--vptree") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_VPTREE);
    if (argc == 2 && strcmp(argv[1], "--rbc") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_RBC);
    if (argc == 2 && strcmp(argv[1], "--mahalanobis") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_MAHALANOBIS);
    if (argc == 2 && strcmp(argv[1], "--delaunay") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_DELAUNAY);
    if (argc == 2 && strcmp(argv[1], "--ordered") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_ORDERED);
    if (argc == 2 && strcmp(argv[1], "--blockcull") == 0)
        return phased_test_run(SIXEL_LUT_POLICY_BLOCKCULL);
    return argc == 1 ? phased_test_run(SIXEL_LUT_POLICY_NONE) : 1;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
