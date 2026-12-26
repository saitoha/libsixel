/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "src/bluenoise_64x64.h"
#include "src/factory.h"
#include "src/gpu-palette.h"
#include "src/lso2-device-coefficients.h"

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
enum { fs_test_width = 69, fs_test_height = 67, fs_test_colors = 3 };
enum { fs_test_count = fs_test_width * fs_test_height };

static unsigned int
fs_test_phase(int x, int y)
{
    return sixel_bn64[((y + 7) & 63) * 64 + ((x + 43) & 63)] / 64u;
}

static sixel_index_t
fs_test_nearest(float const *q, float const *palette, int colors)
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
fs_test_reference(float const *pixels, float const *palette,
    int colors, int serpentine, sixel_index_t *indexes,
    sixel_lookup_policy_interface_t *lookup, int method, int small_gain)
{
#if defined(HAVE_METAL)
#pragma clang fp contract(off)
#endif
    static int const dx[4] = { 1, -1, 0, 1 };
    static int const dy[4] = { 0, 1, 1, 1 };
    static int const weight[4] = { 7, 3, 5, 1 };
    static int const atkinson_dx[] = { 1, 2, -1, 0, 1, 0 };
    static int const atkinson_dy[] = { 0, 0, 1, 1, 1, 2 };
    static int const atkinson_weight[] = { 1, 1, 1, 1, 1, 1 };
    static int const twelve_tap_dx[] = { 1, 2, -2, -1, 0, 1, 2,
                                     -2, -1, 0, 1, 2 };
    static int const twelve_tap_dy[] = { 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2 };
    static int const jajuni_weight[] = { 7, 5, 3, 5, 7, 5, 3, 1, 3, 5, 3, 1 };
    static int const stucki_weight[] = { 8, 4, 2, 4, 8, 4, 2, 1, 2, 4, 2, 1 };
    static int const burkes_weight[] = { 8, 4, 2, 4, 8, 4, 2 };
    static int const sierra1_dx[] = { 1, -1, 0 };
    static int const sierra1_dy[] = { 0, 1, 1 };
    static int const sierra1_weight[] = { 2, 1, 1 };
    static int const sierra2_weight[] = { 4, 3, 1, 2, 3, 2, 1 };
    static int const sierra3_dx[] = { 1, 2, -2, -1, 0, 1, 2, -1, 0, 1 };
    static int const sierra3_dy[] = { 0, 0, 1, 1, 1, 1, 1, 2, 2, 2 };
    static int const sierra3_weight[] = { 5, 3, 2, 4, 5, 4, 2, 2, 3, 2 };
    static int const lso2_dx[] = { 1, 4, -1, 0, 1, 0 };
    static int const lso2_dy[] = { 0, 0, 1, 1, 1, 4 };
    int const *offset_x, *offset_y, *weights;
    double gain;
    float lso2_coeff[256][6], residual, coefficient;
    unsigned int row, knot;
    float divisor;
    float state[fs_test_count][3], next[fs_test_count][3], q[3];
    int pass, i, x, y, sx, sy, tap, c, sender, taps;

    weights = weight;
    divisor = 16.0f;
    taps = 4;
    offset_x = dx;
    offset_y = dy;
    if (method == SIXEL_DIFFUSE_ATKINSON) {
        weights = atkinson_weight;
        divisor = 8.0f;
        taps = 6;
        offset_x = atkinson_dx;
        offset_y = atkinson_dy;
    } else if (method == SIXEL_DIFFUSE_JAJUNI ||
               method == SIXEL_DIFFUSE_STUCKI) {
        weights = method == SIXEL_DIFFUSE_JAJUNI
            ? jajuni_weight : stucki_weight;
        divisor = method == SIXEL_DIFFUSE_JAJUNI ? 48.0f : 42.0f;
        taps = 12;
        offset_x = twelve_tap_dx;
        offset_y = twelve_tap_dy;
    } else if (method == SIXEL_DIFFUSE_BURKES) {
        weights = burkes_weight;
        divisor = 32.0f;
        taps = 7;
        offset_x = twelve_tap_dx;
        offset_y = twelve_tap_dy;
    } else if (method == SIXEL_DIFFUSE_SIERRA1) {
        weights = sierra1_weight;
        divisor = 4.0f;
        taps = 3;
        offset_x = sierra1_dx;
        offset_y = sierra1_dy;
    } else if (method == SIXEL_DIFFUSE_SIERRA2) {
        weights = sierra2_weight;
        divisor = 16.0f;
        taps = 7;
        offset_x = twelve_tap_dx;
        offset_y = twelve_tap_dy;
    } else if (method == SIXEL_DIFFUSE_SIERRA3) {
        weights = sierra3_weight;
        divisor = 32.0f;
        taps = 10;
        offset_x = sierra3_dx;
        offset_y = sierra3_dy;
    } else if (method == SIXEL_DIFFUSE_LSO2) {
        taps = 6;
        offset_x = lso2_dx;
        offset_y = lso2_dy;
        knot = 0;
        for (row = 0; row < 256u; ++row) {
            gain = 1.0;
            if (small_gain) {
                while (lso2_gpu_gain_knots[knot + 1][0] < row &&
                       lso2_gpu_gain_knots[knot + 1][0] < 255.0)
                    ++knot;
                gain = lso2_gpu_gain_knots[knot][1] +
                    (lso2_gpu_gain_knots[knot + 1][1] -
                     lso2_gpu_gain_knots[knot][1]) *
                    (row - lso2_gpu_gain_knots[knot][0]) /
                    (lso2_gpu_gain_knots[knot + 1][0] -
                     lso2_gpu_gain_knots[knot][0]);
            }
            for (tap = 0; tap < taps; ++tap) {
                coefficient = (float)lso2_gpu_ratios[row][tap] /
                    (float)lso2_gpu_ratios[row][6];
                lso2_coeff[row][tap] = (float)((double)coefficient * gain);
            }
        }
    }

    for (pass = -1; pass < 8; ++pass) {
        for (i = 0; i < fs_test_count; ++i) {
            x = i % fs_test_width;
            y = i / fs_test_width;
            if (pass >= 0 && fs_test_phase(x, y) != (unsigned int)pass % 4u)
                continue;
            for (c = 0; c < 3; ++c) {
                q[c] = 0.0f;
                for (tap = 0; pass >= 0 && tap < taps; ++tap) {
                    sy = y - offset_y[tap];
                    sx = x - (serpentine && sy % 2 != 0 ? -1 : 1) *
                        offset_x[tap];
                    if (sy < 0 || sx < 0 || sx >= fs_test_width) continue;
                    sender = sy * fs_test_width + sx;
                    residual = state[sender][c];
                    if (method == SIXEL_DIFFUSE_LSO2) {
                        row = (unsigned int)fminf(
                            fabsf(residual) * 255.0f + 0.5f, 255.0f);
                        coefficient = lso2_coeff[row][tap];
                    } else {
                        coefficient = (float)weights[tap] / divisor;
                    }
                    q[c] += residual * coefficient;
                }
                q[c] += pixels[i * 3 + c];
            }
            indexes[i] = lookup == NULL ? fs_test_nearest(q, palette, colors)
                : (sixel_index_t)lookup->vtbl->map_pixel(lookup,
                    (unsigned char const *)q);
            for (c = 0; c < 3; ++c)
                next[i][c] = q[c] - palette[indexes[i] * 3 + c];
        }
        for (i = 0; i < fs_test_count; ++i) {
            if (pass < 0 || fs_test_phase(i % fs_test_width,
                    i / fs_test_width) == (unsigned int)pass % 4u) {
                memcpy(state[i], next[i], sizeof(state[i]));
            }
        }
    }
}

