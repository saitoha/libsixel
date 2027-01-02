/*
 * Regression test for release-1.8.7-r3 frame clipping hardening.
 *
 * Low-bpp and paletted frames are normalized before clipping.  If that
 * temporary allocation fails, clipping must stop before passing a NULL
 * destination buffer to the normalizer.
 */

#include "config.h"

#include <stdlib.h>

#include <sixel.h>

static int fail_next_malloc;

static void *
watched_malloc(size_t size)
{
    void *ptr;

    ptr = NULL;
    if (fail_next_malloc) {
        fail_next_malloc = 0;
        goto end;
    }

    ptr = malloc(size);

end:
    return ptr;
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
    free(ptr);
}

int
main(void)
{
    sixel_allocator_t *allocator;
    sixel_frame_t *frame;
    unsigned char pixels[1];
    unsigned char palette[6];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    frame = NULL;
    pixels[0] = 0;
    palette[0] = 0x00;
    palette[1] = 0x00;
    palette[2] = 0x00;
    palette[3] = 0xff;
    palette[4] = 0xff;
    palette[5] = 0xff;
    nret = EXIT_FAILURE;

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
    status = sixel_frame_init_borrowed(frame, pixels, 1, 1,
                                       SIXEL_PIXELFORMAT_PAL1, palette, 2);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    fail_next_malloc = 1;
    status = sixel_frame_clip(frame, 0, 0, 1, 1);
    if (status != SIXEL_BAD_ALLOCATION) {
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    sixel_frame_unref(frame);
    sixel_allocator_unref(allocator);
    return nret;
}
