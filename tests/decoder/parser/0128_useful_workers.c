/* SPDX-License-Identifier: MIT */
/*
 * A small image does not wake the whole thread budget.  The bound grows with
 * the body and the raster, never drops below the minimum crew, and leaves a
 * smaller budget alone.  Budgets on both sides of it decode to the pixels of
 * the serial parser.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

#include "src/decoder.h"
#include "src/decoder-parallel.h"

#define USEFUL_WIDTH 64
#define USEFUL_BANDS 80

static size_t
useful_build(char *out, size_t capacity)
{
    size_t used;
    int band;
    int n;

    n = snprintf(out, capacity, "\033Pq\"1;1;%d;%d#1;2;100;0;0#2;2;0;0;100",
                 USEFUL_WIDTH, USEFUL_BANDS * 6);
    if (n < 0 || (size_t)n >= capacity) {
        return 0u;
    }
    used = (size_t)n;
    for (band = 0; band < USEFUL_BANDS; ++band) {
        n = snprintf(out + used, capacity - used, "#1!%dF$#2!%dw-",
                     USEFUL_WIDTH - band % 7, 9 + band % 40);
        if (n < 0 || (size_t)n >= capacity - used) {
            return 0u;
        }
        used += (size_t)n;
    }
    if (used + 2u > capacity) {
        return 0u;
    }
    out[used++] = '\033';
    out[used++] = '\\';
    return used;
}

/* Decode twice through one object, then report the threads it kept. */
static unsigned char *
useful_decode(char const *stream, size_t size, char const *policy, int *kept)
{
    sixel_decoder_t *decoder;
    sixel_decode_options_t options;
    sixel_decode_result_t result;
    unsigned char *pixels;
    int round;

    decoder = NULL;
    pixels = NULL;
    if (SIXEL_FAILED(sixel_decoder_new(&decoder, NULL)) ||
            SIXEL_FAILED(sixel_decoder_setopt(decoder,
                SIXEL_OPTFLAG_THREADING_POLICY, policy))) {
        goto end;
    }
    for (round = 0; round < 2; ++round) {
        free(pixels);
        pixels = NULL;
        memset(&options, 0, sizeof(options));
        memset(&result, 0, sizeof(result));
        options.preferred_pixelformat = SIXEL_PIXELFORMAT_RGBA8888;
        if (SIXEL_FAILED(sixel_decoder_decode_mapped(decoder,
                (unsigned char const *)stream, size, &options, NULL,
                &result))) {
            goto end;
        }
        pixels = result.pixels;
        if (result.stride != USEFUL_WIDTH * 4 ||
                result.height != USEFUL_BANDS * 6) {
            free(pixels);
            pixels = NULL;
            goto end;
        }
    }
    *kept = sixel_decoder_resident_threads(decoder->resident);
end:
    if (decoder != NULL) {
        sixel_decoder_unref(decoder);
    }
    return pixels;
}

static int
useful_bound(void)
{
    int const crew = SIXEL_DECODER_PARALLEL_MIN_CREW;
    int const body = (int)SIXEL_DECODER_PARALLEL_BODY_SHARE;
    int workers;

    if (sixel_decoder_parallel_useful_workers(1, 1, 1) != crew ||
            sixel_decoder_parallel_useful_workers(-1, 64, 64) != crew ||
            sixel_decoder_parallel_useful_workers(1, 0, 64) != crew) {
        return 0;
    }
    workers = sixel_decoder_parallel_useful_workers(16 * body, 64, 64);
    if (workers != 17) {
        return 0;
    }
    /* A large raster has gather work even when its body is tiny. */
    if (sixel_decoder_parallel_useful_workers(1, 3840, 2160) <=
            sixel_decoder_parallel_useful_workers(1, 1920, 1080)) {
        return 0;
    }
    workers = sixel_decoder_parallel_useful_workers(INT_MAX, INT_MAX, INT_MAX);
    return workers > 17;
}

int
test_decoder_useful_workers(int argc, char **argv)
{
    static char stream[65536];
    unsigned char *serial;
    unsigned char *narrow;
    unsigned char *wide;
    size_t size;
    size_t bytes;
    int kept;
    int ok;

    (void)argc;
    (void)argv;
    ok = 0;
    kept = 0;
    serial = narrow = wide = NULL;
    bytes = (size_t)USEFUL_WIDTH * 4u * USEFUL_BANDS * 6u;
    if (!useful_bound()) {
        fprintf(stderr, "the worker bound is wrong\n");
        goto end;
    }
    size = useful_build(stream, sizeof(stream));
    if (size == 0u) {
        goto end;
    }
    serial = useful_decode(stream, size, "greedy:B1", &kept);
    if (serial == NULL || kept != 0) {
        fprintf(stderr, "serial decode kept %d threads\n", kept);
        goto end;
    }
    narrow = useful_decode(stream, size, "greedy:B2", &kept);
    if (narrow == NULL || kept != 2) {
        fprintf(stderr, "a budget of 2 used %d workers\n", kept);
        goto end;
    }
    wide = useful_decode(stream, size, "greedy:B16", &kept);
    if (wide == NULL || kept != SIXEL_DECODER_PARALLEL_MIN_CREW) {
        fprintf(stderr, "a budget of 16 used %d workers\n", kept);
        goto end;
    }
    ok = memcmp(serial, narrow, bytes) == 0 &&
         memcmp(serial, wide, bytes) == 0;
    if (!ok) {
        fprintf(stderr, "pixels depend on the thread budget\n");
    }
end:
    free(serial);
    free(narrow);
    free(wide);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
