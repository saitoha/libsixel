/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "src/factory.h"
#include "src/gpu-palette.h"

int
test_certlut_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static int const sizes[] = { 2, 16, 256, 256, 256 };
    static int const methods[] = {
        SIXEL_DIFFUSE_NONE, SIXEL_DIFFUSE_A_DITHER, SIXEL_DIFFUSE_X_DITHER,
        SIXEL_DIFFUSE_BLUENOISE_DITHER
    };
    enum { count = 4112 };
    float pixels[count][3], palette[256][3];
    unsigned char bytes[256 * 3];
    sixel_index_t actual[count];
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_lookup_policy_interface_t *cpu;
    sixel_lookup_policy_prepare_request_t prepare;
    sixel_gpu_palette_request_t request;
    sixel_dither_policy_options_t blue;
    void *object;
    uint32_t rng;
    unsigned int pass, method, methods_count;
    int i, c, repeat, expected, result;

    (void)argc;
    (void)argv;
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    result = 1;
    cpu = NULL;
    if (sixel_factory_get_default(&object) != SIXEL_OK) goto end;
    factory = object;
    if (factory->vtbl->create(factory, "lookup/certlut.float32",
            allocator, &object) == SIXEL_OK) cpu = object;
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
    request.lut_policy = SIXEL_LUT_POLICY_CERTLUT;
    request.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.allocator = allocator;
    request.pixels = (unsigned char const *)pixels;
    request.width = count;
    request.height = 1;
    request.pixel_count = count;
    request.palette_float = palette[0];
    request.palette_float_depth = sizeof(palette[0]);
    request.palette_float_size = sizeof(palette);
    request.dest = actual;
    request.positional_strength_override = 1;
    memset(&blue, 0, sizeof(blue));
    blue.bluenoise_size = 64;
    request.bluenoise_fp32_options = &blue;

    rng = 7U;
    for (pass = 0; pass < sizeof(sizes) / sizeof(*sizes); ++pass) {
        prepare.reqcolor = request.ncolors = sizes[pass];
        for (i = 0; i < request.ncolors; ++i) {
            for (c = 0; c < 3; ++c) {
                rng = rng * 1664525U + 1013904223U;
                palette[i][c] = (float)(rng >> 8) * 0x1p-24f;
            }
        }
        for (i = 0; i < count; ++i) {
            for (c = 0; c < 3; ++c) {
                rng = rng * 1664525U + 1013904223U;
                pixels[i][c] = (float)(rng >> 8) * 0x1.4p-24f - 0.125f;
            }
        }
        if (pass == 0) {
            /* The CPU visits register 1 first. Overflow the repair list. */
            memset(palette, 0, sizeof(palette));
            palette[0][0] = 1.0f;
            for (i = 0; i < count; ++i) {
                pixels[i][0] = 0.5f;
                pixels[i][1] = pixels[i][2] = 0.0f;
            }
        } else {
            memcpy(palette[1], palette[0], sizeof(palette[0]));
            memcpy(pixels[0], palette[1], sizeof(pixels[0]));
            pixels[1][0] = FLT_MAX;
            pixels[2][0] = NAN;
            if (pass == 4) palette[5][2] = NAN;
        }

        if (cpu->vtbl->prepare(cpu, &prepare) != SIXEL_OK) goto end;
        /* Zero strength preserves the exact bisector in the first pass. */
        methods_count = pass < 4 ? sizeof(methods) / sizeof(*methods) : 1U;
        for (method = 0; method < methods_count; ++method) {
            request.method_for_diffuse = methods[method];
            for (repeat = 0; repeat < 2; ++repeat) {
                if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
                    fprintf(stderr, "certlut Metal method %d failed: %s\n",
                        methods[method],
                        sixel_helper_get_additional_message());
                    goto end;
                }
                for (i = 0; i < count; ++i) {
                    expected = cpu->vtbl->map_pixel(cpu,
                        (unsigned char const *)pixels[i]);
                    if ((int)actual[i] != expected) {
                        fprintf(stderr, "certlut method %d pass %u pixel %d: "
                            "CPU %d Metal %u\n", methods[method], pass, i,
                            expected, (unsigned int)actual[i]);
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
