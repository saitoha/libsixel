/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/colorspace.h"
#include "src/dither.h"
#include "src/factory.h"
#include "src/frame-normalize.h"
#include "src/gpu-palette.h"
#include "src/gpu-program.h"
#include "src/palette-heckbert-metal-float32.h"
#include "src/pixelformat.h"
#include "src/refresh-spatial-metal-float32.h"
#include "src/refresh-spatial.h"
#include "../../_support/planner/pipeline/playback_test_common.h"

#if defined(HAVE_VULKAN)
#include "src/filter-colors-vulkan-float32.h"
#include "src/palette-resident.h"
#endif

#if (defined(HAVE_METAL) || defined(HAVE_VULKAN)) && SIXEL_ENABLE_THREADS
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

#if defined(HAVE_METAL)
static SIXELSTATUS
playback_blockcull_probe(int ncolors)
{
    sixel_gpu_lookup_rgbf32_program_view_t program;
    sixel_allocator_t *allocator;
    sixel_factory_t *factory;
    void *object;
    SIXELSTATUS status;

    status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
    if (status != SIXEL_OK) return status;
    status = sixel_factory_get_default(&object);
    if (status == SIXEL_OK) {
        factory = object;
        status = sixel_gpu_palette_describe_rgbf32_lookup(factory, allocator,
            SIXEL_LUT_POLICY_BLOCKCULL, ncolors, &program);
        factory->vtbl->unref(factory);
    }
    sixel_allocator_unref(allocator);
    return status;
}

static int
playback_spatial_activity(void)
{
    enum { WIDTH = 267, HEIGHT = 259, PIXELS = WIDTH * HEIGHT };
    static int const spaces[] = {SIXEL_COLORSPACE_SRGB_LINEAR,
        SIXEL_COLORSPACE_OKLAB, SIXEL_COLORSPACE_LAB_D65,
        SIXEL_COLORSPACE_DIN99D};
    unsigned char rgb[PIXELS * 3], scratch[PIXELS * 3];
    uint32_t cpu[128], metal[128];
    sixel_refresh_spatial_metal_float32_t *activity;
    sixel_frame_t *frame;
    unsigned int x, y, value, i, offset;
    SIXELSTATUS status;
    int active, quiet;

    for (y = 0; y < HEIGHT; ++y) {
        for (x = 0; x < WIDTH; ++x) {
            offset = (y * WIDTH + x) * 3u;
            value = x < WIDTH / 2 ? ((x * 61u + y * 57u) & 255u) : 95u;
            rgb[offset] = (unsigned char)value;
            rgb[offset + 1u] = (unsigned char)((value * 13u) & 255u);
            rgb[offset + 2u] = (unsigned char)((value * 17u) & 255u);
        }
    }
    sixel_refresh_spatial_build(rgb, WIDTH, HEIGHT, scratch, cpu);
    active = quiet = 0;
    for (i = 0; i < 128u; ++i) {
        active |= cpu[i] != 0u;
        quiet |= cpu[i] != UINT32_MAX;
    }
    if (!active || !quiet) return 1;

    activity = NULL;
    status = SIXEL_OK;
    for (i = 0; i < sizeof(spaces) / sizeof(spaces[0]); ++i) {
        frame = NULL;
        status = sixel_frame_new(&frame, NULL);
        if (status == SIXEL_OK)
            status = sixel_frame_init_borrowed(frame, rgb, WIDTH, HEIGHT,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1);
        if (status == SIXEL_OK)
            status = sixel_frame_convert_metal_workspace(frame, spaces[i], 0);
        if (status == SIXEL_OK)
            status = sixel_refresh_spatial_metal_float32_build(&activity,
                frame, metal);
        sixel_frame_unref(frame);
        if (status != SIXEL_OK || memcmp(cpu, metal, sizeof(cpu)) != 0) {
            fprintf(stderr, "spatial map space=%d status=%x\n",
                spaces[i], (unsigned int)status);
            status = SIXEL_LOGIC_ERROR;
            break;
        }
    }
    sixel_refresh_spatial_metal_float32_free(activity);
    return status != SIXEL_OK;
}

