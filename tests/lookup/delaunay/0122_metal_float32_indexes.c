/* SPDX-License-Identifier: MIT */
/*
 * Policy: docs/encoder/palette-application/lookup-policy/delaunay.md
 */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <sixel.h>
#if defined(HAVE_METAL)
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "src/factory.h"
#include "src/gpu-palette.h"

static float
delaunay_test_sample(uint32_t *rng)
{
    *rng = *rng * 1664525U + 1013904223U;
    return (float)(*rng >> 8) * 0x1p-24f;
}
#endif

int
test_delaunay_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static int const methods[] = {
        SIXEL_DIFFUSE_NONE, SIXEL_DIFFUSE_A_DITHER, SIXEL_DIFFUSE_X_DITHER,
        SIXEL_DIFFUSE_BLUENOISE_DITHER
    };
    static int const sizes[] = {1, 16, 33, 256, 256, 2};
    enum { count = 4097, colors = 256 };
    float palette[colors][3], pixels[count][3];
    unsigned char bytes[colors * 3];
    sixel_index_t actual[count];
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_lookup_policy_interface_t *cpu;
    sixel_lookup_policy_prepare_request_t prepare;
    sixel_gpu_palette_request_t request;
    sixel_dither_policy_options_t blue;
    size_t method;
    uint32_t rng;
    void *object;
    int pass, repeat, i, c, expected, result;

    (void)argc;
    (void)argv;
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    result = 1;
    cpu = NULL;
    if (sixel_factory_get_default(&object) != SIXEL_OK) goto end;
    factory = object;
    if (factory->vtbl->create(factory, "lookup/delaunay.float32", allocator,
            &object) == SIXEL_OK) cpu = object;
    factory->vtbl->unref(factory);
    if (cpu == NULL) goto end;

    memset(bytes, 0, sizeof(bytes));
    memset(&prepare, 0, sizeof(prepare));
    prepare.palette = bytes;
    prepare.palette_float = palette[0];
    prepare.float_depth = sizeof(palette[0]);
    prepare.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    prepare.depth = 3;
    prepare.allocator = allocator;

    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.lut_policy = SIXEL_LUT_POLICY_DELAUNAY;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.allocator = allocator;
    request.pixels = (unsigned char const *)pixels;
    request.width = request.pixel_count = count;
    request.height = 1;
    request.palette_float = palette[0];
    request.palette_float_depth = sizeof(palette[0]);
    request.dest = actual;
    /* Zero strength lets the CPU Delaunay point API supply the oracle
     * while still exercising each positional consumer and its repair. */
    request.positional_strength_override = 1;
    memset(&blue, 0, sizeof(blue));
    blue.bluenoise_size = 64;
    request.bluenoise_fp32_options = &blue;
    rng = 37U;
    for (pass = 0; pass < (int)(sizeof(sizes) / sizeof(*sizes)); ++pass) {
        request.ncolors = prepare.reqcolor = sizes[pass];
        request.palette_float_size = sizeof(palette[0]) * sizes[pass];
        if (pass == 5) {
            /* Swapped channels tie in the CPU's separately rounded sum.
             * Fusing one square into the sum can break that symmetry. */
            memset(pixels, 0, sizeof(pixels));
            palette[0][0] = palette[1][1] = 0x1.9a7b74p-2f;
            palette[0][1] = palette[1][0] = 0x1.075756p-2f;
            palette[0][2] = palette[1][2] = 0.0f;
            for (i = 0; i < count; ++i)
                pixels[i][0] = pixels[i][1] = 0x1.31522ep-14f;
        } else if (pass == 2) {
            /* All queries are tied or adjacent to the exact bisector.
             * Duplicates precede and follow both distinct winners. */
            memset(palette, 0, sizeof(palette));
            memset(pixels, 0, sizeof(pixels));
            for (i = 0; i < sizes[pass]; ++i) {
                palette[i][0] = i % 2 == 0 ? 0.75f : 0.25f;
            }
            for (i = 0; i < count; ++i) pixels[i][0] = 0.5f;
            pixels[0][0] = nextafterf(0.5f, 0.0f);
            pixels[1][0] = nextafterf(0.5f, 1.0f);
        } else {
            for (i = 0; i < sizes[pass]; ++i) {
                for (c = 0; c < 3; ++c) {
                    palette[i][c] = delaunay_test_sample(&rng);
                    if (pass == 4)
                        palette[i][c] = 0.5f + 0x1p-19f * palette[i][c];
                }
            }
            for (i = 0; i < count; ++i) {
                for (c = 0; c < 3; ++c)
                    pixels[i][c] = delaunay_test_sample(&rng);
            }
            pixels[0][0] = 1.5f;
            pixels[1][1] = -0.125f;
            pixels[2][2] = NAN;
            pixels[3][2] = INFINITY;
        }
        if (cpu->vtbl->prepare(cpu, &prepare) != SIXEL_OK) goto end;
        for (method = 0; method < sizeof(methods) / sizeof(*methods);
                ++method) {
            request.method_for_diffuse = methods[method];
            if (method == 1U && pass != 2 && pass != 5) {
                /* Nonfinite colors are only admitted by the plain mapper. */
                pixels[2][2] = 0.25f;
                pixels[3][2] = 0.75f;
            }
            for (repeat = 0; repeat < 2; ++repeat) {
                if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
                    fprintf(stderr, "Delaunay FP32 method %d pass %d "
                            "repeat %d: %s\n", methods[method], pass, repeat,
                            sixel_helper_get_additional_message());
                    goto end;
                }
                for (i = 0; i < count; ++i) {
                    expected = cpu->vtbl->map_pixel(cpu,
                        (unsigned char const *)pixels[i]);
                    if (expected != actual[i]) {
                        fprintf(stderr, "Delaunay FP32 method %d pass %d "
                            "repeat %d pixel %d: CPU %d Metal %u\n",
                            methods[method], pass, repeat, i, expected,
                            (unsigned int)actual[i]);
                        goto end;
                    }
                }
            }
        }
    }
    result = 0;
end:
    if (cpu != NULL) cpu->vtbl->unref(cpu);
    sixel_allocator_unref(allocator);
    return result;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
