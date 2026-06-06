/*
 * Regression test for GHSA-mfw2-w5fw-rpwh.
 *
 * The non-writer variants all used signed int products for image dimensions
 * before converting the result to size_t.  The dimensions below are small
 * enough to pass per-axis limits, but their true product is 4295032832 while
 * the vulnerable 32-bit product wraps to 65536.  The allocator watcher catches
 * wrapped requests before any path can continue with an undersized buffer.
 * The PNG writer variant is tracked separately as GHSA-hrj6-5f67-rrwj.
 */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>
#include "../../../src/dither.h"

enum {
    OVERFLOW_WIDTH = 65536,
    OVERFLOW_HEIGHT = 65537,
    WRAPPED_PIXELS = 65536,
    WRAPPED_RGB_BYTES = WRAPPED_PIXELS * 3
};

static int reject_watched_allocation;
static int wrapped_allocation_seen;
static int watch_allocation;
static size_t watched_size;

static void
watch_allocation_size(size_t size, int reject)
{
    watched_size = size;
    wrapped_allocation_seen = 0;
    reject_watched_allocation = reject;
    watch_allocation = 1;
}

static void
clear_allocation_watch(void)
{
    watch_allocation = 0;
    reject_watched_allocation = 0;
    watched_size = 0;
}

static int
assert_no_wrapped_allocation(char const *name)
{
    int nret;

    nret = 1;
    if (wrapped_allocation_seen) {
        fprintf(stderr, "%s requested wrapped allocation size\n", name);
        nret = 0;
    }

    clear_allocation_watch();
    return nret;
}

static void *
watched_malloc(size_t size)
{
    void *ptr;

    ptr = NULL;
    if (watch_allocation && size == watched_size) {
        wrapped_allocation_seen = 1;
        if (reject_watched_allocation) {
            goto end;
        }
    }

    ptr = malloc(size);

end:
    return ptr;
}

static SIXELSTATUS
discard_frame(sixel_frame_t *frame, void *context)
{
    (void)frame;
    (void)context;

    return SIXEL_OK;
}

#if HAVE_LIBPNG
static int
write_huge_png(char const *path)
{
    static unsigned char const png[] = {
        0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a,
        0x00, 0x00, 0x00, 0x0d, 'I', 'H', 'D', 'R',
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01,
        0x08, 0x02, 0x00, 0x00, 0x00, 0x28, 0xba, 0x74,
        0x11, 0x00, 0x00, 0x00, 0x00, 'I', 'E', 'N', 'D',
        0xae, 0x42, 0x60, 0x82
    };
    FILE *fp;
    int nret;

    fp = NULL;
    nret = 0;

    fp = fopen(path, "wb");
    if (fp == NULL) {
        goto end;
    }
    if (fwrite(png, 1, sizeof(png), fp) != sizeof(png)) {
        goto end;
    }
    if (fclose(fp) != 0) {
        fp = NULL;
        goto end;
    }
    fp = NULL;

    nret = 1;

end:
    if (fp != NULL) {
        fclose(fp);
    }
    return nret;
}

