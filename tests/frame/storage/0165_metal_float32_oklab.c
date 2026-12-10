/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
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
    unsigned int i;
    sixel_frame_t *cpu, *metal;
    unsigned char *pixels;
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
            sixel_frame_convert_metal_workspace(metal, SIXEL_COLORSPACE_OKLAB)
                != SIXEL_OK)
        goto end;
    pixels = sixel_frame_get_pixels(metal);
    failed = sixel_frame_get_colorspace(metal) != SIXEL_COLORSPACE_OKLAB ||
        sixel_frame_metal_pixels(metal, pixels) == NULL ||
        memcmp(sixel_frame_get_pixels(cpu), pixels,
               COUNT * 3u * sizeof(float)) != 0;
end:
    sixel_frame_unref(metal);
    sixel_frame_unref(cpu);
    return failed;
#else
    return 77;
#endif
}
