/*
 * Regression test for GHSA-hrj6-5f67-rrwj.
 *
 * The PNG writer used signed int products for image dimensions before
 * converting the result to size_t.  The dimensions below are small enough to
 * pass per-axis limits, but their true product is 4295032832 while the
 * vulnerable 32-bit product wraps to 65536.  The allocator watcher catches the
 * wrapped RGB allocation request before the writer can continue with an
 * undersized buffer.
 */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>

#include <sixel.h>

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

int
main(void)
{
    char const *path = "ghsa-hrj6-5f67-rrwj-writer.png";
    sixel_allocator_t *allocator;
    unsigned char palette[3];
    unsigned char pixels[1];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    palette[0] = 0;
    palette[1] = 0;
    palette[2] = 0;
    pixels[0] = 0;
    nret = EXIT_FAILURE;

    status = sixel_allocator_new(&allocator, watched_malloc, NULL, NULL, free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    watch_allocation_size(WRAPPED_RGB_BYTES, 1);
    status = sixel_helper_write_image_file(pixels,
                                           OVERFLOW_WIDTH,
                                           OVERFLOW_HEIGHT,
                                           palette,
                                           SIXEL_PIXELFORMAT_PAL8,
                                           path,
                                           SIXEL_FORMAT_PNG,
                                           allocator);
    if (!SIXEL_FAILED(status)) {
        fprintf(stderr, "PNG writer accepted overflowing dimensions\n");
        goto end;
    }
    if (!assert_no_wrapped_allocation("PNG writer")) {
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    clear_allocation_watch();
    sixel_allocator_unref(allocator);
    remove(path);
    return nret;
}
