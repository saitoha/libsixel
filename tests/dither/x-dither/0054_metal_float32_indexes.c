/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "src/dither.h"
#include "src/gpu-palette.h"
#include "src/palette.h"

#if defined(HAVE_METAL)
#include <sys/mman.h>

static float
test_x_noise(unsigned int x, unsigned int y, unsigned int channel)
{
    unsigned int phase;

    phase = ((x + channel * 29U) ^ (y * 149U)) * 1234U;
    return 0.5f * ((float)(phase % 512U) / 256.0f - 1.0f);
}

static int
test_x_frame(sixel_allocator_t *allocator,
    sixel_gpu_positional_dither_rgbf32_interface_t *dither, int width,
    int height, sixel_gpu_lookup_rgbf32_program_view_t const *view, int scratch)
{
    /* Adjacent FP32 values and a duplicate exercise distance repairs.
     * The other entries distinguish ordinary and extended queries. */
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
    sixel_dither_t *cpu;
    sixel_palette_float32_entries_request_t entries;
    unsigned char bytes[15] = { 0 };
    float *pixels, noise;
    sixel_index_t *expected, *indexes;
    unsigned int i, c, count, stride;
    size_t pixel_bytes;
    SIXELSTATUS status;
    int result;

    stride = (unsigned int)width;
    count = stride * (unsigned int)height;
    pixel_bytes = (size_t)count * 3U * sizeof(*pixels);
    pixels = mmap(NULL, pixel_bytes, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANON, -1, 0);
    if (pixels == MAP_FAILED) return 1;
    indexes = mmap(NULL, count, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANON, -1, 0);
    if (indexes == MAP_FAILED) {
        (void)munmap(pixels, pixel_bytes);
        return 1;
    }
    for (i = 0; i < count; ++i) {
        for (c = 0; c < 3; ++c) {
            noise = test_x_noise(i % stride, i / stride, c);
            pixels[3U * i + c] = targets[i % 6][c] - noise * (32.0f / 255.0f);
        }
    }
    status = sixel_dither_new(&cpu, 5, allocator);
    if (status != SIXEL_OK) {
        (void)munmap(indexes, count);
        (void)munmap(pixels, pixel_bytes);
        return 1;
    }
    sixel_dither_set_palette(cpu, bytes);
    sixel_dither_set_diffusion_type(cpu, SIXEL_DIFFUSE_X_DITHER);
    sixel_dither_set_lut_policy(cpu, SIXEL_LUT_POLICY_NONE);
    sixel_dither_set_pixelformat(cpu, SIXEL_PIXELFORMAT_RGBFLOAT32);
    cpu->gpu_policy = SIXEL_GPU_POLICY_OFF;
    cpu->prefer_float32 = 1;
    cpu->use_rgb101_palette = 1;
    cpu->x_dither_strength = 0.5f;
    cpu->x_dither_strength_override = 1;
    /* Keep the original FP32 entries and their register order. */
    entries.entries = palette;
    entries.colors = 5;
    entries.depth = 3 * (int)sizeof(float);
    result = 1;
    expected = NULL;
    status = cpu->palette->vtbl->init_entries_float32(cpu->palette, &entries);
    if (status == SIXEL_OK)
        status = sixel_palette_prepare_rgb101(cpu->palette,
            SIXEL_COLORSPACE_SRGB, SIXEL_PALETTE_OUTPUT_LEGACY);
    if (status == SIXEL_OK)
        expected = sixel_dither_apply_palette(cpu, (unsigned char *)pixels,
            width, height);
    if (expected == NULL) {
        fprintf(stderr, "CPU apply failed: %s\n",
            sixel_helper_get_additional_message());
        goto end;
    }
    if (scratch) {
        status = dither->vtbl->apply_in_scratch(dither, pixels, width, height,
            palette, 5, 0.5f, 1, view, indexes);
    } else if (view != NULL) {
        status = dither->vtbl->apply_with_lookup(dither, pixels, width, height,
            palette, 5, 0.5f, 1, view, indexes);
    } else {
        status = dither->vtbl->apply(dither, pixels, width, height, palette, 5,
            0.5f, 1, indexes);
    }
    if (status != SIXEL_OK) {
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        goto end;
    }
    for (i = 0; i < count; ++i) {
        if (indexes[i] != expected[i]) {
            fprintf(stderr, "%dx%d index %u: expected %u, got %u\n",
                width, height, i, (unsigned int)expected[i],
                (unsigned int)indexes[i]);
            goto end;
        }
    }
    if (!scratch && view != NULL && count > 4096U) {
        /* A failed exact repair must leave caller-owned storage intact. */
        pixels[0] = NAN;
        memset(indexes, 17, count);
        status = dither->vtbl->apply_with_lookup(dither, pixels, width, height,
            palette, 5, 0.5f, 1, view, indexes);
        if (status == SIXEL_OK) goto end;
        for (i = 0; i < count; ++i) {
            if (indexes[i] != 17U) goto end;
        }
    }
    result = 0;
end:
    if (expected != NULL) sixel_allocator_free(allocator, expected);
    sixel_dither_unref(cpu);
    (void)munmap(indexes, count);
    (void)munmap(pixels, pixel_bytes);
    return result;
}
#endif

int
test_x_dither_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_gpu_positional_dither_rgbf32_interface_t *dither;
    sixel_gpu_lookup_rgbf32_interface_t *lookup;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_gpu_lookup_rgbf32_program_view_t const *view;
    void *service, *object, *provider;
    SIXELSTATUS status;
    int result;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
    if (status != SIXEL_OK) return 1;
    status = sixel_components_getservice("services/factory", &service);
    if (status == SIXEL_OK) {
        factory = service;
        status = factory->vtbl->create(factory, "dither/x_dither.metal.float32",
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
        factory->vtbl->unref(factory);
    }
    if (status != SIXEL_OK) {
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        sixel_allocator_unref(allocator);
        return 1;
    }
    dither = object;
    /* Cross the 512-coordinate period separately on both axes. */
    result = test_x_frame(allocator, dither, 515, 2, view, 0) ||
        test_x_frame(allocator, dither, 2, 514, view, 0);
    /* Exercise sparse overflow with shared input and output tails. */
    if (result == 0 && view != NULL) {
        result = test_x_frame(allocator, dither, 1025, 17, view, 0) ||
            test_x_frame(allocator, dither, 1025, 17, view, 1);
    }
    dither->vtbl->unref(dither);
    sixel_allocator_unref(allocator);
    return result;
#else
    return 77;
#endif
}