static int
playback_workspace_input(int space)
{
    enum { COUNT = 4096 };
    unsigned char rgb[COUNT * 3];
    double source[3], expected[3], error, maximum;
    const float *converted;
    sixel_frame_t *frame;
    unsigned int i, channel;
    uint32_t state;
    SIXELSTATUS status;

    state = 793u;
    for (i = 0; i < COUNT * 3u; ++i) {
        state = state * 1664525u + 1013904223u;
        rgb[i] = (unsigned char)(state >> 24);
    }
    /* Include the achromatic axis, including the limits of byte RGB. */
    for (i = 0; i < 256u; ++i)
        memset(rgb + 3u * i, (int)i, 3u);
    frame = NULL;
    status = sixel_frame_new(&frame, NULL);
    if (status == SIXEL_OK)
        status = sixel_frame_init_borrowed(frame, rgb, COUNT, 1,
            SIXEL_PIXELFORMAT_RGB888, NULL, -1);
    if (status == SIXEL_OK)
        status = sixel_frame_convert_metal_workspace(frame, space, 0);
    maximum = 0.0;
    if (status == SIXEL_OK) {
        converted = (const float *)sixel_frame_get_pixels(frame);
        for (i = 0; i < COUNT; ++i) {
            for (channel = 0; channel < 3; ++channel)
                source[channel] = (float)rgb[3u * i + channel] / 255.0f;
            if (!sixel_color_convert(expected, source, SIXEL_COLORSPACE_SRGB,
                    space)) {
                status = SIXEL_BAD_INPUT;
                break;
            }
            for (channel = 0; channel < 3; ++channel) {
                error = fabs(converted[3u * i + channel] - expected[channel]);
                maximum = isfinite(error) ? fmax(error, maximum) : INFINITY;
            }
        }
        fprintf(stderr, "working conversion max error %.9g\n", maximum);
    }
    sixel_frame_unref(frame);
    return status != SIXEL_OK || maximum > 8e-6;
}

#endif

/* Compare the palette objective independent of palette slot order. */
static double
playback_heckbert_error(const float *input, unsigned int count,
                     const float *palette, unsigned int colors,
                     double chroma_squared)
{
    double total, best, error, delta;
    unsigned int i, j, c;

    total = 0.0;
    for (i = 0; i < count; ++i) {
        best = DBL_MAX;
        for (j = 0; j < colors; ++j) {
            error = 0.0;
            for (c = 0; c < 3; ++c) {
                delta = (double)input[3u * i + c] - palette[3u * j + c];
                error += delta * delta * (c == 0 ? 1.0 : chroma_squared);
            }
            if (error < best) best = error;
        }
        total += best;
    }
    return total;
}

