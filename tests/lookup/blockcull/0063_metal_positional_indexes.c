/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <string.h>

#include "src/dither.h"
#include "src/factory.h"
#include "src/gpu-palette.h"
#include "src/gpu-program.h"
#include "src/palette.h"

#if defined(HAVE_METAL)
enum { bc_test_width = 67, bc_test_height = 66 };
enum { bc_test_pixels = bc_test_width * bc_test_height };

static int
test_blockcull_positional_frame(sixel_allocator_t *allocator, int method,
    int colors, float const *palette, float *pixels)
{
    sixel_dither_t *dither;
    sixel_palette_float32_entries_request_t entries;
    unsigned char bytes[SIXEL_PALETTE_MAX * 3] = { 0 };
    unsigned char *gradient;
    sixel_index_t *indexes[2] = { NULL, NULL };
    size_t i, pass;
    int result;

    result = 1;
    gradient = NULL;
    if (sixel_dither_new(&dither, colors, allocator) != SIXEL_OK) return 1;
    sixel_dither_set_palette(dither, bytes);
    sixel_dither_set_diffusion_type(dither, method);
    sixel_dither_set_lut_policy(dither, SIXEL_LUT_POLICY_BLOCKCULL);
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_RGBFLOAT32);
    dither->prefer_float32 = 1;
    dither->use_rgb101_palette = 1;
    dither->a_dither_strength_override = 1;
    dither->a_dither_strength = 0.27f;
    dither->x_dither_strength_override = 1;
    dither->x_dither_strength = 0.37f;
    dither->bluenoise_channel_override = 1;
    dither->bluenoise_channel_rgb = 1;
    dither->bluenoise_gradient_factor_override = 1;
    dither->bluenoise_gradient_factor = 1.25f;
    entries.entries = palette;
    entries.colors = colors;
    entries.depth = 3 * (int)sizeof(float);
    if (dither->palette->vtbl->init_entries_float32(dither->palette,
            &entries) != SIXEL_OK ||
            sixel_palette_prepare_rgb101(dither->palette,
                SIXEL_COLORSPACE_SRGB, SIXEL_PALETTE_OUTPUT_LEGACY) !=
                    SIXEL_OK) {
        goto end;
    }
    for (pass = 0; pass < 2; ++pass) {
        if (method == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
            /* Keep the rightmost column and bottom row outside the hint. */
            gradient = sixel_allocator_malloc(allocator,
                (bc_test_width - 1U) * (bc_test_height - 1U));
            if (gradient == NULL) goto end;
            for (i = 0; i < (bc_test_width - 1U) * (bc_test_height - 1U); ++i)
                gradient[i] = (unsigned char)(i * 47U);
            if (sixel_dither_set_bluenoise_gradient_map_hint(dither, gradient,
                    (bc_test_width - 1U) * (bc_test_height - 1U),
                    bc_test_width - 1, bc_test_height - 1) != SIXEL_OK) {
                goto end;
            }
            gradient = NULL;
        }
        dither->gpu_policy = pass == 0
            ? SIXEL_GPU_POLICY_OFF : SIXEL_GPU_POLICY_FORCE;
        indexes[pass] = sixel_dither_apply_palette(dither,
            (unsigned char *)pixels, bc_test_width, bc_test_height);
        if (indexes[pass] == NULL) goto end;
    }
    if (colors == 256 && indexes[0][bc_test_pixels - 1] != 255U) {
        fprintf(stderr, "fixture did not reach register 255\n");
        goto end;
    }
    for (i = 0; i < bc_test_pixels; ++i) {
        if (indexes[0][i] != indexes[1][i]) {
            fprintf(stderr, "%d colors, pixel %u: CPU %u, Metal %u\n",
                colors, (unsigned int)i, (unsigned int)indexes[0][i],
                (unsigned int)indexes[1][i]);
            goto end;
        }
    }
    result = 0;
end:
    if (result != 0)
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
    if (gradient != NULL) sixel_allocator_free(allocator, gradient);
    for (pass = 0; pass < 2; ++pass)
        if (indexes[pass] != NULL)
            sixel_allocator_free(allocator, indexes[pass]);
    sixel_dither_unref(dither);
    return result;
}
#endif

int
test_blockcull_metal_positional_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static int const sizes[] = { 16, 33, 256 };
    sixel_gpu_device_interface_t *device;
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    SIXELSTATUS status;
    void *service;
    float palette[SIXEL_PALETTE_MAX * 3], pixels[bc_test_pixels * 3];
    unsigned int seed;
    int method, result;
    size_t i, color;

    if (sixel_gpu_device_acquire(&device) != SIXEL_OK) return 77;
    device->vtbl->unref(device);
    if (argc != 2) return 1;
    if (strcmp(argv[1], "a_dither") == 0) {
        method = SIXEL_DIFFUSE_A_DITHER;
    } else if (strcmp(argv[1], "x_dither") == 0) {
        method = SIXEL_DIFFUSE_X_DITHER;
    } else if (strcmp(argv[1], "bluenoise") == 0) {
        method = SIXEL_DIFFUSE_BLUENOISE_DITHER;
    } else {
        return 1;
    }

    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    status = sixel_factory_get_default(&service);
    if (status == SIXEL_OK) {
        factory = service;
        status = sixel_gpu_palette_describe_rgbf32_lookup(factory, allocator,
            SIXEL_LUT_POLICY_BLOCKCULL, sizes[0], &program);
        factory->vtbl->unref(factory);
    }
    if (status != SIXEL_OK) {
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        sixel_allocator_unref(allocator);
        return status == SIXEL_NOT_IMPLEMENTED ? 77 : 1;
    }

    seed = 73U;
    for (i = 0; i < sizeof(palette) / sizeof(*palette); ++i) {
        seed = seed * 1664525U + 1013904223U;
        palette[i] = (float)(seed >> 8) * 0x1p-24f;
    }
    /* A duplicate and fractional queries exercise exact host tie repair. */
    memcpy(palette + 3, palette, 3U * sizeof(float));
    for (i = 0; i < sizeof(pixels) / sizeof(*pixels); ++i) {
        seed = seed * 1664525U + 1013904223U;
        pixels[i] = (float)(seed >> 8) * 0x1.4p-24f - 0.125f;
    }
    /* Give the final pixel a stable match to the highest byte index. */
    palette[3U * 255U] = 1.5f;
    palette[3U * 255U + 1U] = -0.5f;
    palette[3U * 255U + 2U] = 0.5f;
    memcpy(pixels + 3U * (bc_test_pixels - 1U), palette + 3U * 255U,
           3U * sizeof(float));
    result = 0;
    for (i = 0; i < sizeof(sizes) / sizeof(*sizes); ++i) {
        /* Overflow the sparse list while keeping a real register 255. */
        if (sizes[i] == 256)
            for (color = 1; color < 254U; color += 2U)
                memcpy(palette + 3U * color, palette + 3U * (color - 1U),
                       3U * sizeof(float));
        result = test_blockcull_positional_frame(allocator, method, sizes[i],
                                                palette, pixels);
        if (result != 0) break;
    }
    sixel_allocator_unref(allocator);
    return result;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
