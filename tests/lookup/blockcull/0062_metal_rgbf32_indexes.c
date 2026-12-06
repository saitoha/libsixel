/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "src/factory.h"
#include "src/gpu-palette.h"
#include "src/gpu-program.h"
#include "src/lookup-policy-blockcull-cpu-float32.h"

int
test_blockcull_metal_rgbf32_indexes(int argc, char **argv)
{
#if defined(HAVE_METAL)
    enum { width = 35, height = 23, samples = width * height };
    static int const sizes[] = { 1, 2, 16, 32, 33, 129, 255, 256 };
    static float const leading[] = {
        -0.125f, 0.0f, 0.0f,
        -0x1.fcp-4f, 0.0f, 0.0f,
        1.25f, 0.0f, 0.0f,
        -0.125f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0x1.000002p+0f, 0.0f
    };
    float const queries[] = {
        -0.125f, 0.0f, 0.0f,
        -0x1.fcp-4f, 0.0f, 0.0f,
        -0x1.fep-4f, 0.0f, 0.0f,
        1.2f, 0.0f, 0.0f,
        1.0f, 0x1.000002p+0f, 0.0f,
        FLT_MAX, 0.0f, 0.0f,
        NAN, 0.0f, 0.0f
    };
    float palette[SIXEL_PALETTE_MAX * 3], pixels[samples * 3];
    unsigned char bytes[SIXEL_PALETTE_MAX * 3] = { 0 };
    sixel_index_t indexes[samples], expected;
    sixel_lookup_policy_prepare_request_t cpu_request;
    sixel_gpu_palette_request_t gpu_request;
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_factory_t *factory;
    SIXELSTATUS status;
    sixel_lookup_policy_interface_t *cpu;
    sixel_allocator_t *allocator;
    sixel_gpu_device_interface_t *device;
    void *object;
    size_t i, j;
    unsigned int hash;
    int pass, result, probe;
#endif

#if defined(HAVE_METAL)
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK) return 77;
    device->vtbl->unref(device);
    probe = argc == 2 && strcmp(argv[1], "--probe") == 0;
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    status = sixel_factory_get_default(&object);
    if (status == SIXEL_OK) {
        factory = object;
        status = sixel_gpu_palette_describe_rgbf32_lookup(factory, allocator,
            SIXEL_LUT_POLICY_BLOCKCULL, 64, &program);
        factory->vtbl->unref(factory);
    }
    if (status != SIXEL_OK || probe) {
        if (status != SIXEL_OK)
            fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
        sixel_allocator_unref(allocator);
        if (status == SIXEL_NOT_IMPLEMENTED) return 77;
        return status == SIXEL_OK ? 0 : 1;
    }
    if (sixel_lookup_policy_blockcull_float32_new(allocator, &object) !=
            SIXEL_OK) {
        sixel_allocator_unref(allocator);
        return 1;
    }
    cpu = object;
    memset(&cpu_request, 0, sizeof(cpu_request));
    cpu_request.allocator = allocator;
    cpu_request.palette = bytes;
    cpu_request.depth = 3;
    cpu_request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    cpu_request.palette_float = palette;
    cpu_request.float_depth = 3 * (int)sizeof(float);
    memset(&gpu_request, 0, sizeof(gpu_request));
    gpu_request.allocator = allocator;
    gpu_request.policy = SIXEL_GPU_POLICY_FORCE;
    gpu_request.lut_policy = SIXEL_LUT_POLICY_BLOCKCULL;
    gpu_request.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    gpu_request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    gpu_request.dest = indexes;
    gpu_request.pixels = (unsigned char const *)pixels;
    gpu_request.pixel_count = samples;
    gpu_request.width = width;
    gpu_request.height = height;
    gpu_request.palette_float = palette;
    gpu_request.palette_float_size = sizeof(palette);
    gpu_request.palette_float_depth = 3 * (int)sizeof(float);
    hash = 1U;
    for (i = 0; i < sizeof(palette) / sizeof(*palette); ++i) {
        hash = hash * 1664525U + 1013904223U;
        palette[i] = (float)(hash >> 8) * 0x1p-24f;
    }
    for (i = 0; i < sizeof(pixels) / sizeof(*pixels); ++i) {
        hash = hash * 1664525U + 1013904223U;
        /* Alternate compact boxes and broad queries in the same frame. */
        pixels[i] = i / (32U * 3U) % 2U == 0U
            ? (float)(hash >> 8) * 0x1.0p-28f + 0.5f
            : (float)(hash >> 8) * 0x1.8p-24f - 0.25f;
    }
    memcpy(pixels, queries, sizeof(queries));
    memcpy(pixels + 3U * (samples - 1), palette + 3U * 255U,
           3U * sizeof(float));
    result = 1;
    /* Each palette is queried twice before changing just its float bytes.
     * Exercise partial tiles on both edges and register 255. */
    for (j = 0; j < sizeof(sizes) / sizeof(*sizes); ++j) {
        cpu_request.reqcolor = sizes[j];
        gpu_request.ncolors = sizes[j];
        for (pass = 0; pass < 3; ++pass) {
            if (pass == 0) memcpy(palette, leading, sizeof(leading));
            if (pass == 2) palette[0] = -0.124f;
            if (cpu->vtbl->prepare(cpu, &cpu_request) != SIXEL_OK ||
                    sixel_gpu_palette_apply(&gpu_request) != SIXEL_OK) {
                fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
                goto end;
            }
            for (i = 0; i < samples; ++i) {
                expected = (sixel_index_t)cpu->vtbl->map_pixel(cpu,
                    (unsigned char const *)(pixels + i * 3U));
                if (indexes[i] != expected) {
                    fprintf(stderr, "color count %d, pass %d, sample %u: "
                        "expected %u, got %u\n", sizes[j], pass,
                        (unsigned int)i, (unsigned int)expected,
                        (unsigned int)indexes[i]);
                    goto end;
                }
            }
        }
    }
    result = 0;

end:
    cpu->vtbl->unref(cpu);
    sixel_allocator_unref(allocator);
    return result;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
