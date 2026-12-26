/* SPDX-License-Identifier: MIT */
/*
 * An allocated frame lends its pixels to submitted frames without changing
 * results: both Metal scalers write the same bytes into it as into plain
 * memory, playback emits the same stream while a small pool is refilled, and
 * read-only pixels stay intact. The borrowing frame keeps its owner alive.
 * With a Metal device, a borrowing frame resolves to the owner's buffer.
 */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <6cells.h>

#include "src/frame.h"
#include "src/gpu-palette.h"
#include "tests/_support/planner/pipeline/playback_test_common.h"

enum {
    SHARED_WIDTH = 320, SHARED_HEIGHT = 192, SHARED_FRAMES = 6,
    SHARED_POOL = 2, SHARED_BYTES = SHARED_WIDTH * SHARED_HEIGHT * 3
};

static void
shared_fill(unsigned char *pixels, int index)
{
    int x;
    int y;

    for (y = 0; y < SHARED_HEIGHT; ++y) {
        for (x = 0; x < SHARED_WIDTH; ++x) {
            *pixels++ = (unsigned char)(x * 255 / SHARED_WIDTH);
            *pixels++ = (unsigned char)(y * 255 / SHARED_HEIGHT);
            *pixels++ = (unsigned char)(
                (x + index * 9) % SHARED_WIDTH < 48 ? 230 : 40);
        }
    }
}

static int
shared_encode(char const *gpu, char const *diffusion, int shared,
    playback_test_buffer_t *bytes)
{
    static unsigned char expected[SHARED_BYTES];
    sixel_frame_t *pool[SHARED_POOL];
    unsigned char *plain[SHARED_POOL];
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_playback_t *playback;
    sixel_playback_config_t config;
    sixel_playback_options_t options;
    sixel_frame_t *frame;
    unsigned char *pixels;
    int ok;
    int i;

    ok = 0;
    output = NULL;
    playback = NULL;
    frame = NULL;
    memset(pool, 0, sizeof(pool));
    memset(plain, 0, sizeof(plain));
    encoder = playback_test_encoder(1, "2");
    if (encoder == NULL || sixel_encoder_setopt(encoder,
            SIXEL_OPTFLAG_GPU_POLICY, gpu) != SIXEL_OK ||
            sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_DIFFUSION, diffusion)
            != SIXEL_OK) goto end;
    if (sixel_output_new(&output, playback_test_write, bytes, NULL)
            != SIXEL_OK) goto end;
    (void)sixel_playback_config_init(&config, sizeof(config));
    config.capacity = 2;
    if (sixel_playback_new(&playback, encoder, output, &config, NULL)
            != SIXEL_OK) goto end;
    for (i = 0; i < SHARED_POOL; ++i) {
        if (shared) {
            if (sixel_frame_new(&pool[i], NULL) != SIXEL_OK ||
                    sixel_frame_alloc(pool[i], SHARED_WIDTH, SHARED_HEIGHT,
                        SIXEL_PIXELFORMAT_RGB888) != SIXEL_OK) goto end;
        } else {
            plain[i] = malloc(SHARED_BYTES);
            if (plain[i] == NULL) goto end;
        }
    }
    for (i = 0; i < SHARED_FRAMES; ++i) {
        /* A drained queue has returned every borrowed buffer. */
        if (i % SHARED_POOL == 0 &&
                sixel_playback_drain(playback, -1) != SIXEL_OK) goto end;
        pixels = shared ? sixel_frame_get_pixels(pool[i % SHARED_POOL])
            : plain[i % SHARED_POOL];
        shared_fill(pixels, i);
        if (sixel_frame_new(&frame, NULL) != SIXEL_OK ||
                sixel_frame_init_borrowed(frame, pixels, SHARED_WIDTH,
                    SHARED_HEIGHT, SIXEL_PIXELFORMAT_RGB888, NULL, -1)
                != SIXEL_OK) goto end;
        if (shared && sixel_frame_set_pixel_owner(frame,
                pool[i % SHARED_POOL]) != SIXEL_OK) goto end;
        (void)sixel_playback_options_init(&options, sizeof(options));
        options.flags |= SIXEL_PLAYBACK_OPTION_READONLY;
        if (sixel_playback_submit(playback, frame, SIXEL_PLAYBACK_WAIT, -1,
                &options) != SIXEL_OK) goto end;
        sixel_frame_unref(frame);
        frame = NULL;
    }
    if (sixel_playback_drain(playback, -1) != SIXEL_OK) goto end;
    for (i = 0; i < SHARED_POOL; ++i) {
        shared_fill(expected, SHARED_FRAMES - SHARED_POOL + i);
        pixels = shared ? sixel_frame_get_pixels(pool[i]) : plain[i];
        if (memcmp(expected, pixels, SHARED_BYTES) != 0) {
            fprintf(stderr, "read-only pixels changed\n");
            goto end;
        }
    }
    ok = 1;
