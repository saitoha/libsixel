/*
 * Regression test for GHSA-3jhj-773x-r2p4
 * (duplicates GHSA-whvh-97m5-hhmr, GHSA-v3rp-xgmc-v4cp, GHSA-wgpc-43g8-7rc3).
 *
 * sixel_encode_highcolor() assumes dither->palette holds 255 entries, but the
 * public API lets a caller build a dither with ncolors < 255 and still select
 * SIXEL_QUALITY_HIGHCOLOR.  Encoding an image with >= ncolors distinct 15-bit
 * colors then writes palette entries (dither->palette + nextpal * 3) past the
 * ncolors * 3 byte palette that sits at the tail of the dither allocation.
 *
 * This test does not rely on a sanitizer: it places a canary immediately after
 * the dither block (the first allocation made by sixel_dither_new) and checks
 * that encoding never writes into it.  Before the fix the high-color encoder
 * runs and corrupts the canary; after the fix sixel_dither_set_quality_mode()
 * downgrades the mode, so the oversized high-color path is never entered.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

#define SMALL_NCOLORS 16
#define CANARY_LEN    32u
#define CANARY_BYTE   0xACu

static int capture_dither;
static unsigned char *dither_block;
static size_t dither_user_size;

static void *
watched_malloc(size_t size)
{
    unsigned char *p;

    if (capture_dither && dither_block == NULL) {
        /* the first allocation inside sixel_dither_new() is the dither block */
        p = (unsigned char *)malloc(size + (size_t)CANARY_LEN);
        if (p != NULL) {
            memset(p + size, CANARY_BYTE, (size_t)CANARY_LEN);
            dither_block = p;
            dither_user_size = size;
        }
        capture_dither = 0;
        return p;
    }
    return malloc(size);
}

static void *
watched_calloc(size_t nmemb, size_t size)
{
    return calloc(nmemb, size);
}

static void *
watched_realloc(void *ptr, size_t size)
{
    return realloc(ptr, size);
}

static void
watched_free(void *ptr)
{
    free(ptr);
}

static int
discard_write(char *data, int size, void *priv)
{
    (void)data;
    (void)priv;
    return size;
}

static int
canary_intact(void)
{
    size_t i;

    if (dither_block == NULL) {
        return 1;
    }
    for (i = 0; i < (size_t)CANARY_LEN; ++i) {
        if (dither_block[dither_user_size + i] != CANARY_BYTE) {
            return 0;
        }
    }
    return 1;
}

int
main(void)
{
    SIXELSTATUS status;
    sixel_allocator_t *allocator = NULL;
    sixel_dither_t *dither = NULL;
    sixel_output_t *output = NULL;
    unsigned char *pixels = NULL;
    int width = 64;
    int height = 1;
    int i;
    int nret = EXIT_FAILURE;

    /* 64 distinct 15-bit colors so the high-color encoder needs > 16 slots */
    pixels = (unsigned char *)malloc((size_t)width * (size_t)height * 3u);
    if (pixels == NULL) {
        goto end;
    }
    for (i = 0; i < width; ++i) {
        pixels[i * 3 + 0] = (unsigned char)(i * 4);   /* vary the 5 high bits */
        pixels[i * 3 + 1] = (unsigned char)(255 - i * 4);
        pixels[i * 3 + 2] = (unsigned char)(i * 4);
    }

    status = sixel_allocator_new(&allocator,
                                 watched_malloc,
                                 watched_calloc,
                                 watched_realloc,
                                 watched_free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    capture_dither = 1;
    status = sixel_dither_new(&dither, SMALL_NCOLORS, allocator);
    capture_dither = 0;
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    status = sixel_dither_initialize(dither, pixels, width, height,
                                     SIXEL_PIXELFORMAT_RGB888,
                                     SIXEL_LARGE_AUTO,
                                     SIXEL_REP_AUTO,
                                     SIXEL_QUALITY_HIGHCOLOR);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    status = sixel_output_new(&output, discard_write, NULL, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    (void)sixel_encode(pixels, width, height, 3, dither, output);

    if (!canary_intact()) {
        fprintf(stderr,
                "GHSA-3jhj: high-color encoding overwrote the %u-color dither "
                "palette; the small-palette guard is missing\n",
                (unsigned int)SMALL_NCOLORS);
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    sixel_output_unref(output);
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    free(pixels);
    return nret;
}
