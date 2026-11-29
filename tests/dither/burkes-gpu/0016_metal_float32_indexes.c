/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <string.h>

#include "src/dither.h"
#include "src/gpu-palette.h"
#include "src/palette.h"

int
test_burkes_metal_float32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    enum { width = 131, height = 65, count = width * height, colors = 7 };
    static float const palette[] = {
        0.25f, 0.25f, 0.25f,
        0.75f, 0.25f, 0.25f,
        0.25f, 0.75f, 0.25f,
        0.25f, 0.25f, 0.75f,
        0.75f, 0.75f, 0.75f,
        0.0f, 0.0f, 0.0f,
        0x1p-128f, 0.0f, 0.0f
    };
    static float const subnormal[] = {
        0x1p-129f, 0.0f, 0.0f,
        -0x1p-129f * (1.0f / 4.0f), 0.0f, 0.0f,
        0x1.ep-130f, 0.0f, 0.0f
    };
    static float const subnormal_column[] = {
        0x1p-129f, 0.0f, 0.0f, 0x1.ep-130f, 0.0f, 0.0f
    };
    static int const scans[] = { SIXEL_SCAN_RASTER, SIXEL_SCAN_SERPENTINE };
    sixel_dither_t *dither;
    sixel_allocator_t *allocator;
    sixel_palette_float32_entries_request_t entries;
    unsigned char bytes[colors * 3] = { 0 };
    sixel_index_t *cpu, *gpu;
    float original[count * 3], pixels[count * 3];
    unsigned int i, scan, hash, axis;
    int clamp, result, tiny_width, tiny_height, tiny_count;
    float const *tiny_pixels;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    dither = NULL;
    cpu = NULL;
    gpu = NULL;
    result = 1;
    if (sixel_dither_new(&dither, colors, allocator) != SIXEL_OK) goto end;
    sixel_dither_set_palette(dither, bytes);
    sixel_dither_set_diffusion_type(dither, SIXEL_DIFFUSE_BURKES);
    sixel_dither_set_lut_policy(dither, SIXEL_LUT_POLICY_NONE);
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_RGBFLOAT32);
    dither->prefer_float32 = 1;
    dither->use_rgb101_palette = 1;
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

    /* Exercise signed and extended samples at both scanline boundaries. */
    hash = 1U;
    for (i = 0; i < count * 3U; ++i) {
        hash = hash * 1664525U + 1013904223U;
        original[i] = (float)(hash >> 8) * 0x1.4p-24f - 0.125f;
    }
    /* The first lookup ties. Its error nudges the next sample to red. */
    original[0] = 0.5f;
    original[1] = original[2] = 0.25f;
    original[3] = 0.49f;
    original[4] = original[5] = 0.25f;

    for (scan = 0; scan < sizeof(scans) / sizeof(scans[0]); ++scan) {
        sixel_dither_set_diffusion_scan(dither, scans[scan]);
        for (clamp = SIXEL_DITHER_CLAMP_SOFT;
                clamp <= SIXEL_DITHER_CLAMP_NONE; ++clamp) {
            dither->clamp_policy = clamp;
            dither->clamp_threshold = 1.1;
            memcpy(pixels, original, sizeof(pixels));
            dither->gpu_policy = SIXEL_GPU_POLICY_OFF;
            cpu = sixel_dither_apply_palette(dither, (unsigned char *)pixels,
                                            width, height);
            memcpy(pixels, original, sizeof(pixels));
            dither->gpu_policy = SIXEL_GPU_POLICY_FORCE;
            gpu = sixel_dither_apply_palette(dither, (unsigned char *)pixels,
                                            width, height);
            if (cpu == NULL || gpu == NULL) goto end;
            if (cpu[0] != 0 || cpu[1] != 1) {
                fprintf(stderr, "Burkes tie or feedback fixture changed\n");
                goto end;
            }
            for (i = 0; i < count; ++i) {
                if (cpu[i] != gpu[i]) {
                    fprintf(stderr,
                        "scan %d clamp %d index %u: CPU %u, Metal %u\n",
                        scans[scan], clamp, i, (unsigned int)cpu[i],
                        (unsigned int)gpu[i]);
                    goto end;
                }
            }
            sixel_allocator_free(allocator, cpu);
            sixel_allocator_free(allocator, gpu);
            cpu = NULL;
            gpu = NULL;
        }
    }
    /* Cancel the first tap at the middle sample to leave zero residual.
     * The last sample crosses the midpoint with Burkes' second horizontal
     * tap, or with its center tap on the single following row. */
    for (axis = 0; axis < 2; ++axis) {
        tiny_width = axis == 0 ? 3 : 1;
        tiny_height = axis == 0 ? 1 : 2;
        tiny_count = tiny_width * tiny_height;
        tiny_pixels = axis == 0 ? subnormal : subnormal_column;
        memcpy(pixels, tiny_pixels, (size_t)tiny_count * 3U * sizeof(float));
        dither->gpu_policy = SIXEL_GPU_POLICY_OFF;
        cpu = sixel_dither_apply_palette(dither, (unsigned char *)pixels,
                                        tiny_width, tiny_height);
        memcpy(pixels, tiny_pixels, (size_t)tiny_count * 3U * sizeof(float));
        dither->gpu_policy = SIXEL_GPU_POLICY_FORCE;
        gpu = sixel_dither_apply_palette(dither, (unsigned char *)pixels,
                                        tiny_width, tiny_height);
        if (cpu == NULL || gpu == NULL) goto end;
        if (cpu[0] != 5 || cpu[tiny_count - 1] != 6 ||
                (axis == 0 && cpu[1] != 5) ||
                memcmp(cpu, gpu, (size_t)tiny_count * sizeof(*cpu)) != 0) {
            fprintf(stderr, "Burkes subnormal feedback on axis %u\n",
                axis);
            goto end;
        }
        sixel_allocator_free(allocator, cpu);
        sixel_allocator_free(allocator, gpu);
        cpu = NULL;
        gpu = NULL;
    }
    result = 0;

end:
    if (result != 0)
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
    if (cpu != NULL) sixel_allocator_free(allocator, cpu);
    if (gpu != NULL) sixel_allocator_free(allocator, gpu);
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return result;
#else
    return 77;
#endif
}
