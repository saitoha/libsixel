/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <string.h>

#include "src/bluenoise_64x64.h"
#include "src/factory.h"
#include "src/gpu-palette.h"

#if defined(HAVE_METAL)
enum { fs_test_width = 69, fs_test_height = 67, fs_test_colors = 3 };
enum { fs_test_count = fs_test_width * fs_test_height };

static unsigned int
fs_test_phase(int x, int y)
{
    return sixel_bn64[((y + 7) & 63) * 64 + ((x + 43) & 63)] / 64U;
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
                  int colors, int serpentine, sixel_index_t *indexes)
{
    static int const dx[4] = { 1, -1, 0, 1 };
    static int const dy[4] = { 0, 1, 1, 1 };
    static int const weight[4] = { 7, 3, 5, 1 };
    float state[fs_test_count][3], next[fs_test_count][3], q[3];
    int pass, i, x, y, sx, sy, tap, c, sender;

    for (pass = -1; pass < 8; ++pass) {
        for (i = 0; i < fs_test_count; ++i) {
            x = i % fs_test_width;
            y = i / fs_test_width;
            if (pass >= 0 && fs_test_phase(x, y) != (unsigned int)pass % 4U)
                continue;
            for (c = 0; c < 3; ++c) {
                q[c] = 0.0f;
                for (tap = 0; pass >= 0 && tap < 4; ++tap) {
                    sy = y - dy[tap];
                    sx = x - (serpentine && sy % 2 != 0 ? -1 : 1) * dx[tap];
                    if (sy < 0 || sx < 0 || sx >= fs_test_width) continue;
                    sender = sy * fs_test_width + sx;
                    q[c] += state[sender][c] * ((float)weight[tap] / 16.0f);
                }
                q[c] += pixels[i * 3 + c];
            }
            indexes[i] = fs_test_nearest(q, palette, colors);
            for (c = 0; c < 3; ++c)
                next[i][c] = q[c] - palette[indexes[i] * 3 + c];
        }
        for (i = 0; i < fs_test_count; ++i) {
            if (pass < 0 || fs_test_phase(i % fs_test_width,
                    i / fs_test_width) == (unsigned int)pass % 4U) {
                memcpy(state[i], next[i], sizeof(state[i]));
            }
        }
    }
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
    cell = cell_class != NULL;
    cell_lookup = NULL;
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
    for (i = 0; i < fs_test_count * 3U; ++i) {
        hash = hash * 1664525U + 1013904223U;
        pixels[i] = (float)(hash >> 8) * 0x1.4p-24f - 0.125f;
    }
    memcpy(palette, initial_palette, sizeof(initial_palette));
    for (i = fs_test_colors * 3U; i < sizeof(palette) / sizeof(*palette); ++i) {
        hash = hash * 1664525U + 1013904223U;
        palette[i] = (float)(hash >> 8) * 0x1p-24f;
    }
    /* Duplicate a color across scan lanes to exercise the first-index tie. */
    if (blockcull || cell) {
        memcpy(palette + 15U * 3U, initial_palette, 3U * sizeof(float));
    }
    result = 1;
    if (lookup != NULL) {
        status = lookup->vtbl->describe_program(lookup, request.ncolors,
                                               &program);
        if (status != SIXEL_OK) goto end;
        request.lookup_program = &program;
    }
    passes = blockcull || cell ? sizeof(tile_sizes) / sizeof(*tile_sizes) : 1U;
    for (pass = 0; pass < passes; ++pass) {
        if (tile_lookup != NULL) {
            request.ncolors = tile_sizes[pass];
            status = tile_lookup->vtbl->describe_program(tile_lookup,
                request.ncolors, &program);
            if (status != SIXEL_OK) goto end;
            request.lookup_program = &program;
        }
        if (cell_lookup != NULL) {
            request.ncolors = tile_sizes[pass];
            status = cell_lookup->vtbl->describe_program(cell_lookup,
                request.ncolors, &program);
            if (status != SIXEL_OK) goto end;
            request.lookup_program = &program;
        }
        for (scan = 0; scan < sizeof(scans) / sizeof(scans[0]); ++scan) {
            request.scan = scans[scan];
            fs_test_reference(pixels, palette, request.ncolors,
                              scan != 0U, expect);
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
    if (strcmp(mode, "--certlut") == 0) {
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
        if (cell_lookup->vtbl->describe_program(cell_lookup, 2, &program) !=
                SIXEL_OK) goto end;
        request.lookup_program = &program;
        if (fs->vtbl->apply_cells(fs, &request, NULL, 0, actual) != SIXEL_OK ||
                actual[0] != expect[0]) goto end;
    }
    result = 0;
end:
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

    if (argc == 2) return fs_test_metal_float32_indexes(argv[1]);
    result = fs_test_metal_float32_indexes("");
    if (result != 0) return result;
    return fs_test_metal_float32_indexes("--5bit") ||
        fs_test_metal_float32_indexes("--6bit") ||
        fs_test_metal_float32_indexes("--gridlut") ||
        fs_test_metal_float32_indexes("--certlut");
}
