/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tests/_support/planner/pipeline/playback_test_common.h"

enum { READONLY_WIDTH = 96, READONLY_HEIGHT = 48, READONLY_FRAMES = 3 };

typedef struct readonly_case {
    int is_float;
    int flags[2];
    char const *values[2];
} readonly_case_t;

/* Each conversion that may work in place, then paths that only read. */
static readonly_case_t const readonly_cases[] = {
    {0, {SIXEL_OPTFLAG_WORKING_COLORSPACE, 0}, {"srgb-linear", NULL}},
    {0, {SIXEL_OPTFLAG_WORKING_COLORSPACE, 0}, {"oklab", NULL}},
    {1, {SIXEL_OPTFLAG_WORKING_COLORSPACE, 0}, {"oklab", NULL}},
    {1, {SIXEL_OPTFLAG_WORKING_COLORSPACE, 0}, {"srgb", NULL}},
    {0, {SIXEL_OPTFLAG_OUTPUT_COLORSPACE, 0},
        {"srgb:gamut=edge-seeker", NULL}},
    {1, {SIXEL_OPTFLAG_OUTPUT_COLORSPACE, 0},
        {"srgb:gamut=edge-seeker", NULL}},
    {0, {SIXEL_OPTFLAG_CROP, 0}, {"40x24+8+6", NULL}},
    {1, {SIXEL_OPTFLAG_CROP, 0}, {"40x24+8+6", NULL}},
    {0, {SIXEL_OPTFLAG_WIDTH, 0}, {"60", NULL}},
    {0, {SIXEL_OPTFLAG_PRECISION_POLICY, 0}, {"float32", NULL}},
    {0, {0, 0}, {NULL, NULL}},
    {0, {SIXEL_OPTFLAG_DIFFUSION, 0}, {"lso2", NULL}},
    {0, {SIXEL_OPTFLAG_UPDATE_POLICY, 0}, {"delta:T8", NULL}},
    {0, {SIXEL_OPTFLAG_UPDATE_POLICY, SIXEL_OPTFLAG_DIFFUSION},
        {"delta:T8", "lso2"}}
};

static void
readonly_fill(void *pixels, int is_float, int index)
{
    int i;
    int value;

    for (i = 0; i < READONLY_WIDTH * READONLY_HEIGHT * 3; ++i) {
        value = (i * 7 + i / (READONLY_WIDTH * 3) * 5 + index * 31) % 256;
        if (is_float) ((float *)pixels)[i] = (float)value / 255.0f;
        else ((unsigned char *)pixels)[i] = (unsigned char)value;
    }
}

static sixel_frame_t *
readonly_frame(void *pixels, int is_float)
{
    sixel_frame_t *frame;

    frame = NULL;
    if (sixel_frame_new(&frame, NULL) != SIXEL_OK) return NULL;
    if (sixel_frame_init_borrowed(frame, pixels, READONLY_WIDTH,
            READONLY_HEIGHT, is_float ? SIXEL_PIXELFORMAT_RGBFLOAT32
            : SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK) {
        sixel_frame_unref(frame);
        return NULL;
    }
    return frame;
}

/* Encode the same frames, borrowing one buffer for the image and the palette
 * source when SHARED, or giving each its own writable buffer otherwise. */
static int
readonly_encode(readonly_case_t const *test, char const *threads,
    int shared, playback_test_buffer_t *bytes)
{
    static float images[READONLY_FRAMES]
        [READONLY_WIDTH * READONLY_HEIGHT * 3];
    static float sources[READONLY_FRAMES]
        [READONLY_WIDTH * READONLY_HEIGHT * 3];
    static float expected[READONLY_WIDTH * READONLY_HEIGHT * 3];
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_playback_t *playback;
    sixel_playback_config_t config;
    sixel_playback_options_t options;
    sixel_frame_t *frame;
    sixel_frame_t *source;
    int i;
    int ok;

    ok = 0;
    output = NULL;
    playback = NULL;
    frame = source = NULL;
    encoder = playback_test_encoder(0, threads);
    if (encoder == NULL) goto end;
    for (i = 0; i < 2 && test->values[i] != NULL; ++i) {
        if (sixel_encoder_setopt(encoder, test->flags[i],
                test->values[i]) != SIXEL_OK) goto end;
    }
    if (sixel_output_new(&output, playback_test_write, bytes, NULL)
            != SIXEL_OK) goto end;
    (void)sixel_playback_config_init(&config, sizeof(config));
    config.capacity = READONLY_FRAMES;
    if (sixel_playback_new(&playback, encoder, output, &config,
            NULL) != SIXEL_OK) goto end;
    for (i = 0; i < READONLY_FRAMES; ++i) {
        readonly_fill(images[i], test->is_float, i);
        readonly_fill(sources[i], test->is_float, i);
        frame = readonly_frame(images[i], test->is_float);
        source = readonly_frame(shared ? images[i] : sources[i],
            test->is_float);
        if (frame == NULL || source == NULL) goto end;
        (void)sixel_playback_options_init(&options, sizeof(options));
        options.palette_source = source;
        if (shared) options.flags |= SIXEL_PLAYBACK_OPTION_READONLY;
        if (sixel_playback_submit(playback, frame, SIXEL_PLAYBACK_WAIT, -1,
                &options) != SIXEL_OK) goto end;
        sixel_frame_unref(frame);
        sixel_frame_unref(source);
        frame = source = NULL;
    }
    if (sixel_playback_drain(playback, -1) != SIXEL_OK) goto end;
    for (i = 0; shared && i < READONLY_FRAMES; ++i) {
        memset(expected, 0, sizeof(expected));
        readonly_fill(expected, test->is_float, i);
        if (memcmp(expected, images[i], READONLY_WIDTH * READONLY_HEIGHT *
                (test->is_float ? 12u : 3u)) != 0) {
            fprintf(stderr, "frame %d: read-only pixels changed\n", i);
            goto end;
        }
    }
    ok = 1;
end:
    if (frame != NULL) sixel_frame_unref(frame);
    if (source != NULL) sixel_frame_unref(source);
    if (playback != NULL) sixel_playback_unref(playback);
    if (output != NULL) sixel_output_unref(output);
    if (encoder != NULL) sixel_encoder_unref(encoder);
    if (!ok) fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
    return ok;
}

int
test_playback_readonly(int argc, char **argv)
{
    static char const *const threads[] = {"1", "4"};
    playback_test_buffer_t shared;
    playback_test_buffer_t separate;
    size_t i;
    size_t j;
    int ok;

    (void)argc;
    (void)argv;
    ok = 1;
    for (i = 0; i < sizeof(readonly_cases) / sizeof(readonly_cases[0]); ++i) {
        for (j = 0; j < 2; ++j) {
            memset(&shared, 0, sizeof(shared));
            memset(&separate, 0, sizeof(separate));
            if (!readonly_encode(&readonly_cases[i], threads[j], 1,
                        &shared) ||
                    !readonly_encode(&readonly_cases[i], threads[j], 0,
                        &separate) ||
                    shared.size == 0 || shared.size != separate.size ||
                    memcmp(shared.bytes, separate.bytes, shared.size) != 0) {
                fprintf(stderr, "case %zu, %s threads failed\n", i,
                    threads[j]);
                ok = 0;
            }
            free(shared.bytes);
            free(separate.bytes);
        }
    }
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