static int
test_png_loader_dimensions(void)
{
    char const *path = "ghsa-mfw2-w5fw-rpwh-loader.png";
    sixel_allocator_t *allocator;
    unsigned char bgcolor[3];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    bgcolor[0] = 0;
    bgcolor[1] = 0;
    bgcolor[2] = 0;
    nret = 0;

    if (!write_huge_png(path)) {
        fprintf(stderr, "failed to create PNG loader fixture\n");
        goto end;
    }

    status = sixel_allocator_new(&allocator, watched_malloc, NULL, NULL, free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    watch_allocation_size(WRAPPED_RGB_BYTES, 1);
# if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wdeprecated-declarations"
# endif
    status = sixel_helper_load_image_file(path, 1, 0, 256, bgcolor,
                                          SIXEL_LOOP_AUTO, discard_frame,
                                          0, NULL, NULL, allocator);
# if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic pop
# endif
    if (!SIXEL_FAILED(status)) {
        fprintf(stderr, "PNG loader accepted overflowing dimensions\n");
        goto end;
    }
    if (!assert_no_wrapped_allocation("PNG loader")) {
        goto end;
    }

    nret = 1;

end:
    clear_allocation_watch();
    sixel_allocator_unref(allocator);
    remove(path);
    return nret;
}
#endif

static int
test_frame_clip_dimensions(void)
{
    sixel_allocator_t *allocator;
    sixel_frame_t *frame;
    unsigned char *pixels;
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    frame = NULL;
    pixels = NULL;
    nret = 0;

    status = sixel_allocator_new(&allocator, watched_malloc, NULL, NULL, free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_frame_new(&frame, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    pixels = (unsigned char *)malloc(1);
    if (pixels == NULL) {
        goto end;
    }
    pixels[0] = 0;

    status = sixel_frame_init(frame,
                              pixels,
                              OVERFLOW_WIDTH,
                              OVERFLOW_HEIGHT,
                              SIXEL_PIXELFORMAT_PAL1,
                              NULL,
                              0);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    pixels = NULL;

    watch_allocation_size(WRAPPED_PIXELS, 1);
    status = sixel_frame_clip(frame, 0, 0, 1, 1);
    if (!SIXEL_FAILED(status)) {
        fprintf(stderr, "frame clip accepted overflowing dimensions\n");
        goto end;
    }
    if (!assert_no_wrapped_allocation("frame clip")) {
        goto end;
    }

    nret = 1;

end:
    clear_allocation_watch();
    free(pixels);
    sixel_frame_unref(frame);
    sixel_allocator_unref(allocator);
    return nret;
}

static int
test_pixelformat_dimensions(void)
{
    unsigned char *dst;
    unsigned char *src;
    SIXELSTATUS status;
    int pixelformat;
    int nret;

    dst = NULL;
    src = NULL;
    pixelformat = SIXEL_PIXELFORMAT_RGB888;
    nret = 0;

    dst = (unsigned char *)malloc(WRAPPED_PIXELS);
    src = (unsigned char *)malloc(WRAPPED_PIXELS);
    if (dst == NULL || src == NULL) {
        goto end;
    }
    memset(src, 0, WRAPPED_PIXELS);

    status = sixel_helper_normalize_pixelformat(dst,
                                                &pixelformat,
                                                src,
                                                SIXEL_PIXELFORMAT_PAL8,
                                                OVERFLOW_WIDTH,
                                                OVERFLOW_HEIGHT);
    if (!SIXEL_FAILED(status)) {
        fprintf(stderr, "pixelformat helper accepted overflowing dimensions\n");
        goto end;
    }

    nret = 1;

end:
    free(dst);
    free(src);
    return nret;
}

static int
test_dither_apply_dimensions(void)
{
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_index_t *indexed;
    unsigned char pixels[3];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    dither = NULL;
    indexed = NULL;
    pixels[0] = 0;
    pixels[1] = 0;
    pixels[2] = 0;
    nret = 0;

    status = sixel_allocator_new(&allocator, watched_malloc, NULL, NULL, free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_dither_new(&dither, 2, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    watch_allocation_size(WRAPPED_PIXELS, 1);
    indexed = sixel_dither_apply_palette(dither,
                                         pixels,
                                         OVERFLOW_WIDTH,
                                         OVERFLOW_HEIGHT);
    if (indexed != NULL) {
        fprintf(stderr, "dither apply accepted overflowing dimensions\n");
        goto end;
    }
    if (!assert_no_wrapped_allocation("dither apply")) {
        goto end;
    }

    nret = 1;

end:
    clear_allocation_watch();
    sixel_allocator_free(allocator, indexed);
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return nret;
}

int
main(void)
{
    int nret;

    nret = EXIT_FAILURE;

#if HAVE_LIBPNG
    if (!test_png_loader_dimensions()) {
        goto end;
    }
#endif
    if (!test_frame_clip_dimensions()) {
        goto end;
    }
    if (!test_pixelformat_dimensions()) {
        goto end;
    }
    if (!test_dither_apply_dimensions()) {
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    return nret;
}
