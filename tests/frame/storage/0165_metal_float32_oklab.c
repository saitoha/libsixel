/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#include <stdio.h>
#include <string.h>
#include "src/colorspace.h"
#include "src/frame-normalize.h"
#include "src/gpu-palette.h"
#endif

int
test_frame_metal_float32_oklab(int argc, char **argv)
{
#if defined(HAVE_METAL)
    enum { SIDE = 256, COUNT = SIDE * SIDE };
    unsigned char rgb[COUNT * 3];
    unsigned int i, pixel;
    sixel_frame_t *cpu, *metal;
    float const *cpu_pixels, *metal_pixels;
    int failed;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    cpu = NULL;
    metal = NULL;
    failed = 1;
    for (i = 0; i < COUNT; ++i) {
        rgb[3 * i] = 0;
        rgb[3 * i + 1] = (unsigned char)(i / SIDE);
        rgb[3 * i + 2] = (unsigned char)i;
    }
    /* Include every neutral as well as saturated and near-neutral colors. */
    for (i = 0; i < SIDE; ++i) {
        rgb[3 * i] = rgb[3 * i + 1] = rgb[3 * i + 2] = (unsigned char)i;
        rgb[3 * (SIDE + i)] = rgb[3 * (SIDE + i) + 1] = (unsigned char)i;
        rgb[3 * (SIDE + i) + 2] = (unsigned char)(i ^ 1u);
    }
    if (sixel_frame_new(&cpu, NULL) != SIXEL_OK ||
            sixel_frame_new(&metal, NULL) != SIXEL_OK ||
            sixel_frame_init_borrowed(cpu, rgb, SIDE, SIDE,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK ||
            sixel_frame_init_borrowed(metal, rgb, SIDE, SIDE,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK ||
            sixel_frame_convert_pixels(cpu, SIXEL_PIXELFORMAT_RGBFLOAT32,
                SIXEL_COLORSPACE_OKLAB) != SIXEL_OK ||
            sixel_frame_convert_metal_workspace(
                metal, SIXEL_COLORSPACE_OKLAB, 0)
                != SIXEL_OK) {
        fprintf(stderr, "Could not prepare CPU and Metal OKLab frames\n");
        goto end;
    }
    cpu_pixels = (float const *)sixel_frame_get_pixels(cpu);
    metal_pixels = (float const *)sixel_frame_get_pixels(metal);
    if (sixel_frame_get_colorspace(metal) != SIXEL_COLORSPACE_OKLAB ||
            sixel_frame_metal_pixels(metal, metal_pixels) == NULL) {
        fprintf(stderr, "Metal frame lacks resident OKLab storage\n");
        goto end;
    }
    /* Log the first bitwise mismatch without relaxing the parity check. */
    for (i = 0; i < COUNT * 3u; ++i) {
        if (memcmp(cpu_pixels + i, metal_pixels + i, sizeof(float)) != 0) {
            pixel = (i / 3u) * 3u;
            fprintf(stderr,
                    "RGB (%u,%u,%u) channel %u: CPU %a, Metal %a\n",
                    (unsigned int)rgb[pixel], (unsigned int)rgb[pixel + 1u],
                    (unsigned int)rgb[pixel + 2u], i % 3u,
                    (double)cpu_pixels[i], (double)metal_pixels[i]);
            goto end;
        }
    }
    failed = 0;
end:
    sixel_frame_unref(metal);
    sixel_frame_unref(cpu);
    return failed;
#else
    return 77;
#endif
}