end:
    if (frame != NULL) sixel_frame_unref(frame);
    if (playback != NULL) sixel_playback_unref(playback);
    if (output != NULL) sixel_output_unref(output);
    if (encoder != NULL) sixel_encoder_unref(encoder);
    for (i = 0; i < SHARED_POOL; ++i) {
        if (pool[i] != NULL) sixel_frame_unref(pool[i]);
        free(plain[i]);
    }
    return ok;
}

static int
shared_playback(char const *gpu, char const *diffusion)
{
    playback_test_buffer_t plain;
    playback_test_buffer_t shared;
    int ok;

    memset(&plain, 0, sizeof(plain));
    memset(&shared, 0, sizeof(shared));
    ok = shared_encode(gpu, diffusion, 0, &plain) &&
        shared_encode(gpu, diffusion, 1, &shared) && plain.size != 0 &&
        plain.size == shared.size &&
        memcmp(plain.bytes, shared.bytes, plain.size) == 0;
    if (!ok) {
        fprintf(stderr, "playback differs: gpu=%s diffusion=%s\n", gpu,
                diffusion);
    }
    free(plain.bytes);
    free(shared.bytes);
    return ok;
}

#if defined(HAVE_METAL)
#define SHARED_INPUT(frame, pixels) \
    sixel_frame_get_metal_input(sixel_frame_as_interface(frame), pixels)

