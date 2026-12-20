/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#include <stdio.h>
#include "src/dither.h"
#include "src/dither-policy-none-metal-float32.h"
#include "src/encode-result.h"
#include "src/gpu-palette.h"
#include "src/gpu-program.h"
#include "src/lookup-policy-vptree-cpu-float32.h"
#include "src/palette.h"
#endif

int
test_gpu_auto_din99d_metric(int argc, char **argv)
{
#if defined(HAVE_METAL)
    /* Both opponents have range 2. At the first two samples, their
     * normalized distance wins over a lightness step of 1/4. An unscaled
     * lookup picks the lightness register instead. */
    static float const palette[9] = {
        0.5f, 0.375f, 0.0f,
        0.5f, 0.0f, -0.375f,
        0.75f, 0.0f, 0.0f
    };
    float pixels[9] = {
        0.5f, 0.0f, 0.125f,
        0.5f, -0.125f, 0.0f,
        0.6875f, 0.0f, 0.0f
    };
    static int const expected[3] = {0, 1, 2};
    static unsigned char const bytes[9] = {0};
    static sixel_wire_color_definition_t const definitions[3] = {
        {0, 2, {100, 0, 0}}, {1, 2, {0, 100, 0}}, {2, 2, {0, 0, 100}}
    };
    sixel_wire_palette_request_t wire_request = {0};
    sixel_indexed_frame_description_t desc = {0};
    sixel_palette_apply_run_request_t run = {0};
    sixel_lookup_policy_prepare_request_t prepare = {0};
    sixel_palette_float32_entries_request_t entries;
    sixel_indexed_rows_view_t rows;
    sixel_wire_palette_t *wire;
    sixel_indexed_frame_t *image;
    sixel_gpu_device_interface_t *device;
    sixel_dither_t *dither;
    sixel_frame_t *source;
    sixel_lookup_policy_interface_t *cpu;
    void *object;
    SIXELSTATUS status;
    int i, index, result;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    device = NULL;
    dither = NULL;
    source = NULL;
    cpu = NULL;
    wire = NULL;
    image = NULL;
    result = 1;
    entries.entries = palette;
    entries.colors = 3;
    entries.depth = 3 * (int)sizeof(float);
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK ||
            sixel_dither_new(&dither, 3, NULL) != SIXEL_OK ||
            sixel_frame_new(&source, dither->allocator) != SIXEL_OK ||
            sixel_frame_init_borrowed(source, pixels, 3, 1,
                SIXEL_PIXELFORMAT_DIN99DFLOAT32, NULL, -1) != SIXEL_OK ||
            dither->palette->vtbl->init_entries_float32(dither->palette,
                &entries) != SIXEL_OK ||
            sixel_lookup_policy_vptree_float32_new(dither->allocator,
                &object) != SIXEL_OK) {
        fprintf(stderr, "Could not create the DIN99d lookup fixture\n");
        goto end;
    }

    /* CPU AUTO selects VP-tree. Both lookups receive these same typed
     * coordinates and working registers, upstream of SIXEL output. */
    cpu = object;
    prepare.palette = bytes;
    prepare.palette_float = palette;
    prepare.depth = 3;
    prepare.float_depth = 3 * sizeof(float);
    prepare.reqcolor = 3;
    prepare.pixelformat = SIXEL_PIXELFORMAT_DIN99DFLOAT32;
    prepare.allocator = dither->allocator;
    wire_request.definitions = definitions;
    wire_request.count = 3;
    wire_request.color_definition = SIXEL_PALETTE_OUTPUT_LEGACY;
    wire_request.colorspace = SIXEL_COLORSPACE_SRGB;
    desc.width = desc.encoded_width = desc.plane_width = 3;
    desc.height = desc.encoded_height = desc.plane_height = 1;
    desc.keycolor = -1;
    if (cpu->vtbl->prepare(cpu, &prepare) != SIXEL_OK ||
            sixel_wire_palette_new(&wire, &wire_request,
                dither->allocator) != SIXEL_OK) {
        fprintf(stderr, "Could not prepare the DIN99d lookup fixture\n");
        goto end;
    }
    desc.palette = wire;
    if (sixel_indexed_frame_new_on_device(&image, &desc, dither->allocator,
            device) != SIXEL_OK) {
        fprintf(stderr, "Could not create the Metal index plane\n");
        goto end;
    }
    run.source = sixel_frame_as_interface(source);
    run.result = image;
    sixel_dither_set_diffusion_type(dither, SIXEL_DIFFUSE_NONE);
    status = sixel_dither_none_metal_float32_run(dither, &run,
        SIXEL_LUT_POLICY_AUTO, NULL);
    if (status != SIXEL_OK ||
            sixel_indexed_frame_get_rows(image, 0, 1, &rows) != SIXEL_OK) {
        fprintf(stderr, "Metal DIN99d lookup failed: %s\n",
                sixel_helper_get_additional_message());
        goto end;
    }
    for (i = 0; i < 3; ++i) {
        index = cpu->vtbl->map_pixel(cpu,
            (unsigned char const *)(pixels + 3 * i));
        if (index != expected[i] || rows.indexes[i] != index) {
            fprintf(stderr, "DIN99d sample %d: CPU %d, Metal %d, expected %d\n",
                    i, index, (int)rows.indexes[i], expected[i]);
            goto end;
        }
    }
    result = 0;
end:
    sixel_indexed_frame_unref(image);
    sixel_wire_palette_unref(wire);
    if (cpu != NULL) cpu->vtbl->unref(cpu);
    sixel_frame_unref(source);
    sixel_dither_unref(dither);
    if (device != NULL) device->vtbl->unref(device);
    return result;
#else
    return 77;
#endif
}