static int
fs_test_fhedt_indexes(int method)
{
    static int const sizes[] = {64, 128, 256};
    static float const deadzone_scales[] = {0.99f, 1.0f, 1.01f};
    float pixels[fs_test_count * 3], palette[SIXEL_PALETTE_MAX * 3];
    unsigned char rgb[SIXEL_PALETTE_MAX * 3] = {0};
    sixel_index_t expect[fs_test_count], actual[fs_test_count];
    sixel_lookup_policy_prepare_request_t prepare;
    sixel_gpu_palette_request_t request;
    sixel_dither_policy_options_t options;
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_lookup_policy_interface_t *lookup;
    void *service, *object;
    size_t r, i;
    int mode, scan, colors, result;
    float reciprocal_tap, sender_green;
    uint32_t rng;
    SIXELSTATUS status;
    sixel_index_t second;

#if !defined(HAVE_METAL)
    sixel_gpu_device_interface_t *device;
#endif

#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
#else
    status = sixel_gpu_device_acquire(&device);
    if (status == SIXEL_FEATURE_ERROR) return 77;
    if (status != SIXEL_OK) return 1;
    device->vtbl->unref(device);
#endif
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    lookup = NULL;
    result = 1;
    if (sixel_factory_get_default(&service) != SIXEL_OK) goto end;
    factory = service;
    if (factory->vtbl->create(factory, "lookup/fhedt.float32", allocator,
            &object) == SIXEL_OK) lookup = object;
    factory->vtbl->unref(factory);
    if (lookup == NULL) goto end;

    rng = 5819u;
    for (i = 0; i < fs_test_count * 3u; ++i) {
        rng = rng * 1664525u + 1013904223u;
        pixels[i] = (float)(rng >> 8) * 0x1.4p-24f - 0.125f;
    }
    for (i = 0; i < SIXEL_PALETTE_MAX * 3u; ++i) {
        rng = rng * 1664525u + 1013904223u;
        palette[i] = (float)(rng >> 8) * 0x1p-24f;
    }
    /* Leave two native sites under the same rounded grid seed. */
    palette[0] = palette[1] = palette[2] = 0.0f;
    palette[3] = 0x1p-11f;
    palette[4] = palette[5] = 0.0f;

    memset(&prepare, 0, sizeof(prepare));
    prepare.palette = rgb;
    prepare.palette_float = palette;
    prepare.float_depth = 3 * sizeof(float);
    prepare.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    prepare.depth = 3;
    prepare.allocator = allocator;
    prepare.fhedt_resolution_override = 1;
    prepare.fhedt_refine_override = 1;
    prepare.fhedt_use_dist2_override = 1;
    prepare.fhedt_use_cache_override = 1;
    memset(&options, 0, sizeof(options));
    options.clamp_policy = SIXEL_DITHER_CLAMP_NONE;
    options.clamp_threshold = 1.01;
    memset(&request, 0, sizeof(request));
    request.allocator = allocator;
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.lut_policy = SIXEL_LUT_POLICY_FHEDT;
    request.method_for_diffuse = method;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.width = fs_test_width;
    request.height = fs_test_height;
    request.pixel_count = fs_test_count;
    request.pixels = (unsigned char const *)pixels;
    request.palette_float = palette;
    request.palette_float_depth = 3 * sizeof(float);
    request.dest = actual;
    request.fs_fp32_options = &options;
    request.atkinson_fp32_options = &options;
    request.jajuni_fp32_options = &options;
    request.stucki_fp32_options = &options;
    request.burkes_fp32_options = &options;
    request.sierra1_fp32_options = &options;
    request.sierra2_fp32_options = &options;
    request.sierra3_fp32_options = &options;
    request.lso2_fp32_options = &options;
    request.fhedt_configured = 1;
    request.fhedt_weights[0] = request.fhedt_weights[1] =
        request.fhedt_weights[2] = 1.0;

    for (r = 0; r < sizeof(sizes) / sizeof(sizes[0]); ++r) {
        request.fhedt_resolution = prepare.fhedt_resolution = sizes[r];
        for (mode = 0; mode < 4; ++mode) {
            colors = mode & 1 ? 16 : 256;
            request.ncolors = prepare.reqcolor = colors;
            request.palette_float_size = (size_t)colors * 3u * sizeof(float);
            request.fhedt_refine = prepare.fhedt_refine = mode >> 1;
            request.fhedt_use_dist2 = prepare.fhedt_use_dist2 = mode & 1;
            if (lookup->vtbl->prepare(lookup, &prepare) != SIXEL_OK)
                goto end;
            for (scan = 0; scan < 2; ++scan) {
                request.method_for_scan = scan || method == SIXEL_DIFFUSE_LSO2
                    ? SIXEL_SCAN_SERPENTINE : SIXEL_SCAN_RASTER;
                options.lso2_gain = scan ? SIXEL_LSO2_GAIN_SMALL_ERROR
                                        : SIXEL_LSO2_GAIN_STANDARD;
                fs_test_reference(pixels, palette, colors,
                    request.method_for_scan == SIXEL_SCAN_SERPENTINE, expect,
                    lookup, method, options.lso2_gain ==
                    SIXEL_LSO2_GAIN_SMALL_ERROR);
                if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
                    fprintf(stderr, "%s\n",
                            sixel_helper_get_additional_message());
                    goto end;
                }
                for (i = 0; i < fs_test_count; ++i) {
                    if (expect[i] == actual[i]) continue;
                    fprintf(stderr, "FHEDT R%d mode %d scan %d pixel %zu:"
                        " expected %u, GPU %u\n", sizes[r], mode, scan, i,
                        (unsigned int)expect[i], (unsigned int)actual[i]);
                    goto end;
                }
            }
        }
    }
    /* The palette sites collide on the grid. The query is one binary32
     * step closer to site 1, but the ordinary FP32 distances round equal. */
    prepare.reqcolor = request.ncolors = 2;
    prepare.fhedt_refine = request.fhedt_refine = 1;
    prepare.fhedt_use_dist2 = request.fhedt_use_dist2 = 0;
    request.palette_float_size = 6u * sizeof(float);
    request.width = request.height = 1;
    request.pixel_count = 1;
    pixels[0] = 0x1.000002p-12f;
    pixels[2] = 0.0f;
    if (lookup->vtbl->prepare(lookup, &prepare) != SIXEL_OK) goto end;
    for (i = 0; i < 2; ++i) {
        pixels[1] = i == 0 ? 0x1p-4f : -0x1p-4f;
        if (lookup->vtbl->map_pixel(lookup, (unsigned char const *)pixels)
                != 1 || sixel_gpu_palette_apply(&request) != SIXEL_OK ||
                actual[0] != 1) {
            fprintf(stderr, "FHEDT near tie %zu did not select site 1\n", i);
            goto end;
        }
    }
    if (method == SIXEL_DIFFUSE_SIERRA1 || method == SIXEL_DIFFUSE_SIERRA2 ||
            method == SIXEL_DIFFUSE_SIERRA3) {
        /* The first tap is the only nonzero contribution. At the boundary
         * and above, the received tap moves the second pixel to green. */
        request.width = 2;
        request.pixel_count = 2;
        request.method_for_scan = SIXEL_SCAN_RASTER;
        request.fhedt_resolution = 64;
        request.fhedt_refine = 0;
        options.diffusion_deadzone = 5.0;
        palette[3] = 0.0f;
        pixels[3] = pixels[5] = 0.0f;
        if (method == SIXEL_DIFFUSE_SIERRA3) {
            /* The 5/32 tap needs a different binary32 sender. */
            palette[4] = 0.3f;
            pixels[0] = 0x1.3ec460p-9f;
            pixels[1] = 0x1.c2fb42p-4f;
            pixels[2] = 0x1.ecd4aap-5f;
            pixels[4] = 0.142f;
        } else {
            palette[4] = 0.2f;
            reciprocal_tap = method == SIXEL_DIFFUSE_SIERRA1 ? 2.0f : 4.0f;
            pixels[0] = 0x1.8e757ap-12f * reciprocal_tap;
            pixels[1] = 0x1.253bdcp-6f * reciprocal_tap;
            pixels[2] = 0x1.0624dep-7f * reciprocal_tap;
            pixels[4] = 0.09f;
        }
        sender_green = pixels[1];
        for (i = 0; i < sizeof(deadzone_scales) / sizeof(*deadzone_scales);
                ++i) {
            pixels[1] = sender_green * deadzone_scales[i];
            second = i == 0 ? 0 : 1;
            status = sixel_gpu_palette_apply(&request);
            if (status != SIXEL_OK) {
                fprintf(stderr, "FHEDT Sierra deadzone dispatch: %s\n",
                        sixel_helper_get_additional_message());
                goto end;
            }
            if (actual[0] != 0 || actual[1] != second) {
                fprintf(stderr, "FHEDT Sierra deadzone case %u: "
                        "expected 0,%u, GPU %u,%u\n", (unsigned int)i,
                        (unsigned int)second, (unsigned int)actual[0],
                        (unsigned int)actual[1]);
                goto end;
            }
        }
    }
    result = 0;
