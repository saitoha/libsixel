/* SPDX-License-Identifier: MIT */
/*
 * Policy: docs/encoder/palette-application/lookup-policy/mahalanobis.md
 */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <sixel.h>
#if defined(HAVE_METAL)
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "src/factory.h"
#include "src/gpu-palette.h"
#endif

int
test_mahalanobis_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static int const methods[] = {
        SIXEL_DIFFUSE_NONE, SIXEL_DIFFUSE_A_DITHER, SIXEL_DIFFUSE_X_DITHER,
        SIXEL_DIFFUSE_BLUENOISE_DITHER
    };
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
    int pass, i, c, expected, result;

    (void)argc;
    (void)argv;
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    result = 1;
    cpu = NULL;
    if (sixel_factory_get_default(&object) != SIXEL_OK) goto end;
    factory = object;
    if (factory->vtbl->create(factory, "lookup/mahalanobis.float32", allocator,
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
    request.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    request.lut_policy = SIXEL_LUT_POLICY_MAHALANOBIS;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.allocator = allocator;
    request.pixels = (unsigned char const *)pixels;
    request.width = request.pixel_count = count;
    request.height = 1;
    request.palette_float = palette[0];
    request.palette_float_depth = sizeof(palette[0]);
    request.palette_float_size = sizeof(palette);
    request.dest = actual;
    /* Zero strength preserves the cross-cluster tie in each consumer. */
    request.positional_strength_override = 1;
    memset(&blue, 0, sizeof(blue));
    blue.bluenoise_size = 64;
    request.bluenoise_fp32_options = &blue;
    rng = 37U;
    for (pass = 0; pass < 4; ++pass) {
        request.ncolors = prepare.reqcolor =
            pass == 0 ? 1 : pass == 1 ? 33 : colors;
        if (pass == 1) {
            /* The CPU visits register 3 before tied register 1 because
             * the two entries belong to different clusters. All queries
             * require repair, which also overflows the sparse list. */
            memset(palette, 0, sizeof(palette));
            for (i = 0; i < colors; ++i) palette[i][2] = 1.0f;
            palette[0][0] = 0.875f;
            palette[1][0] = 0.25f;
            palette[2][0] = 0.125f;
            palette[3][0] = 0.75f;
            for (i = 0; i < 4; ++i) palette[i][2] = 0.0f;
            memset(pixels, 0, sizeof(pixels));
            for (i = 0; i < count; ++i) pixels[i][0] = 0.5f;
        } else if (pass != 3) {
            for (i = 0; i < colors; ++i) {
                for (c = 0; c < 3; ++c) {
                    rng = rng * 1664525U + 1013904223U;
                    palette[i][c] = (float)(rng >> 8) * 0x1p-24f;
                }
            }
            for (i = 0; i < count; ++i) {
                for (c = 0; c < 3; ++c) {
                    rng = rng * 1664525U + 1013904223U;
                    pixels[i][c] = (float)(rng >> 8) * 0x1p-24f;
                }
            }
            pixels[0][0] = 1.5f;
            pixels[1][1] = -0.125f;
        }
        if (cpu->vtbl->prepare(cpu, &prepare) != SIXEL_OK) goto end;
        for (method = 0; method < sizeof(methods) / sizeof(*methods);
                ++method) {
            request.method_for_diffuse = methods[method];
            if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
                fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
                goto end;
            }
            for (i = 0; i < count; ++i) {
                expected = cpu->vtbl->map_pixel(cpu,
                    (unsigned char const *)pixels[i]);
                if ((pass == 1 && expected != 3) || expected != actual[i]) {
                    fprintf(stderr, "Mahalanobis FP32 method %d pass %d "
                            "pixel %d: CPU %d Metal %u\n", methods[method],
                            pass, i, expected, (unsigned int)actual[i]);
                    goto end;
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
