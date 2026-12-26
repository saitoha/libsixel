/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <stdio.h>
#include <string.h>
#include "src/gpu-palette.h"

int
test_none_vulkan_rgbf32_indexes(int argc, char **argv)
{
#if defined(HAVE_VULKAN)
    /* The first two colors fit inside one byte step. Their midpoint ties.
     * The green pair needs double distances at the fourth query. The last
     * register must remain distinguishable from the repair sentinel. */
    static float const palette[256 * 3] = {
        -0.125f, 0.0f, 0.0f,
        -0.1240234375f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0x1.000002p+0f, 0.0f,
        [255 * 3] = 1.25f
    };
    static float const pixels[] = {
        -0.125f, 0.0f, 0.0f,
        -0.1240234375f, 0.0f, 0.0f,
        -0.12451171875f, 0.0f, 0.0f,
        -1.0f, 0x1.000002p+0f, 0.0f,
        FLT_MAX, 0.0f, 0.0f,
        1.25f, 0.0f, 0.0f
    };
    static sixel_index_t const expected[] = { 0, 1, 0, 3, 0, 255 };
    sixel_index_t indexes[6];
    sixel_gpu_palette_request_t request;
    sixel_gpu_device_interface_t *device;
    SIXELSTATUS status;
    size_t i;

    status = sixel_gpu_device_acquire(&device);
    if (status == SIXEL_FEATURE_ERROR) return 77;
    if (status != SIXEL_OK) return 1;
    device->vtbl->unref(device);
    if (argc == 2 && strcmp(argv[1], "--probe") == 0) return 0;
    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.width = 3;
    request.height = 2;
    request.pixel_count = 6;
    request.pixels = (unsigned char const *)pixels;
    request.palette_float = palette;
    request.palette_float_size = sizeof(palette);
    request.palette_float_depth = 3 * sizeof(float);
    request.ncolors = 256;
    request.lut_policy = SIXEL_LUT_POLICY_NONE;
    request.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    request.dest = indexes;
    status = sixel_gpu_palette_apply(&request);
    if (status != SIXEL_OK) {
        fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        return 1;
    }
    for (i = 0; i < 6; ++i) {
        if (indexes[i] != expected[i]) {
            fprintf(stderr, "query %u: expected %u, got %u\n",
                (unsigned int)i, (unsigned int)expected[i],
                (unsigned int)indexes[i]);
            return 1;
        }
    }
    return 0;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