static int
playback_delta_native_heckbert(unsigned int count, unsigned int limit,
                               int pixelformat)
{
    float input[8192 * 3], *output, spacing, chroma;
    unsigned int i, colors, distinct;
    uint32_t random;
    double error, chroma_squared;
#if defined(HAVE_METAL)
    unsigned int certified, code, channel;
    void *storage;
    double coordinates[3], rgb[3];
    sixel_heckbert_native_rgb101_t const *gpu_codes;
    int space;
#else
    float native[3 * SIXEL_PALETTE_MAX];
#endif
    sixel_dither_t *cpu;
    sixel_palette_float32_entries_view_t view;
    SIXELSTATUS status;
    int ok, oklab;

    /* Exercise close priorities and the native signed coordinate ranges. */
    random = 5u;
    oklab = pixelformat == SIXEL_PIXELFORMAT_OKLABFLOAT32;
#if defined(HAVE_METAL)
    space = sixel_pixelformat_get_colorspace(pixelformat);
#endif
    spacing = count == 8192u ? 0x1p-16f : 0x1p-12f;
    chroma = pixelformat == SIXEL_PIXELFORMAT_CIELABFLOAT32 ? 6.0f :
        pixelformat == SIXEL_PIXELFORMAT_DIN99DFLOAT32 ? 4.0f : 1.0f;
    chroma_squared = oklab ? 1.0 : 0.25;
    for (i = 0; i < count; ++i) {
        random = 1664525u * random + 1013904223u;
        input[3u * i] = 0.375f + (float)i * spacing;
        input[3u * i + 1u] = ((float)(random >> 8u) * 0x1p-25f - 0.25f) *
            chroma;
        random = 1664525u * random + 1013904223u;
        input[3u * i + 2u] = ((float)(random >> 8u) * 0x1p-25f - 0.25f) *
            chroma;
    }
    status = sixel_dither_new(&cpu, limit, NULL);
    if (status != SIXEL_OK) return 1;
    status = sixel_dither_initialize(cpu, (unsigned char *)input, count, 1,
        pixelformat, SIXEL_LARGE_NORM,
        SIXEL_REP_AVERAGE_COLORS, SIXEL_QUALITY_FULL);
    if (status == SIXEL_OK)
        status = cpu->palette->vtbl->get_entries_float32(cpu->palette, &view);
#if defined(HAVE_METAL)
    storage = NULL;
    if (status == SIXEL_OK)
        status = sixel_palette_heckbert_metal_native(NULL, input, NULL,
            count, pixelformat, limit, 1, &storage, &output, &colors,
            &distinct);
    certified = 0;
#else
    output = native;
    if (status == SIXEL_OK)
        status = sixel_palette_heckbert_vulkan_native(input, count,
            pixelformat, limit, 1, output, &colors, &distinct);
#endif
    ok = status == SIXEL_OK && colors == limit && distinct == count &&
        view.entry_count == limit;
    if (ok) {
        error = playback_heckbert_error(input, count, view.entries, limit,
            chroma_squared);
        ok = playback_heckbert_error(input, count, output, limit,
            chroma_squared) <= 1.001 * error;
#if defined(HAVE_METAL)
        gpu_codes = (void const *)(output + SIXEL_PALETTE_MAX * 3u);
        for (i = 0; i < limit; ++i) {
            for (channel = 0; channel < 3; ++channel) {
                coordinates[channel] = output[3u * i + channel];
                ok &= isfinite(coordinates[channel]);
            }
            if ((gpu_codes[i].code & 0x80000000u) == 0u)
                continue;
            ++certified;
            ok &= memcmp(gpu_codes[i].coordinates, output + 3u * i,
                         sizeof(gpu_codes[i].coordinates)) == 0;
            if (!sixel_color_convert_output(rgb, coordinates,
                    space, SIXEL_COLORSPACE_SRGB)) {
                ok = 0;
                continue;
            }
            for (channel = 0; channel < 3; ++channel) {
                code = (unsigned int)(fmin(1.0, fmax(0.0, rgb[channel])) *
                                      100.0 + 0.5);
                ok &= code == (unsigned char)(gpu_codes[i].code >>
                      (8u * channel));
            }
        }
        ok &= certified != 0;
#endif
    }
#if defined(HAVE_METAL)
    if (storage != NULL) sixel_gpu_metal_release_frame_pixels(storage);
#endif
    sixel_dither_unref(cpu);
    return ok ? 0 : 1;
}

static void
playback_delta_done(sixel_playback_result_t const *result, void *context)
{
    playback_delta_result_t *sample;

    sample = context;
    /* The worker's error detail is thread-local and may be empty in drain. */
    if (result->status != SIXEL_OK) {
        fprintf(stderr, "playback frame %llu status 0x%04x: %s\n",
                (unsigned long long)result->sequence,
                (unsigned int)result->status,
                sixel_helper_get_additional_message());
    }
    if (result->status == SIXEL_OK &&
            sample->completed < PLAYBACK_DELTA_FRAMES &&
            result->sequence == sample->completed + 1) {
        sample->painted[sample->completed] = result->painted_pixels;
        sample->refine[sample->completed++] = result->needs_6delta_refinement;
    }
}