end:
    if (lookup != NULL) lookup->vtbl->unref(lookup);
    sixel_allocator_unref(allocator);
    return result;
}
#endif

static int
fs_test_metal_float32_indexes(char const *mode)
{
#if defined(HAVE_METAL)
    static float const initial_palette[] = {
        0.125f, 0.375f, 0.250f,
        0.875f, 0.250f, 0.500f,
        0.375f, 0.875f, 0.875f
    };
    static int const scans[] = { SIXEL_SCAN_RASTER, SIXEL_SCAN_SERPENTINE };
    static int const tile_sizes[] = { 15, 16, 17, 32, 33, 256 };
    float pixels[fs_test_count * 3], palette[256 * 3];
    sixel_index_t expect[fs_test_count], actual[fs_test_count];
    sixel_gpu_fs_rgbf32_request_t request;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_gpu_lookup_rgbf32_interface_t *lookup;
    sixel_gpu_cell_lookup_rgbf32_interface_t *cell_lookup;
    sixel_gpu_point_lookup_rgbf32_interface_t *point_lookup;
    sixel_gpu_blockcull_rgbf32_interface_t *tile_lookup;
    sixel_dither_policy_options_t options;
    sixel_factory_t *factory;
    sixel_allocator_t *allocator;
    sixel_gpu_fs_dither_rgbf32_interface_t *fs;
    char const *cell_class;
    void *service, *object;
    unsigned int i, scan, hash, pass, passes;
    SIXELSTATUS status;
    int result, ordered, blockcull, cell;
    char const *point_class;
#endif

    (void)mode;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    status = sixel_factory_get_default(&service);
    if (status != SIXEL_OK) {
        sixel_allocator_unref(allocator);
        return 1;
    }
    ordered = strcmp(mode, "--ordered") == 0;
    blockcull = strcmp(mode, "--blockcull") == 0;
    cell_class = NULL;
    if (strcmp(mode, "--5bit") == 0)
        cell_class = "lookup/5bit.metal.float32";
    if (strcmp(mode, "--6bit") == 0)
        cell_class = "lookup/6bit.metal.float32";
    if (strcmp(mode, "--gridlut") == 0)
        cell_class = "lookup/gridlut.metal.float32";
    if (strcmp(mode, "--certlut") == 0)
        cell_class = "lookup/certlut.metal.float32";
    point_class = NULL;
    if (strcmp(mode, "--eytzinger") == 0)
        point_class = "lookup/eytzinger.metal.float32";
    if (strcmp(mode, "--vptree") == 0)
        point_class = "lookup/vptree.metal.float32";
    if (strcmp(mode, "--rbc") == 0)
        point_class = "lookup/rbc.metal.float32";
    if (strcmp(mode, "--mahalanobis") == 0)
        point_class = "lookup/mahalanobis.metal.float32";
    if (strcmp(mode, "--delaunay") == 0)
        point_class = "lookup/delaunay.metal.float32";
    cell = cell_class != NULL || point_class != NULL;
    cell_lookup = NULL;
    point_lookup = NULL;
    lookup = NULL;
    tile_lookup = NULL;
    factory = service;
    status = factory->vtbl->create(factory, "dither/fs.metal.float32",
                                    allocator, &object);
    fs = status == SIXEL_OK ? object : NULL;
    if (ordered && status == SIXEL_OK) {
        status = factory->vtbl->create(factory, "lookup/ordered.metal.float32",
                                       allocator, &object);
        if (status == SIXEL_OK) lookup = object;
    } else if (blockcull && status == SIXEL_OK) {
        status = factory->vtbl->create(factory,
            "lookup/blockcull.metal.float32", allocator, &object);
        if (status == SIXEL_OK) tile_lookup = object;
    } else if (point_class != NULL && status == SIXEL_OK) {
        status = factory->vtbl->create(factory,
            point_class, allocator, &object);
        if (status == SIXEL_OK) point_lookup = object;
    } else if (cell && status == SIXEL_OK) {
        status = factory->vtbl->create(factory, cell_class,
                                       allocator, &object);
        if (status == SIXEL_OK) cell_lookup = object;
    }
    factory->vtbl->unref(factory);
    sixel_allocator_unref(allocator);
    if (status != SIXEL_OK) {
        if (fs != NULL) fs->vtbl->unref(fs);
        return 1;
    }

    memset(&options, 0, sizeof(options));
    options.clamp_policy = SIXEL_DITHER_CLAMP_NONE;
    options.clamp_threshold = 1.01;
    request.pixels = pixels;
    request.palette = palette;
    request.width = fs_test_width;
    request.height = fs_test_height;
    request.ncolors = ordered ? 33 : fs_test_colors;
    request.options = &options;
    request.lookup_program = NULL;
    hash = 1;
    for (i = 0; i < fs_test_count * 3u; ++i) {
        hash = hash * 1664525u + 1013904223u;
        pixels[i] = (float)(hash >> 8) * 0x1.4p-24f - 0.125f;
    }
    memcpy(palette, initial_palette, sizeof(initial_palette));
    for (i = fs_test_colors * 3u; i < sizeof(palette) / sizeof(*palette); ++i) {
        hash = hash * 1664525u + 1013904223u;
        palette[i] = (float)(hash >> 8) * 0x1p-24f;
    }
    /* Duplicate a color across scan lanes to exercise the first-index tie. */
    if (blockcull || cell) {
        memcpy(palette + 15u * 3u, initial_palette, 3u * sizeof(float));
    }
    result = 1;
    if (lookup != NULL) {
        status = lookup->vtbl->describe_program(lookup, request.ncolors,
                                               &program);
        if (status != SIXEL_OK) goto end;
        request.lookup_program = &program;
    }
    passes = blockcull || cell ? sizeof(tile_sizes) / sizeof(*tile_sizes) : 1u;
    for (pass = 0; pass < passes; ++pass) {
        if (tile_lookup != NULL) {
            request.ncolors = tile_sizes[pass];
            status = tile_lookup->vtbl->describe_program(tile_lookup,
                request.ncolors, &program);
            if (status != SIXEL_OK) {
                fprintf(stderr, "%s\n",
                        sixel_helper_get_additional_message());
                if (status == SIXEL_NOT_IMPLEMENTED) result = 77;
                goto end;
            }
            request.lookup_program = &program;
        }
        if (cell_lookup != NULL) {
            request.ncolors = tile_sizes[pass];
            status = cell_lookup->vtbl->describe_program(cell_lookup,
                request.ncolors, &program);
            if (status != SIXEL_OK) goto end;
            request.lookup_program = &program;
        }
        if (point_lookup != NULL) {
            request.ncolors = tile_sizes[pass];
            status = point_lookup->vtbl->describe_program(point_lookup,
                request.ncolors, &program);
            if (status != SIXEL_OK) goto end;
            request.lookup_program = &program;
        }
        for (scan = 0; scan < sizeof(scans) / sizeof(scans[0]); ++scan) {
            request.scan = scans[scan];
            fs_test_reference(pixels, palette, request.ncolors,
                              scan != 0u, expect, NULL, SIXEL_DIFFUSE_FS, 0);
            status = cell ?
                fs->vtbl->apply_cells(fs, &request, NULL, 0, actual) :
                fs->vtbl->apply(fs, &request, actual);
            if (status != SIXEL_OK ||
                    memcmp(expect, actual, sizeof(actual)) != 0) {
                fprintf(stderr, "Phased FS differs for scan %d, %d colors\n",
                    request.scan, request.ncolors);
                goto end;
            }
        }
    }
    if (strcmp(mode, "--certlut") == 0 || point_class != NULL) {
        /* Dot rounding ties at this pixel, even though the exact winner
         * is register 1 and the corner distances can distinguish them. */
        pixels[0] = 0.1875f;
        pixels[1] = pixels[2] = 0.55f;
        palette[0] = 0.1875f - 0x1p-15f;
        palette[3] = palette[0] + 0x1p-26f;
        palette[1] = palette[2] = palette[4] = palette[5] = 0.5f;
        request.width = request.height = 1;
        request.ncolors = 2;
        request.lookup_program = NULL;
        if (fs->vtbl->apply(fs, &request, expect) != SIXEL_OK ||
                expect[0] != 0) goto end;
        status = point_class != NULL
            ? point_lookup->vtbl->describe_program(point_lookup, 2, &program)
            : cell_lookup->vtbl->describe_program(cell_lookup, 2, &program);
        if (status != SIXEL_OK) goto end;
        request.lookup_program = &program;
        if (fs->vtbl->apply_cells(fs, &request, NULL, 0, actual) != SIXEL_OK ||
                actual[0] != expect[0]) goto end;
    }
    result = 0;
end:
    if (point_lookup != NULL) point_lookup->vtbl->unref(point_lookup);
    if (cell_lookup != NULL) cell_lookup->vtbl->unref(cell_lookup);
    if (tile_lookup != NULL) tile_lookup->vtbl->unref(tile_lookup);
    if (lookup != NULL) lookup->vtbl->unref(lookup);
    fs->vtbl->unref(fs);
    return result;
#else
    return 77;
#endif
}

