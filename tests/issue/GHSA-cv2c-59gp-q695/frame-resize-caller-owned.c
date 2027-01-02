/*
 * Regression test for GHSA-cv2c-59gp-q695.
 *
 * sixel_frame_init_borrowed() keeps caller-owned pixels.  Resizing a non-RGB
 * frame normalizes and replaces frame->pixels, but the replacement must not
 * free the caller buffer.
 */

#include "config.h"

#include <stdlib.h>

#include <sixel.h>

static void *caller_pixels;
static int caller_free_seen;

static void *
watched_malloc(size_t size)
{
    return malloc(size);
}

static void *
watched_calloc(size_t count, size_t size)
{
    return calloc(count, size);
}

static void *
watched_realloc(void *ptr, size_t size)
{
    return realloc(ptr, size);
}

static void
watched_free(void *ptr)
{
    if (ptr == caller_pixels) {
        caller_free_seen = 1;
        return;
    }

    free(ptr);
}

int
main(void)
{
    sixel_allocator_t *allocator;
    sixel_frame_t *frame;
    unsigned char *pixels;
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    frame = NULL;
    pixels = NULL;
    nret = EXIT_FAILURE;

    pixels = (unsigned char *)malloc(4);
    if (pixels == NULL) {
        goto end;
    }
    caller_pixels = pixels;
    pixels[0] = 0x00;
    pixels[1] = 0x40;
    pixels[2] = 0x80;
    pixels[3] = 0xff;

    status = sixel_allocator_new(&allocator,
                                 watched_malloc,
                                 watched_calloc,
                                 watched_realloc,
                                 watched_free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_frame_new(&frame, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_frame_init_borrowed(frame, pixels, 2, 2,
                                       SIXEL_PIXELFORMAT_G8, NULL, 0);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_frame_resize(frame, 1, 1, SIXEL_RES_NEAREST);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (caller_free_seen) {
        goto end;
    }

    pixels[0] = 0x7f;
    nret = EXIT_SUCCESS;

end:
    sixel_frame_unref(frame);
    sixel_allocator_unref(allocator);
    free(pixels);
    return nret;
}
