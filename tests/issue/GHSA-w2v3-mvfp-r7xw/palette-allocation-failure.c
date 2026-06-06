/*
 * Regression test for palette allocation failure handling.
 *
 * sixel_quant_make_palette() must check the final palette allocation before
 * copying quantized colors into it.  This test uses a two-color RGB input so
 * that the final palette allocation is exactly six bytes, then makes only that
 * request fail through a custom allocator.  The public dither initialization
 * path must report SIXEL_BAD_ALLOCATION instead of dereferencing NULL.
 */

#include "config.h"

#include <stdlib.h>

#include <sixel.h>

enum {
    PALETTE_BYTES = 2 * 3
};

static int fail_palette_allocation;
static int palette_failure_seen;

static void *
watched_malloc(size_t size)
{
    void *ptr;

    ptr = NULL;
    if (fail_palette_allocation && size == PALETTE_BYTES) {
        palette_failure_seen = 1;
        goto end;
    }

    ptr = malloc(size);

end:
    return ptr;
}

int
main(void)
{
    static unsigned char pixels[] = {
        0x00, 0x00, 0x00,
        0xff, 0xff, 0xff
    };
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    dither = NULL;
    nret = EXIT_FAILURE;

    status = sixel_allocator_new(&allocator, watched_malloc, NULL, NULL, free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_dither_new(&dither, 2, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    fail_palette_allocation = 1;
    status = sixel_dither_initialize(dither,
                                     pixels,
                                     2,
                                     1,
                                     SIXEL_PIXELFORMAT_RGB888,
                                     SIXEL_LARGE_NORM,
                                     SIXEL_REP_CENTER_BOX,
                                     SIXEL_QUALITY_HIGH);
    fail_palette_allocation = 0;

    if (!palette_failure_seen) {
        goto end;
    }
    if (status != SIXEL_BAD_ALLOCATION) {
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    fail_palette_allocation = 0;
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return nret;
}