int
test_fs_metal_float32_indexes(int argc, char **argv)
{
    int result;

#if defined(HAVE_METAL)
    if (argc == 2 && strcmp(argv[1], "--fhedt") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_FS);
    if (argc == 2 && strcmp(argv[1], "--fhedt-atkinson") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_ATKINSON);
    if (argc == 2 && strcmp(argv[1], "--fhedt-jajuni") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_JAJUNI);
    if (argc == 2 && strcmp(argv[1], "--fhedt-stucki") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_STUCKI);
    if (argc == 2 && strcmp(argv[1], "--fhedt-burkes") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_BURKES);
    if (argc == 2 && strcmp(argv[1], "--fhedt-sierra1") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_SIERRA1);
    if (argc == 2 && strcmp(argv[1], "--fhedt-sierra2") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_SIERRA2);
    if (argc == 2 && strcmp(argv[1], "--fhedt-sierra3") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_SIERRA3);
    if (argc == 2 && strcmp(argv[1], "--fhedt-lso2") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_LSO2);
#endif
    if (argc == 2) return fs_test_metal_float32_indexes(argv[1]);
    result = fs_test_metal_float32_indexes("");
    if (result != 0) return result;
    return fs_test_metal_float32_indexes("--5bit") ||
        fs_test_metal_float32_indexes("--6bit") ||
        fs_test_metal_float32_indexes("--gridlut") ||
        fs_test_metal_float32_indexes("--certlut") ||
        fs_test_metal_float32_indexes("--eytzinger") ||
        fs_test_metal_float32_indexes("--vptree") ||
        fs_test_metal_float32_indexes("--rbc") ||
        fs_test_metal_float32_indexes("--mahalanobis") ||
        fs_test_metal_float32_indexes("--delaunay");
}

int
test_vulkan_float32_fhedt_phases(int argc, char **argv)
{
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    if (argc == 2 && strcmp(argv[1], "--fs") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_FS);
    if (argc == 2 && strcmp(argv[1], "--atkinson") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_ATKINSON);
    if (argc == 2 && strcmp(argv[1], "--jajuni") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_JAJUNI);
    if (argc == 2 && strcmp(argv[1], "--stucki") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_STUCKI);
    if (argc == 2 && strcmp(argv[1], "--burkes") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_BURKES);
    if (argc == 2 && strcmp(argv[1], "--sierra1") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_SIERRA1);
    if (argc == 2 && strcmp(argv[1], "--sierra2") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_SIERRA2);
    if (argc == 2 && strcmp(argv[1], "--sierra3") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_SIERRA3);
    if (argc == 2 && strcmp(argv[1], "--lso2") == 0)
        return fs_test_fhedt_indexes(SIXEL_DIFFUSE_LSO2);
    return 1;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
