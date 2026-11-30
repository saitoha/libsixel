/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <stdio.h>
#include <string.h>

#include "src/gpu-palette.h"

#if defined(HAVE_METAL)
static float
test_a_noise(unsigned int x, unsigned int y, unsigned int channel)
{
    unsigned int phase;

    phase = (x + channel * 67U + y * 236U) * 119U;
    return 0.5f * ((float)(phase % 256U) / 128.0f - 1.0f);
}
#endif

int
test_a_dither_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    /* The first two palette entries are one FP32 step apart. The
     * duplicate checks ties, and FLT_MAX needs a double-distance repair. */
    static float const palette[] = {
        0.5f, 0.25f, -0.125f,
        0x1.000002p-1f, 0.25f, -0.125f,
        0x1.000002p-1f, 0.25f, -0.125f,
        1.25f, -0.25f, 0.75f,
        -0.5f, 0.0f, 0.0f,
    };
    static float const targets[][3] = {
        { 0.5f, 0.25f, -0.125f },
        { 0x1.000002p-1f, 0.25f, -0.125f },
        { 1.2f, -0.25f, 0.75f },
        { 0x1.000002p-1f, 0.25f, -0.125f },
        { -0.4f, 0.0f, 0.0f },
        { FLT_MAX, 0.0f, 0.0f },
    };
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_gpu_positional_dither_rgbf32_interface_t *dither;
    sixel_gpu_lookup_rgbf32_interface_t *lookup;
    sixel_gpu_cell_lookup_rgbf32_interface_t *cell;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_gpu_lookup_rgbf32_program_view_t const *view;
    void *service, *object, *provider;
    float pixels[18], query[3], noise;
    sixel_index_t expected[6], indexes[6];
    double distance, gap, minimum;
    static char const *const cell_ids[] = {
        "lookup/5bit.metal.float32", "lookup/6bit.metal.float32",
        "lookup/gridlut.metal.float32"
    };
    unsigned int i, c, k, method;
    SIXELSTATUS status;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    for (i = 0; i < 6; ++i) {
        for (c = 0; c < 3; ++c) {
            noise = test_a_noise(i % 3, i / 3, c);
            pixels[3U * i + c] = targets[i][c] - noise * (32.0f / 255.0f);
            query[c] = pixels[3U * i + c] + noise * (32.0f / 255.0f);
        }
        minimum = DBL_MAX;
        expected[i] = 0;
        for (k = 0; k < 5; ++k) {
            distance = 0.0;
            for (c = 0; c < 3; ++c) {
                gap = (double)query[c] - (double)palette[3U * k + c];
                distance += gap * gap;
            }
            if (distance < minimum) {
                minimum = distance;
                expected[i] = (sixel_index_t)k;
            }
        }
    }
    status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
    if (status != SIXEL_OK) return 1;
    status = sixel_components_getservice("services/factory", &service);
    if (status == SIXEL_OK) {
        factory = service;
        status = factory->vtbl->create(factory, "dither/a_dither.metal.float32",
            allocator, &object);
        view = NULL;
        if (status == SIXEL_OK && argc == 2 &&
                strcmp(argv[1], "--ordered") == 0) {
            status = factory->vtbl->create(factory,
                "lookup/ordered.metal.float32", allocator, &provider);
            if (status == SIXEL_OK) {
                lookup = provider;
                status = lookup->vtbl->describe_program(lookup, 5, &program);
                lookup->vtbl->unref(lookup);
                view = &program;
            }
            if (status != SIXEL_OK) {
                dither = object;
                dither->vtbl->unref(dither);
            }
        }
        if (status == SIXEL_OK) {
            dither = object;
            status = view == NULL
                ? dither->vtbl->apply(dither, pixels, 3, 2,
                    palette, 5, 0.5f, 1, indexes)
                : dither->vtbl->apply_with_lookup(dither, pixels, 3, 2,
                    palette, 5, 0.5f, 1, view, indexes);
            if (view == NULL) {
                for (method = 0; status == SIXEL_OK &&
                        method < sizeof(cell_ids) / sizeof(*cell_ids);
                        ++method) {
                    if (memcmp(expected, indexes, sizeof(expected)) != 0) {
                        sixel_helper_set_additional_message(
                            "A-dither indexes differ from the CPU oracle.");
                        status = SIXEL_LOGIC_ERROR;
                        break;
                    }
                    status = factory->vtbl->create(factory, cell_ids[method],
                        allocator, &provider);
                    if (status != SIXEL_OK) break;
                    cell = provider;
                    status = cell->vtbl->describe_program(cell, 5, &program);
                    cell->vtbl->unref(cell);
                    if (status == SIXEL_OK)
                        status = dither->vtbl->apply_with_lookup(dither,
                            pixels, 3, 2, palette, 5, 0.5f, 1, &program,
                            indexes);
                }
            }
            dither->vtbl->unref(dither);
        }
        factory->vtbl->unref(factory);
    }
    sixel_allocator_unref(allocator);
    if (status != SIXEL_OK) {
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        return 1;
    }
    for (i = 0; i < 6; ++i) {
        if (indexes[i] != expected[i]) {
            fprintf(stderr, "index %u: expected %u, got %u\n",
                i, (unsigned int)expected[i], (unsigned int)indexes[i]);
            return 1;
        }
    }
    return 0;
#else
    return 77;
#endif
}
