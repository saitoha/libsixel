/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "src/colorspace.h"
#include "src/frame-normalize.h"
#include "src/gpu-palette.h"
#endif

int
test_frame_metal_float32_srgb(int argc, char **argv)
{
#if defined(HAVE_METAL)
    static uint32_t const samples[] = {
        0x00000000u, 0x00000001u, 0x007fffffu, 0x00800000u,
        0x337fffffu, 0x33800000u, 0x3b4d2e1au, 0x3b4d2e1bu,
        0x3b4d2e1cu, 0x3b4d2e1du, 0x3dcd0000u, 0x3dccffffu,
        0x3f7fffffu, 0x3f800000u, 0x3f800001u, 0x417fffffu,
        0x41800000u, 0x7f7fffffu
    };
    enum { WIDTH = 23, COUNT = WIDTH * 3, INVALID_CHANNEL = 63 };
    sixel_frame_t *source = NULL, *work = NULL, *cpu = NULL;
    sixel_color_def_t *linear;
    void *metal;
    float original[COUNT];
    float const *cpu_pixels, *metal_pixels;
    uint32_t bits;
    size_t i;
    int failed;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    failed = 1;
    linear = sixel_color_def_new_named("srgb-linear");
    if (linear == NULL || sixel_frame_new(&source, NULL) != SIXEL_OK ||
            sixel_frame_alloc_rgbf32_metal(source, WIDTH, 1, linear,
                                          &metal) != SIXEL_OK)
        goto end;
    for (i = 0; i < COUNT; ++i) {
        bits = samples[(i / 2u) % (sizeof(samples) / sizeof(samples[0]))];
        bits |= (uint32_t)(i % 2u) << 31;
        memcpy(original + i, &bits, sizeof(bits));
    }
    memcpy(sixel_frame_get_pixels(source), original, sizeof(original));
    if (sixel_frame_view_profile_rgb(source, NULL, &cpu) != SIXEL_OK ||
            sixel_frame_convert_pixels(cpu, SIXEL_PIXELFORMAT_RGBFLOAT32,
                                       SIXEL_COLORSPACE_SRGB) != SIXEL_OK ||
            sixel_frame_view_profile_rgb(source, NULL, &work) != SIXEL_OK ||
            sixel_frame_convert_metal_srgb(work, 0) != SIXEL_OK ||
            sixel_frame_get_colorspace(work) != SIXEL_COLORSPACE_SRGB ||
            !sixel_frame_has_metal_linear_srgb(source) ||
            memcmp(sixel_frame_get_pixels(source), original,
                   sizeof(original)) != 0)
        goto end;
    cpu_pixels = (float const *)sixel_frame_get_pixels(cpu);
    metal_pixels = (float const *)sixel_frame_get_pixels(work);
    /* Check values that need repair in multiple SIMD groups and in the
     * final, partially populated 32-thread workgroup. */
    for (i = 0; i < COUNT; ++i) {
        if (memcmp(cpu_pixels + i, metal_pixels + i, sizeof(float)) == 0)
            continue;
        fprintf(stderr, "sRGB channel %zu: input %a, CPU %a, Metal %a\n",
                i, (double)original[i], (double)cpu_pixels[i],
                (double)metal_pixels[i]);
        goto end;
    }
    sixel_frame_unref(work);
    work = NULL;
    /* A nonfinite value in the last lane of a full workgroup must still
     * reject the conversion and leave the native view untouched. */
    bits = 0x7fc00000u;
    memcpy(original + INVALID_CHANNEL, &bits, sizeof(bits));
    memcpy(sixel_frame_get_pixels(source), original, sizeof(original));
    if (sixel_frame_view_profile_rgb(source, NULL, &work) != SIXEL_OK ||
            sixel_frame_convert_metal_srgb(work, 0) == SIXEL_OK ||
            !sixel_frame_has_metal_linear_srgb(work) ||
            sixel_frame_get_pixels(work) != sixel_frame_get_pixels(source))
        goto end;
    failed = 0;
end:
    sixel_frame_unref(cpu);
    sixel_frame_unref(work);
    sixel_frame_unref(source);
    sixel_color_def_free(linear);
    return failed;
#else
    return 77;
#endif
}