static SIXELSTATUS
playback_delta_encode(char const *gpu, char const *lookup,
                      playback_test_buffer_t *wire, int independent,
                      int refresh, int ahead_stages, int exact_damage,
                      char const *cluster_icc, char const *oklab_dither,
                      int oklab, int oklab_independent, int oklab_diffusion,
                      char const *palette_colors, char const *working_space,
                      char const *spatial)
{
    static struct {
        int flag;
        char const *value;
    } const options[] = {
        { SIXEL_OPTFLAG_BUILTIN_PALETTE, "xterm16" },
        { SIXEL_OPTFLAG_UPDATE_POLICY, "delta:threshold=4:error=skip" },
        { SIXEL_OPTFLAG_DIFFUSION, "none" },
        { SIXEL_OPTFLAG_WORKING_COLORSPACE, "srgb" },
        { SIXEL_OPTFLAG_CLUSTERING_COLORSPACE, "srgb" },
        { SIXEL_OPTFLAG_PALETTE_TYPE, "rgb" },
        { SIXEL_OPTFLAG_PRECISION_POLICY, "float32" },
    };
    size_t painted[] = {
        PLAYBACK_DELTA_WIDTH * PLAYBACK_DELTA_HEIGHT, 8 * 6, 0
    };
    int refine[] = { 0, 0, 1 };
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_playback_t *playback;
    sixel_frame_t *frame;
    sixel_color_def_t *source_color;
#if defined(HAVE_METAL)
    void *metal;
#endif
    sixel_playback_config_t config;
    sixel_playback_options_t submit;
    sixel_playback_stage_sample_t stages;
    sixel_playback_pipeline_sample_t pipeline_sample;
    playback_delta_result_t sample;
    float pixels[PLAYBACK_DELTA_WIDTH * PLAYBACK_DELTA_HEIGHT * 3];
    unsigned char rgb[PLAYBACK_DELTA_FRAMES]
                     [PLAYBACK_DELTA_WIDTH * PLAYBACK_DELTA_HEIGHT * 3];
    size_t i;
    float gray;
    int n, x, y, channel, width, height;
    SIXELSTATUS status;

    encoder = NULL;
    output = NULL;
    playback = NULL;
    frame = NULL;
    source_color = NULL;
    memset(&sample, 0, sizeof(sample));
    width = PLAYBACK_DELTA_WIDTH;
    height = PLAYBACK_DELTA_HEIGHT;
    if (independent) painted[2] = 1;
    if (exact_damage) refine[2] = 0;
    if (refresh) {
        width = height = 64;
        painted[0] = 4096;
        painted[1] = painted[2] = 2048;
        refine[1] = 1;
        refine[2] = 1;
    }
    status = sixel_encoder_new(&encoder, NULL);
    if (status != SIXEL_OK) goto end;
    status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_GPU_POLICY, gpu);
    for (i = 0; status == SIXEL_OK &&
            i < sizeof(options) / sizeof(options[0]); ++i) {
        if ((independent || oklab) &&
                options[i].flag == SIXEL_OPTFLAG_BUILTIN_PALETTE)
            continue;
        if (refresh && options[i].flag == SIXEL_OPTFLAG_UPDATE_POLICY)
            continue;
        if (oklab && options[i].flag == SIXEL_OPTFLAG_CLUSTERING_COLORSPACE)
            continue;
        if (oklab && options[i].flag == SIXEL_OPTFLAG_DIFFUSION)
            continue;
        status = sixel_encoder_setopt(encoder, options[i].flag,
            oklab && !oklab_independent &&
                options[i].flag == SIXEL_OPTFLAG_PRECISION_POLICY
                ? "auto" : options[i].value);
    }
    if (status == SIXEL_OK && strcmp(lookup, "auto") != 0)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_LUT_POLICY,
                                      lookup);
    if ((independent || oklab) && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_COLORS,
                                      palette_colors);
    if (oklab && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_WORKING_COLORSPACE,
                                      working_space);
    if (oklab && status == SIXEL_OK && strcmp(oklab_dither, "auto") != 0)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_DIFFUSION,
                                      oklab_dither);
    if (oklab && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_ALPHA_POLICY,
                                      "keep");
    if (oklab && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_UPDATE_POLICY,
            spatial != NULL ? spatial : "delta:T48:L4:J1:G0:Bhorizontal8");
    if (cluster_icc != NULL && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder,
            SIXEL_OPTFLAG_CLUSTERING_COLORSPACE, cluster_icc);
    if (cluster_icc != NULL && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_DIFFUSION, "fs");
    if (cluster_icc != NULL && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_UPDATE_POLICY,
            "delta:T48:L4:J4:G0:Bhorizontal8");
    if (refresh && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_UPDATE_POLICY,
            "delta:threshold=48:error=skip:refresh=2");
    if ((ahead_stages || exact_damage) && status == SIXEL_OK)
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_THREADING_POLICY,
            "balanced:global_budget=4:prepare=ahead");
    if (exact_damage && status == SIXEL_OK)
        status = sixel_encoder_set_6delta_plane_size(encoder, width, height);
    if (status != SIXEL_OK) goto end;
    status = sixel_output_new(&output, playback_test_write, wire, NULL);
    if (status != SIXEL_OK) goto end;
    status = sixel_playback_config_init(&config, sizeof(config));
    if (status != SIXEL_OK) goto end;
    config.capacity = 2;
    /* AUTO can use the ordinary prepare worker and current-frame palette
     * rather than the independent GPU controller. */
    config.palette_mode = !oklab_independent && (ahead_stages || exact_damage)
        ? SIXEL_PLAYBACK_PALETTE_AUTO : SIXEL_PLAYBACK_PALETTE_PER_FRAME;
    config.done = playback_delta_done;
    config.done_context = &sample;
    status = sixel_playback_new(&playback, encoder, output, &config, NULL);
    if (status != SIXEL_OK) goto end;
    source_color = sixel_color_def_new_named(refresh ? "srgb" : "srgb-linear");
    if (source_color == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    status = sixel_playback_options_init(&submit, sizeof(submit));
    if (status != SIXEL_OK) goto end;
    for (n = 0; n < PLAYBACK_DELTA_FRAMES; ++n) {
        if (exact_damage && spatial == NULL) {
            width = n == 1 ? 8 : PLAYBACK_DELTA_WIDTH;
            height = n == 1 ? 6 : PLAYBACK_DELTA_HEIGHT;
        }
        gray = (float)((n == 0 ? 102.0 : 108.0) / 255.0);
        for (i = 0, y = 0; y < height; ++y) {
            for (x = 0; x < width; ++x) {
                if (oklab && (n != 1 || spatial != NULL)) {
                    pixels[i++] = ((x * 11 + y * 2 + 4 * n) & 255) / 255.0f;
                    pixels[i++] = ((x * 3 + y * 5) & 255) / 255.0f;
                    pixels[i++] = ((x * 7 + y * 9) & 255) / 255.0f;
                    continue;
                }
                if (refresh) {
                    pixels[i++] = gray;
                    pixels[i++] = gray;
                    pixels[i++] = gray;
                    continue;
                }
                /* Change only the first strip and repeat the changed frame.
                 * A successful keep must preserve the updated color. */
                if (exact_damage) {
                    /* Paint a blue damage rectangle at (8, 0), then
                     * include it in the next full-frame comparison. */
                    channel = n == 1 || (n == 2 && x >= 8 && x < 16 && y < 6)
                        ? 2 : (x / 8 + y / 6) % 3;
                } else {
                    channel = n > 0 && x < 8 && y < 6
                        ? 2 : (x / 8 + y / 6) % 3;
                }
                pixels[i++] = (float)(channel == 0);
                pixels[i++] = (float)(channel == 1);
                pixels[i++] = (float)(channel == 2);
            }
        }
        if (!refresh && !exact_damage && n == 2) {
            /* The blue strip stays on screen. One red component is on
             * the gamma-space comparison boundary; the next is safely
             * inside it and must request refinement. */
            pixels[0] = (float)(4.0 / (255.0 * 12.92));
            pixels[3] = 0x1p-12f;
        }
        status = sixel_frame_new(&frame, NULL);
        if (status != SIXEL_OK) goto end;
        if (oklab) {
            for (i = 0; i < (size_t)width * height * 3; ++i)
                rgb[n][i] = (unsigned char)(pixels[i] * 255.0f);
            status = sixel_frame_init_borrowed(frame, rgb[n], width, height,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1);
#if defined(HAVE_METAL)
        } else if (independent && strcmp(gpu, "force") == 0) {
            status = sixel_frame_alloc_rgbf32_metal(frame,
                width, height, source_color, &metal);
            if (status == SIXEL_OK)
                memcpy(sixel_frame_get_pixels(frame), pixels,
                    (size_t)width * height * 3 * sizeof(*pixels));
#endif
        } else {
            status = sixel_frame_init_rgbf32_borrowed(frame, pixels,
                width, height, source_color);
        }
        if (status != SIXEL_OK) goto end;
        /* The compositor sets a zero ceiling for the changed UI frame.
         * The following frame returns to the normal threshold. */
        if (exact_damage && spatial == NULL) {
            submit.flags = SIXEL_PLAYBACK_OPTION_ORIGIN |
                SIXEL_PLAYBACK_OPTION_THRESHOLD_LIMIT;
            submit.origin_x = n == 1 ? 8 : 0;
            submit.threshold_limit = n == 1 ? 0 : 255;
        }
        status = sixel_playback_submit(playback, frame, SIXEL_PLAYBACK_WAIT,
                                       -1, &submit);
        if (status != SIXEL_OK) goto end;
        if (oklab_independent && n == 0) {
            sixel_frame_unref(frame);
            frame = NULL;
            continue;
        }
        status = sixel_playback_drain(playback, -1);
        if (status != SIXEL_OK) goto end;
        if (oklab_independent && strcmp(gpu, "force") == 0) {
            memset(&pipeline_sample, 0, sizeof(pipeline_sample));
            pipeline_sample.struct_size = sizeof(pipeline_sample);
            status = sixel_playback_get_pipeline_sample(playback, n + 1,
                &pipeline_sample);
            if (status != SIXEL_OK) goto end;
            if (!(pipeline_sample.valid &
                    SIXEL_PLAYBACK_PIPELINE_INDEPENDENT)) {
                status = SIXEL_LOGIC_ERROR;
                goto end;
            }
        }
        if (ahead_stages && n > 0) {
            memset(&stages, 0, sizeof(stages));
            stages.struct_size = sizeof(stages);
            status = sixel_playback_get_stage_sample(playback, n + 1, &stages);
            if (status != SIXEL_OK) goto end;
            if ((stages.valid & (SIXEL_PLAYBACK_STAGE_PREPARE |
                                SIXEL_PLAYBACK_STAGE_EMIT)) !=
                    (SIXEL_PLAYBACK_STAGE_PREPARE | SIXEL_PLAYBACK_STAGE_EMIT)
                    ||
                    stages.prepare_seconds <= 0 || stages.emit_seconds <= 0) {
                fprintf(stderr, "%s frame %d stage flags %u\n", gpu, n + 1,
                    stages.valid);
                status = SIXEL_LOGIC_ERROR;
                goto end;
            }
        }
        sixel_frame_unref(frame);
        frame = NULL;
    }
    if (sample.completed != PLAYBACK_DELTA_FRAMES ||
            (oklab_diffusion &&
             (sample.painted[0] !=
                  PLAYBACK_DELTA_WIDTH * PLAYBACK_DELTA_HEIGHT ||
              (spatial == NULL && sample.painted[1] != 8 * 6) ||
              (spatial != NULL &&
               (sample.painted[1] == 0 ||
                sample.painted[1] >= sample.painted[0])) ||
              sample.painted[2] == 0 ||
              sample.painted[2] >= sample.painted[0])) ||
            (cluster_icc == NULL && !oklab &&
             (memcmp(sample.painted, painted, sizeof(painted)) != 0 ||
              memcmp(sample.refine, refine, sizeof(refine)) != 0))) {
        fprintf(stderr, "%s painted %zu/%zu/%zu pixels\n", gpu,
                sample.painted[0], sample.painted[1], sample.painted[2]);
        fprintf(stderr, "%s refinement flags %d/%d/%d\n", gpu,
                sample.refine[0], sample.refine[1], sample.refine[2]);
        status = SIXEL_LOGIC_ERROR;
    }
end:
    if (playback != NULL) sixel_playback_unref(playback);
    if (frame != NULL) sixel_frame_unref(frame);
    if (source_color != NULL) sixel_color_def_free(source_color);
    if (output != NULL) sixel_output_unref(output);
    if (encoder != NULL) sixel_encoder_unref(encoder);
    return status;
}
#endif

