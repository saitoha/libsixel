/*
 * Regression test for node allocation failure handling.
 *
 * sixel_node_new() must check the allocated node pointer itself.  This test
 * drives the public encode path with a custom allocator that fails only the
 * node allocation after the dither and output objects have already been built.
 * The expected result is a clean SIXEL_BAD_ALLOCATION return, not a NULL
 * dereference in sixel_encode_body().
 */

#include "config.h"

#include <stdlib.h>

#include <sixel.h>
#include "output.h"

static int fail_node_allocation;
static int node_failure_seen;

static void *
watched_malloc(size_t size)
{
    void *ptr;

    ptr = NULL;
    if (fail_node_allocation && size == sizeof(sixel_node_t)) {
        node_failure_seen = 1;
        goto end;
    }

    ptr = malloc(size);

end:
    return ptr;
}

static int
discard_write(char *data, int size, void *priv)
{
    (void)data;
    (void)priv;

    return size;
}

int
main(void)
{
    static unsigned char const palette[] = {
        0x00, 0x00, 0x00,
        0xff, 0xff, 0xff
    };
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_output_t *output;
    SIXELSTATUS status;
    unsigned char pixels[1];
    int nret;

    allocator = NULL;
    dither = NULL;
    output = NULL;
    pixels[0] = 1;
    nret = EXIT_FAILURE;

    status = sixel_allocator_new(&allocator, watched_malloc, NULL, NULL, free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_dither_new(&dither, 2, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_PAL8);
    sixel_dither_set_palette(dither, (unsigned char *)palette);

    status = sixel_output_new(&output, discard_write, NULL, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    fail_node_allocation = 1;
    status = sixel_encode(pixels, 1, 1, 1, dither, output);
    fail_node_allocation = 0;

    if (!node_failure_seen) {
        goto end;
    }
    if (status != SIXEL_BAD_ALLOCATION) {
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    fail_node_allocation = 0;
    sixel_output_unref(output);
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return nret;
}
