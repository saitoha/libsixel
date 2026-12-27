/* SPDX-License-Identifier: MIT */
/*
 * Policy: docs/encoder/palette-application/lookup-policy/fhedt.md
 */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <sixel.h>
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "src/factory.h"
#include "src/gpu-palette.h"
#endif

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
static int
fhedt_float32_indexes(void)
{
    static char const *const classes[] = {
        "dither/none.float32", "dither/a_dither.float32",
        "dither/x_dither.float32", "dither/bluenoise.float32"
    };
    static int const methods[] = {
        SIXEL_DIFFUSE_NONE, SIXEL_DIFFUSE_A_DITHER,
        SIXEL_DIFFUSE_X_DITHER, SIXEL_DIFFUSE_BLUENOISE_DITHER
    };
    enum { width = 683, height = 3, count = width * height, colors = 256 };
    float palette[colors][3], pixels[count][3], cpu_pixels[count][3];
    unsigned char bytes[colors * 3], gradient[count];
    sixel_index_t actual[count], reference[count];
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    sixel_lookup_policy_interface_t *cpu;
    sixel_dither_policy_interface_t *cpu_dither[4];
    sixel_palette_t *working_palette;
    sixel_lookup_policy_prepare_request_t prepare;
    sixel_dither_policy_prepare_request_t dither_settings;
    sixel_dither_policy_apply_request_t apply;
    sixel_dither_execution_t execution;
    sixel_gpu_palette_request_t request;
    uint32_t rng;
    void *object;
    float half;
    int i, c, mode, repeat, method, result;

#if !defined(HAVE_METAL)
    sixel_gpu_device_interface_t *device;
    SIXELSTATUS status;
#endif

#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
#else
    status = sixel_gpu_device_acquire(&device);
    if (status == SIXEL_FEATURE_ERROR) return 77;
    if (status != SIXEL_OK) return 1;
    device->vtbl->unref(device);
#endif
    if (sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) != SIXEL_OK)
        return 1;
    result = 1;
    cpu = NULL;
    working_palette = NULL;
    memset(cpu_dither, 0, sizeof(cpu_dither));
    if (sixel_factory_get_default(&object) != SIXEL_OK) goto end;
    factory = object;
    if (factory->vtbl->create(factory, "lookup/fhedt.float32", allocator,
            &object) == SIXEL_OK) cpu = object;
    if (factory->vtbl->create(factory, "quant/palette", allocator, &object)
            == SIXEL_OK) working_palette = object;
    for (method = 0; method < 4; ++method) {
        if (factory->vtbl->create(factory, classes[method], allocator,
                &object) != SIXEL_OK) break;
        cpu_dither[method] = object;
    }
    factory->vtbl->unref(factory);
    if (cpu == NULL || working_palette == NULL || method != 4) goto end;

    memset(bytes, 0, sizeof(bytes));
    memset(&prepare, 0, sizeof(prepare));
    prepare.palette = bytes;
    prepare.palette_float = palette[0];
    prepare.float_depth = sizeof(palette[0]);
    prepare.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    prepare.depth = 3;
    prepare.reqcolor = colors;
    prepare.allocator = allocator;
    prepare.fhedt_resolution = 64;
    prepare.fhedt_resolution_override = 1;
    prepare.fhedt_refine_override = 1;
    prepare.fhedt_use_dist2_override = 1;
    prepare.fhedt_use_cache_override = 1;

    memset(&request, 0, sizeof(request));
    request.policy = SIXEL_GPU_POLICY_FORCE;
    request.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    request.lut_policy = SIXEL_LUT_POLICY_FHEDT;
    request.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    request.allocator = allocator;
    request.pixels = (unsigned char const *)pixels;
    request.pixel_count = count;
    request.width = width;
    request.height = height;
    request.palette_float = palette[0];
    request.palette_float_depth = sizeof(palette[0]);
    request.palette_float_size = sizeof(palette);
    request.ncolors = colors;
    request.dest = actual;
    request.fhedt_configured = 1;
    request.fhedt_resolution = 64;
    request.fhedt_weights[0] = request.fhedt_weights[1] =
        request.fhedt_weights[2] = 1.0;
    memset(&dither_settings, 0, sizeof(dither_settings));
    dither_settings.pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
    dither_settings.options.ncolors = colors;
    dither_settings.options.a_dither_strength = 0.29f;
    dither_settings.options.x_dither_strength = 0.23f;
    dither_settings.options.bluenoise_strength = 0.45f;
    dither_settings.options.bluenoise_size = 64;
    dither_settings.options.bluenoise_phase_x = -11;
    dither_settings.options.bluenoise_phase_y = 29;
    dither_settings.options.bluenoise_channel_rgb = 1;
    dither_settings.options.bluenoise_gradient_factor = 0.67f;
    request.positional_strength_override = 1;
    request.bluenoise_fp32_options = &dither_settings.options;
    request.bluenoise_gradient_map = gradient;
    request.bluenoise_gradient_map_size = count - 13u;
    request.bluenoise_gradient_width = width;
    request.bluenoise_gradient_height = height;

    memset(&execution, 0, sizeof(execution));
    execution.working_palette = working_palette;
    execution.allocator = allocator;
    execution.indexes = reference;
    execution.width = width;
    execution.height = height;
    execution.keycolor = -1;
    execution.gradient = gradient;
    execution.gradient_size = request.bluenoise_gradient_map_size;
    execution.gradient_width = width;
    execution.gradient_height = height;
    memset(&apply, 0, sizeof(apply));
    apply.result = reference;
    apply.data = (unsigned char *)cpu_pixels;
    apply.width = width;
    apply.height = height;
    apply.depth = 3;
    apply.palette = bytes;
    apply.lookup_policy = cpu;
    apply.execution = &execution;
    rng = 1109u;
    for (i = 0; i < colors; ++i) {
        for (c = 0; c < 3; ++c) {
            rng = rng * 1664525u + 1013904223u;
            palette[i][c] = (float)(rng >> 8) * 0x1p-24f;
        }
    }
    /* Force a collision whose last label differs from its nearest
     * native coordinate. Also exercise identical native sites. */
    memset(palette[0], 0, sizeof(palette[0]));
    memcpy(palette[254], palette[0], sizeof(palette[0]));
    memcpy(palette[255], palette[0], sizeof(palette[0]));
    palette[255][0] = 0.001f;
    for (i = 0; i < count; ++i) {
        gradient[i] = (unsigned char)(i & 255);
        for (c = 0; c < 3; ++c) {
            rng = rng * 1664525u + 1013904223u;
            pixels[i][c] = (float)(rng >> 8) * 0x1p-24f;
        }
    }
    for (i = 0; i < 63; ++i) {
        half = ((float)i + 0.5f) / 63.0f;
        pixels[3 * i][0] = half;
        pixels[3 * i + 1][0] = nextafterf(half, 0.0f);
        pixels[3 * i + 2][0] = nextafterf(half, 1.0f);
    }
    memset(pixels[count - 2], 0, sizeof(pixels[0]));
    pixels[count - 1][0] = -0.125f;
    for (mode = 0; mode < 4; ++mode) {
        request.fhedt_refine = prepare.fhedt_refine = mode >> 1;
        request.fhedt_use_dist2 = prepare.fhedt_use_dist2 = mode & 1;
        if (cpu->vtbl->prepare(cpu, &prepare) != SIXEL_OK) goto end;
        for (method = 0; method < 4; ++method) {
            request.method_for_diffuse = methods[method];
            request.positional_strength = method == 1
                ? dither_settings.options.a_dither_strength
                : dither_settings.options.x_dither_strength;
            /* CPU application can replace its work pixels with the palette. */
            memcpy(cpu_pixels, pixels, sizeof(cpu_pixels));
            if (cpu_dither[method]->vtbl->prepare(cpu_dither[method],
                    &dither_settings) != SIXEL_OK ||
                cpu_dither[method]->vtbl->apply(cpu_dither[method], &apply)
                    != SIXEL_OK) goto end;
            for (repeat = 0; repeat < 2; ++repeat) {
                if (sixel_gpu_palette_apply(&request) != SIXEL_OK) {
                    fprintf(stderr, "%s\n",
                            sixel_helper_get_additional_message());
                    goto end;
                }
                for (i = 0; i < count; ++i) {
                    if (reference[i] == actual[i]) continue;
                    fprintf(stderr, "FHEDT dither %d mode %d pixel %d: "
                            "CPU %u GPU %u\n", methods[method], mode, i,
                            (unsigned int)reference[i],
                            (unsigned int)actual[i]);
                    goto end;
                }
            }
        }
    }
    result = 0;
end:
    for (method = 0; method < 4; ++method) {
        if (cpu_dither[method] != NULL)
            cpu_dither[method]->vtbl->unref(cpu_dither[method]);
    }
    if (working_palette != NULL)
        working_palette->vtbl->unref(working_palette);
    if (cpu != NULL) cpu->vtbl->unref(cpu);
    sixel_allocator_unref(allocator);
    return result;
}
#endif

int
test_fhedt_metal_float32_indexes(int argc, char **argv)
{
    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    return fhedt_float32_indexes();
#else
    return 77;
#endif
}

int
test_fhedt_vulkan_float32_indexes(int argc, char **argv)
{
    (void)argc;
    (void)argv;
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    return fhedt_float32_indexes();
#else
    return 77;
#endif
}
