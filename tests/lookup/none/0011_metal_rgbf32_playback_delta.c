/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gpu-palette.h"
#include "../../_support/planner/pipeline/playback_test_common.h"

#if defined(HAVE_METAL) && SIXEL_ENABLE_THREADS
enum {
    PLAYBACK_DELTA_WIDTH = 96,
    PLAYBACK_DELTA_HEIGHT = 48,
    PLAYBACK_DELTA_FRAMES = 3
};

typedef struct playback_delta_result {
    size_t painted[PLAYBACK_DELTA_FRAMES];
    int refine[PLAYBACK_DELTA_FRAMES];
    unsigned int completed;
} playback_delta_result_t;

static void
playback_delta_done(sixel_playback_result_t const *result, void *context)
{
    playback_delta_result_t *sample;

    sample = context;
    if (result->status == SIXEL_OK &&
            sample->completed < PLAYBACK_DELTA_FRAMES &&
            result->sequence == sample->completed + 1) {
        sample->painted[sample->completed] = result->painted_pixels;
        sample->refine[sample->completed++] = result->needs_6delta_refinement;
    }
}

static SIXELSTATUS
playback_delta_encode(char const *gpu, playback_test_buffer_t *wire,
                      int independent)
{
    static struct {
        int flag;
        char const *value;
    } const options[] = {
        { SIXEL_OPTFLAG_BUILTIN_PALETTE, "xterm16" },
        { SIXEL_OPTFLAG_UPDATE_POLICY, "delta:threshold=4:error=skip" },
        { SIXEL_OPTFLAG_DIFFUSION, "none" },
        { SIXEL_OPTFLAG_LUT_POLICY, "none" },
        { SIXEL_OPTFLAG_WORKING_COLORSPACE, "srgb" },
        { SIXEL_OPTFLAG_CLUSTERING_COLORSPACE, "srgb" },
        { SIXEL_OPTFLAG_PALETTE_TYPE, "rgb" },
        { SIXEL_OPTFLAG_PRECISION_POLICY, "float32" },
    };
    size_t painted[] = {
        PLAYBACK_DELTA_WIDTH * PLAYBACK_DELTA_HEIGHT, 8 * 6, 0
    };
    static int const refine[] = { 0, 0, 1 };
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_playback_t *playback;
    sixel_frame_t *frame;
    sixel_color_def_t *linear;
    void *metal;
    sixel_playback_config_t config;
    playback_delta_result_t sample;
    float pixels[PLAYBACK_DELTA_WIDTH * PLAYBACK_DELTA_HEIGHT * 3];
    size_t i;
    int n, x, y, channel;
    SIXELSTATUS status;

    encoder = NULL;
    output = NULL;
    playback = NULL;
    frame = NULL;
    linear = NULL;
    memset(&sample, 0, sizeof(sample));
    if (independent) painted[2] = 1;
    status = sixel_encoder_new(&encoder, NULL);
    if (status != SIXEL_OK) goto end;
    status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_GPU_POLICY, gpu);
    for (i = 0; status == SIXEL_OK &&
            i < sizeof(options) / sizeof(options[0]); ++i) {
        if (independent && options[i].flag == SIXEL_OPTFLAG_BUILTIN_PALETTE)
            continue;
        status = sixel_encoder_setopt(encoder, options[i].flag,
                                      options[i].value);
    }
    if (independent && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_COLORS, "16");
    if (status != SIXEL_OK) goto end;
    status = sixel_output_new(&output, playback_test_write, wire, NULL);
    if (status != SIXEL_OK) goto end;
    status = sixel_playback_config_init(&config, sizeof(config));
    if (status != SIXEL_OK) goto end;
    config.capacity = 2;
    config.palette_mode = SIXEL_PLAYBACK_PALETTE_PER_FRAME;
    config.done = playback_delta_done;
    config.done_context = &sample;
    status = sixel_playback_new(&playback, encoder, output, &config, NULL);
    if (status != SIXEL_OK) goto end;
    linear = sixel_color_def_new_named("srgb-linear");
    if (linear == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    for (n = 0; n < PLAYBACK_DELTA_FRAMES; ++n) {
        for (i = 0, y = 0; y < PLAYBACK_DELTA_HEIGHT; ++y) {
            for (x = 0; x < PLAYBACK_DELTA_WIDTH; ++x) {
                /* Change only the first strip and repeat the changed frame.
                 * A successful keep must preserve the updated color. */
                channel = n > 0 && x < 8 && y < 6
                    ? 2 : (x / 8 + y / 6) % 3;
                pixels[i++] = (float)(channel == 0);
                pixels[i++] = (float)(channel == 1);
                pixels[i++] = (float)(channel == 2);
            }
        }
        if (n == 2) {
            /* The blue strip stays on screen. One red component is on
             * the gamma-space comparison boundary; the next is safely
             * inside it and must request refinement. */
            pixels[0] = (float)(4.0 / (255.0 * 12.92));
            pixels[3] = 0x1p-12f;
        }
        status = sixel_frame_new(&frame, NULL);
        if (status != SIXEL_OK) goto end;
        if (independent && strcmp(gpu, "force") == 0) {
            status = sixel_frame_alloc_rgbf32_metal(frame,
                PLAYBACK_DELTA_WIDTH, PLAYBACK_DELTA_HEIGHT, linear, &metal);
            if (status == SIXEL_OK)
                memcpy(sixel_frame_get_pixels(frame), pixels, sizeof(pixels));
        } else {
            status = sixel_frame_init_rgbf32_borrowed(frame, pixels,
                PLAYBACK_DELTA_WIDTH, PLAYBACK_DELTA_HEIGHT, linear);
        }
        if (status != SIXEL_OK) goto end;
        status = sixel_playback_submit(playback, frame, SIXEL_PLAYBACK_WAIT,
                                       -1, NULL);
        if (status != SIXEL_OK) goto end;
        status = sixel_playback_drain(playback, -1);
        if (status != SIXEL_OK) goto end;
        sixel_frame_unref(frame);
        frame = NULL;
    }
    if (sample.completed != PLAYBACK_DELTA_FRAMES ||
            memcmp(sample.painted, painted, sizeof(painted)) != 0 ||
            memcmp(sample.refine, refine, sizeof(refine)) != 0) {
        fprintf(stderr, "%s painted %zu/%zu/%zu pixels\n", gpu,
                sample.painted[0], sample.painted[1], sample.painted[2]);
        fprintf(stderr, "%s refinement flags %d/%d/%d\n", gpu,
                sample.refine[0], sample.refine[1], sample.refine[2]);
        status = SIXEL_LOGIC_ERROR;
    }
end:
    if (playback != NULL) sixel_playback_unref(playback);
    if (frame != NULL) sixel_frame_unref(frame);
    if (linear != NULL) sixel_color_def_free(linear);
    if (output != NULL) sixel_output_unref(output);
    if (encoder != NULL) sixel_encoder_unref(encoder);
    return status;
}
#endif

int
test_none_metal_rgbf32_playback_delta(int argc, char **argv)
{
#if defined(HAVE_METAL) && SIXEL_ENABLE_THREADS
    playback_test_buffer_t cpu, metal;
    SIXELSTATUS status;
    int failed, independent;

    independent = argc > 1 && strcmp(argv[1], "independent") == 0;
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    memset(&cpu, 0, sizeof(cpu));
    memset(&metal, 0, sizeof(metal));
    status = playback_delta_encode("off", &cpu, independent);
    if (status == SIXEL_OK)
        status = playback_delta_encode("force", &metal, independent);
    if (status != SIXEL_OK) {
        fprintf(stderr, "playback failed: %s\n",
                sixel_helper_get_additional_message());
    }
    failed = status != SIXEL_OK || cpu.size == 0 ||
        cpu.size != metal.size || memcmp(cpu.bytes, metal.bytes, cpu.size);
    free(metal.bytes);
    free(cpu.bytes);
    return failed;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
