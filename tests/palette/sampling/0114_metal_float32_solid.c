/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <sixel.h>
#include "src/filter-factory.h"
#include "src/filter-sample.h"
#if defined(HAVE_METAL)
#include "src/filter-sample-metal-float32.h"
#include "src/gpu-palette.h"
#endif

int
test_sample_metal_float32_solid(int argc, char **argv)
{
#if defined(HAVE_METAL)
    enum { SIDE = 96, WORDS = SIXEL_SAMPLE_SOLID_CELLS * 7 };
    static float const colors[2][3] = {
        { 0.8125f, 0.1171875f, 0.03125f },
        { 0.078125f, 0.875f, 0.765625f }
    };
    sixel_filter_sample_config_t config = {0};
    sixel_filter_sample_grid_t grid;
    sixel_sample_stream_t samples[2];
    sixel_allocator_t *allocator;
    sixel_color_def_t *definition;
    sixel_frame_t *frame;
    sixel_filter_t *filter;
    uint32_t *cells;
    float *pixels;
    float const *anchors;
    size_t i;
    int attempt, key, result;
#endif

    (void)argc;
    (void)argv;
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available())
        return 77;
    allocator = NULL;
    definition = sixel_color_def_new_named("srgb-linear");
    frame = NULL;
    filter = NULL;
    cells = calloc(WORDS, sizeof(*cells));
    pixels = malloc(SIDE * SIDE * sizeof(colors[0]));
    result = 1;
    sixel_sample_stream_init(&samples[0]);
    sixel_sample_stream_init(&samples[1]);
    if (definition == NULL || cells == NULL || pixels == NULL ||
            sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL) ||
            sixel_frame_new(&frame, allocator))
        goto end;
    for (i = 0; i < SIDE * SIDE; ++i)
        memcpy(pixels + i * 3u, colors[i % SIDE >= 72], sizeof(colors[0]));
    if (sixel_frame_init_rgbf32_borrowed(frame, pixels, SIDE, SIDE,
            definition) != SIXEL_OK)
        goto end;
    /* Both guide lines fit away from the row edges. The dominant cell's
     * sum exceeds 32 bits, so exercise the Metal carry with solid stripes. */
    key = (13 << 8) | (1 << 4);
    if (sixel_filter_sample_solid_metal_float32(
            sixel_frame_as_interface(frame), pixels, SIDE, SIDE,
            0, 0, SIDE / 3, SIDE / 3, cells) != SIXEL_OK ||
            cells[7 * key] < 700u || cells[7 * key + 4] == 0u)
        goto end;
    config.policy = SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID;
    config.source = SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME;
    config.reqcolors = 16;
    sixel_filter_sample_plan_grid(&config, SIDE, SIDE, &grid);
    for (attempt = 0; attempt < 2; ++attempt) {
        config.gpu_policy = attempt ? SIXEL_GPU_POLICY_OFFLOAD
            : SIXEL_GPU_POLICY_OFF;
        if (sixel_filter_factory_create_by_kind(SIXEL_FILTER_KIND_SAMPLE,
                &config, &filter) != SIXEL_OK)
            goto end;
        sixel_filter_bind_input(filter, &frame, SIXEL_PIXELFORMAT_RGBFLOAT32,
            sixel_frame_get_colorspace(frame));
        sixel_filter_bind_sample_output(filter, &samples[attempt],
            SIXEL_PIXELFORMAT_RGBFLOAT32, sixel_frame_get_colorspace(frame));
        if (sixel_filter_run(filter, allocator, NULL) != SIXEL_OK ||
                samples[attempt].point_count < grid.count + 2u)
            goto end;
        sixel_filter_free(filter);
        filter = NULL;
    }
    anchors = (float const *)sixel_frame_get_pixels(samples[0].frame);
    if (memcmp(anchors + grid.count * 3u, colors, sizeof(colors)) != 0 ||
            samples[0].point_count != samples[1].point_count ||
            memcmp(anchors, sixel_frame_get_pixels(samples[1].frame),
                samples[0].point_count * sizeof(colors[0])) != 0)
        goto end;
    result = 0;
end:
    sixel_filter_free(filter);
    sixel_sample_stream_dispose(&samples[0]);
    sixel_sample_stream_dispose(&samples[1]);
    sixel_frame_unref(frame);
    sixel_color_def_free(definition);
    sixel_allocator_unref(allocator);
    free(pixels);
    free(cells);
    return result;
#else
    return 77;
#endif
}