static int
shared_scalers(void)
{
    enum { W = 64, H = 64, DW = 38, DH = 34 };
    unsigned char y[W * H], uv[W * H / 2], plain[DW * DH * 3];
    unsigned char const *planes[3] = {y, uv, NULL};
    int const strides[3] = {W, W, 0};
    sixel_ycbcr_rgb8_fixed_t *fixed;
    sixel_ycbcr_def_config_t config = {0};
    sixel_ycbcr_frame_view_t view = {0};
    sixel_color_def_t *definition;
    sixel_ycbcr_def_t *yuv;
    sixel_ycbcr_rgb8_t *converter;
    sixel_frame_t *source;
    sixel_frame_t *target;
    unsigned char *shared;
    size_t i;
    int ok;

    ok = 0;
    fixed = NULL;
    definition = NULL;
    yuv = NULL;
    converter = NULL;
    source = NULL;
    target = NULL;
    for (i = 0; i < sizeof(y); ++i) y[i] = (unsigned char)(16 + i * 7 % 220);
    for (i = 0; i < sizeof(uv); ++i) uv[i] = (unsigned char)(60 + i * 5 % 130);
    if (sixel_frame_new(&target, NULL) != SIXEL_OK ||
            sixel_frame_alloc(target, DW, DH, SIXEL_PIXELFORMAT_RGB888)
            != SIXEL_OK) goto end;
    shared = sixel_frame_get_pixels(target);
    memset(shared, 0, sizeof(plain));
    fixed = sixel_ycbcr_rgb8_fixed_new(SIXEL_YCBCR_GPU_METAL);
    if (fixed == NULL ||
            sixel_ycbcr_rgb8_fixed_write_frame(fixed, planes, strides,
                0.2126f, 0.0722f, 0, target) != SIXEL_BAD_ARGUMENT ||
            sixel_ycbcr_rgb8_fixed_prepare(fixed, W, H, DW, DH,
                NULL) != 0 ||
            sixel_ycbcr_rgb8_fixed_run(fixed, planes, strides, 0.2126f,
                0.0722f, 0, plain) != 0 ||
            sixel_ycbcr_rgb8_fixed_write_frame(fixed, planes, strides,
                0.2126f, 0.0722f, 0, target) != SIXEL_OK ||
            memcmp(plain, shared, sizeof(plain)) != 0) {
        fprintf(stderr, "fixed scaler output differs\n");
        goto end;
    }
    definition = sixel_color_def_new_named("srgb");
    config.struct_size = sizeof(config);
    config.encoding = SIXEL_YCBCR_ENCODING_BT709;
    config.range = SIXEL_YCBCR_RANGE_LIMITED;
    config.chroma_x_half = config.chroma_y_half = 1;
    config.rgb = definition;
    view.struct_size = sizeof(view);
    view.pixelformat = SIXEL_PIXELFORMAT_NV12;
    view.plane_count = 2;
    view.width = W;
    view.height = H;
    view.planes[0].base = y;
    view.planes[0].buffer_bytes = sizeof(y);
    view.planes[0].stride_bytes = W;
    view.planes[1].base = uv;
    view.planes[1].buffer_bytes = sizeof(uv);
    view.planes[1].stride_bytes = W;
    memset(shared, 0, sizeof(plain));
    if (definition == NULL ||
            (view.definition = yuv = sixel_ycbcr_def_new(&config)) == NULL ||
            sixel_frame_new(&source, NULL) != SIXEL_OK ||
            sixel_frame_init_ycbcr_borrowed(source, &view) != SIXEL_OK ||
            sixel_ycbcr_rgb8_new_gpu(&converter, source, DW, DH,
                SIXEL_YCBCR_GPU_METAL, SIXEL_YCBCR_GPU_SIGNAL,
                NULL) != SIXEL_OK ||
            sixel_ycbcr_rgb8_run(converter, source, plain, sizeof(plain),
                DW * 3, NULL, NULL) != SIXEL_OK ||
            sixel_ycbcr_rgb8_write_frame(converter, source, target, NULL,
                NULL) != SIXEL_OK ||
            memcmp(plain, shared, sizeof(plain)) != 0) {
        fprintf(stderr, "converter output differs\n");
        goto end;
    }
    ok = 1;
end:
    sixel_ycbcr_rgb8_free(converter);
    if (source != NULL) sixel_frame_unref(source);
    sixel_ycbcr_def_free(yuv);
    sixel_color_def_free(definition);
    sixel_ycbcr_rgb8_fixed_free(fixed);
    if (target != NULL) sixel_frame_unref(target);
    return ok;
}

