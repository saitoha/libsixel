/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "src/factory.h"
#include "src/gpu-palette.h"

int
test_vptree_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static int const methods[] = {
        SIXEL_DIFFUSE_NONE, SIXEL_DIFFUSE_A_DITHER, SIXEL_DIFFUSE_X_DITHER,
        SIXEL_DIFFUSE_BLUENOISE_DITHER
    };
    enum { count = 4097, max_colors = 256 };
    float pixels[count][3], palette[max_colors][3];
    unsigned char bytes[max_colors * 3];
    sixel_index_t actual[count], exhaustive[count];
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_lookup_policy_interface_t *cpu;
    sixel_lookup_policy_prepare_request_t prepare;
    sixel_gpu_palette_request_t request;
    sixel_dither_policy_options_t blue;
    size_t method;
    void *object;
    uint32_t rng;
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
    if (factory->vtbl->create(factory, "lookup/vptree.float32", allocator,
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
    request.lut_policy = SIXEL_LUT_POLICY_VPTREE;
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
    /* Zero noise preserves the exact CPU bisector for each consumer. */
    request.positional_strength_override = 1;
    memset(&blue, 0, sizeof(blue));
    blue.bluenoise_size = 64;
    request.bluenoise_fp32_options = &blue;

    memset(palette, 0, sizeof(palette));
    palette[1][0] = 1.0f;
    for (i = 2; i < 5; ++i) palette[i][1] = 1.0f;
    for (i = 0; i < count; ++i) {
        pixels[i][0] = 0.5f;
        pixels[i][1] = pixels[i][2] = 0.0f;
    }
    rng = 7U;
    for (pass = 0; pass < 4; ++pass) {
        /* Overflow the repair list, cover a partial row, then check the
         * full 256-color table both after a rebuild and on reuse. */
        prepare.reqcolor = request.ncolors =
            pass == 0 ? 5 : pass == 1 ? 33 : max_colors;
        if (pass == 1 || pass == 2) {
            for (i = 0; i < max_colors; ++i) {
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
        }
        if (cpu->vtbl->prepare(cpu, &prepare) != SIXEL_OK) goto end;
        for (method = 0; method < sizeof(methods) / sizeof(*methods);
                ++method) {
            request.method_for_diffuse = methods[method];
            if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
                fprintf(stderr, "Metal VP-tree method %d: %s\n",
                    methods[method], sixel_helper_get_additional_message());
                goto end;
            }
            for (i = 0; i < count; ++i) {
                expected = cpu->vtbl->map_pixel(cpu,
                    (unsigned char const *)pixels[i]);
                if (expected != (int)actual[i]) {
                    fprintf(stderr,
                        "VP-tree method %d pass %d pixel %d: "
                        "CPU %d Metal %u\n",
                        methods[method], pass, i, expected,
                        (unsigned int)actual[i]);
                    goto end;
                }
            }
        }
    }
    /* The exhaustive shaders provide an independent nearest-index result
     * for displaced queries, including queries beyond the unit cube. */
    request.positional_strength = 0.5f;
    blue.bluenoise_strength = 0.5;
    for (method = 1; method < sizeof(methods) / sizeof(*methods); ++method) {
        request.method_for_diffuse = methods[method];
        request.lut_policy = SIXEL_LUT_POLICY_NONE;
        request.dest = exhaustive;
        if (sixel_gpu_palette_apply(&request) != SIXEL_OK) goto end;
        request.lut_policy = SIXEL_LUT_POLICY_VPTREE;
        request.dest = actual;
        if (sixel_gpu_palette_apply(&request) != SIXEL_OK) goto end;
        if (memcmp(actual, exhaustive, sizeof(actual)) != 0) {
            fprintf(stderr,
                "VP-tree method %d differs from exhaustive lookup\n",
                methods[method]);
            goto end;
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