int
test_none_metal_rgbf32_playback_delta(int argc, char **argv)
{
#if (defined(HAVE_METAL) || defined(HAVE_VULKAN)) && SIXEL_ENABLE_THREADS
    playback_test_buffer_t cpu, gpu;
    SIXELSTATUS status;
    char const *lookup, *cluster_icc, *oklab_dither, *palette_colors;
    char const *working_space, *spatial;
    int failed, independent, refresh, ahead_stages, exact_damage, oklab;
    int oklab_independent, oklab_diffusion;

    ahead_stages = argc > 1 && strcmp(argv[1], "ahead-stages") == 0;
    oklab_diffusion = argc > 1 &&
        strcmp(argv[1], "oklab-diffusion") == 0;
    oklab_independent = oklab_diffusion || (argc > 1 &&
        strcmp(argv[1], "oklab-fhedt-independent") == 0);
    oklab = oklab_independent ||
        (argc > 1 && strcmp(argv[1], "oklab-fhedt") == 0);
    exact_damage = oklab || (argc > 1 && (strcmp(argv[1], "ordered") == 0 ||
                                         strcmp(argv[1], "vptree") == 0));
    lookup = oklab_diffusion && argc > 3 ? argv[3] :
        oklab ? "fhedt" : exact_damage ? argv[1] : "none";
    oklab_dither = oklab && argc > 2 ? argv[2] : "a_dither";
    palette_colors = oklab_diffusion && argc > 4 ? argv[4] : "16";
    working_space = oklab_diffusion && argc > 5 ? argv[5] : "oklab";
    spatial = oklab_diffusion && argc > 6 ? argv[6] : NULL;
    cluster_icc = argc > 1 && strncmp(argv[1], "icc:", 4) == 0
        ? argv[1] : NULL;
    refresh = ahead_stages || (argc > 1 && strcmp(argv[1], "refresh") == 0);
    independent = refresh || cluster_icc != NULL ||
        (argc > 1 && strcmp(argv[1], "independent") == 0);
#if defined(HAVE_VULKAN)
    if (strstr(argv[0], "vulkan") != NULL) {
        if (!sixel_vulkan_float32_delta_available()) return 77;
    } else
#endif
    {
#if defined(HAVE_METAL)
    if (!sixel_gpu_palette_metal_rgbf32_is_available()) return 77;
    if (strcmp(lookup, "blockcull") == 0) {
        /* Skip only when the device lacks the blockcull execution geometry.
         * Playback errors after a successful probe must still fail. */
        status = playback_blockcull_probe(atoi(palette_colors));
        if (status != SIXEL_OK) {
            fprintf(stderr, "%s\n", sixel_helper_get_additional_message());
            return status == SIXEL_NOT_IMPLEMENTED ? 77 : 1;
        }
    }
    if (argc > 1 && strcmp(argv[1], "spatial-map") == 0)
        return playback_spatial_activity();
    if (argc > 2 && strcmp(argv[1], "workspace-input") == 0)
        return playback_workspace_input(strcmp(argv[2], "srgb-linear") == 0
            ? SIXEL_COLORSPACE_SRGB_LINEAR
            : strcmp(argv[2], "lab-d65") == 0 ? SIXEL_COLORSPACE_LAB_D65
            : SIXEL_COLORSPACE_DIN99D);
#else
        return 77;
#endif
    }
    if (argc > 1 && strcmp(argv[1], "oklab-heckbert") == 0)
        return playback_delta_native_heckbert(8192, 32,
            SIXEL_PIXELFORMAT_OKLABFLOAT32);
    if (argc > 1 && strcmp(argv[1], "oklab-heckbert-close-ranks") == 0)
        return playback_delta_native_heckbert(24, 16,
            SIXEL_PIXELFORMAT_OKLABFLOAT32);
    if (argc > 1 && strcmp(argv[1], "lab-heckbert") == 0)
        return playback_delta_native_heckbert(8192, 32,
            SIXEL_PIXELFORMAT_CIELABFLOAT32);
    if (argc > 1 && strcmp(argv[1], "din99d-heckbert") == 0)
        return playback_delta_native_heckbert(8192, 32,
            SIXEL_PIXELFORMAT_DIN99DFLOAT32);
    memset(&cpu, 0, sizeof(cpu));
    memset(&gpu, 0, sizeof(gpu));
    if (argc > 1 && strcmp(argv[1], "reject-fhedt-weights") == 0) {
        status = playback_delta_encode("force", "fhedt:weights=2/1/1",
            &gpu, 0, 0, 0, 1, NULL, "lso2", 1, 1, 0, "16", "oklab",
            "delta:T16");
        failed = status != SIXEL_FEATURE_ERROR || gpu.size != 0;
        if (failed) {
            fprintf(stderr, "forced FHEDT status 0x%04x, output %zu bytes\n",
                    (unsigned int)status, gpu.size);
        }
        free(gpu.bytes);
        return failed;
    }
    status = playback_delta_encode("off", lookup, &cpu, independent, refresh,
                                   ahead_stages, exact_damage, cluster_icc,
                                   oklab_dither, oklab, oklab_independent,
                                   oklab_diffusion, palette_colors,
                                   working_space, spatial);
    if (status == SIXEL_OK)
        status = playback_delta_encode("force", lookup, &gpu, independent,
                                       refresh, ahead_stages, exact_damage,
                                       cluster_icc, oklab_dither, oklab,
                                       oklab_independent, oklab_diffusion,
                                       palette_colors, working_space, spatial);
    if (status != SIXEL_OK) {
        fprintf(stderr, "playback status 0x%04x: %s\n", (unsigned int)status,
                sixel_helper_get_additional_message());
    }
    /* GPU diffusion uses a parallel carry order. Both paths must paint the
     * damage rectangle and keep pixels on the next full submission. */
    failed = status != SIXEL_OK || cpu.size == 0 || gpu.size == 0 ||
        (!oklab_diffusion &&
         (cpu.size != gpu.size || memcmp(cpu.bytes, gpu.bytes, cpu.size)));
    if (failed && status == SIXEL_OK) {
        fprintf(stderr, "playback byte mismatch: CPU %zu, GPU %zu bytes\n",
                cpu.size, gpu.size);
    }
    free(gpu.bytes);
    free(cpu.bytes);
    return failed;
#else
    (void)argc;
    (void)argv;
    return 77;
#endif
}