static int
shared_lookup(void)
{
    sixel_frame_t *owner;
    sixel_frame_t *borrower;
    unsigned char *pixels;
    int ok;

    ok = 0;
    owner = NULL;
    borrower = NULL;
    if (sixel_frame_new(&owner, NULL) != SIXEL_OK ||
            sixel_frame_new(&borrower, NULL) != SIXEL_OK ||
            sixel_frame_alloc(owner, 32, 16, SIXEL_PIXELFORMAT_RGB888)
            != SIXEL_OK) goto end;
    pixels = sixel_frame_get_pixels(owner);
    if (sixel_frame_init_borrowed(borrower, pixels, 20, 10,
            SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK) goto end;
    ok = SHARED_INPUT(owner, pixels) != NULL &&
        SHARED_INPUT(owner, pixels + 3) == NULL &&
        SHARED_INPUT(borrower, pixels) == NULL &&
        sixel_frame_set_pixel_owner(borrower, owner) == SIXEL_OK &&
        SHARED_INPUT(borrower, pixels) == SHARED_INPUT(owner, pixels) &&
        /* Passes that write in place must not see application storage. */
        sixel_frame_metal_pixels(owner, pixels) == NULL &&
        sixel_frame_metal_pixels(borrower, pixels) == NULL;
    /* Conversion gives the borrower its own pixels and drops the lender. */
    ok = ok && sixel_frame_set_pixelformat(borrower,
            SIXEL_PIXELFORMAT_BGR888) == SIXEL_OK &&
        SHARED_INPUT(borrower, sixel_frame_get_pixels(borrower)) == NULL &&
        SHARED_INPUT(owner, pixels) != NULL;
end:
    if (borrower != NULL) sixel_frame_unref(borrower);
    if (owner != NULL) sixel_frame_unref(owner);
    if (!ok) fprintf(stderr, "shared storage lookup failed\n");
    return ok;
}
#endif

/* Every host: the rules of allocation and of lending pixels. */
static int
shared_ownership(void)
{
    static unsigned char other[32 * 16 * 3];
    float *samples;
    sixel_frame_t *owner;
    sixel_frame_t *borrower;
    unsigned char *pixels;
    int ok;

    ok = 0;
    owner = NULL;
    borrower = NULL;
    if (sixel_frame_new(&owner, NULL) != SIXEL_OK ||
            sixel_frame_new(&borrower, NULL) != SIXEL_OK ||
            sixel_frame_alloc(owner, 32, 16, SIXEL_PIXELFORMAT_RGB888)
            != SIXEL_OK) goto end;
    pixels = sixel_frame_get_pixels(owner);
    memset(pixels, 0xa5, 32u * 16u * 3u);
    /* A refused request keeps the pixels and the size. */
    if (sixel_frame_alloc(NULL, 1, 1, SIXEL_PIXELFORMAT_RGB888) == SIXEL_OK ||
            sixel_frame_alloc(owner, 0, 1, SIXEL_PIXELFORMAT_RGB888)
            == SIXEL_OK ||
            sixel_frame_alloc(owner, 8, 8, SIXEL_PIXELFORMAT_PAL8)
            != SIXEL_BAD_ARGUMENT ||
            sixel_frame_get_pixels(owner) != pixels ||
            sixel_frame_get_width(owner) != 32) goto end;
    /* The borrower must start at the owner's pixels and fit in them. */
    if (sixel_frame_set_pixel_owner(borrower, owner) != SIXEL_BAD_ARGUMENT ||
            sixel_frame_init_borrowed(borrower, other, 32, 16,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK ||
            sixel_frame_set_pixel_owner(borrower, owner)
            != SIXEL_BAD_ARGUMENT ||
            sixel_frame_init_borrowed(borrower, pixels, 32, 17,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK ||
            sixel_frame_set_pixel_owner(borrower, owner)
            != SIXEL_BAD_ARGUMENT ||
            sixel_frame_init_borrowed(borrower, pixels, 20, 10,
                SIXEL_PIXELFORMAT_RGB888, NULL, -1) != SIXEL_OK ||
            sixel_frame_set_pixel_owner(borrower, borrower)
            != SIXEL_BAD_ARGUMENT ||
            sixel_frame_set_pixel_owner(borrower, owner) != SIXEL_OK) {
        goto end;
    }
    /* The last borrower releases the storage after the application did. */
    sixel_frame_unref(owner);
    owner = NULL;
    if (sixel_frame_get_pixels(borrower)[20 * 10 * 3 - 1] != 0xa5) goto end;
    if (sixel_frame_alloc(borrower, 5, 3, SIXEL_PIXELFORMAT_RGBFLOAT32)
            != SIXEL_OK) goto end;
    samples = (float *)(void *)sixel_frame_get_pixels(borrower);
    samples[5 * 3 * 3 - 1] = 1.5f;
    ok = sixel_frame_get_pixelformat(borrower) ==
        SIXEL_PIXELFORMAT_RGBFLOAT32;
end:
    if (borrower != NULL) sixel_frame_unref(borrower);
    if (owner != NULL) sixel_frame_unref(owner);
    if (!ok) fprintf(stderr, "pixel ownership rules failed\n");
    return ok;
}

int
test_frame_allocated(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (!shared_ownership() || !shared_playback("off", "fs") ||
            !shared_playback("auto", "lso2")) return 1;
#if defined(HAVE_METAL)
    if (sixel_gpu_palette_metal_rgbf32_is_available() &&
            (!shared_lookup() || !shared_scalers() ||
             !shared_playback("force", "lso2") ||
             !shared_playback("force", "fs") ||
             !shared_playback("force", "bluenoise") ||
             !shared_playback("force", "none"))) return 1;
#endif
    return 0;
}
