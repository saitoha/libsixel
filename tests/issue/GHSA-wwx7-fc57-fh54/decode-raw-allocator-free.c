/*
 * Regression test for GHSA-wwx7-fc57-fh54.
 *
 * sixel_decode_raw() allocates image.data through the caller-supplied
 * allocator before parsing the input.  The malformed DCS below reaches the
 * shared error path after that allocation, so the cleanup must call the
 * matching allocator free callback instead of libc free().
 */

#include "config.h"

#include <stdlib.h>

#include <sixel.h>

enum {
    SHIFTED_ALLOC_PAD = 16
};

static int free_count;

static void *
shift_pointer(void *base)
{
    return base != NULL ? (unsigned char *)base + SHIFTED_ALLOC_PAD: NULL;
}

static void *
unshift_pointer(void *ptr)
{
    return ptr != NULL ? (unsigned char *)ptr - SHIFTED_ALLOC_PAD: NULL;
}

static void *
shifted_malloc(size_t size)
{
    if (size > (size_t)-1 - SHIFTED_ALLOC_PAD) {
        return NULL;
    }

    return shift_pointer(malloc(size + SHIFTED_ALLOC_PAD));
}

static void *
shifted_calloc(size_t count, size_t size)
{
    if (count != 0 && size > ((size_t)-1 - SHIFTED_ALLOC_PAD) / count) {
        return NULL;
    }

    return shift_pointer(calloc(1, count * size + SHIFTED_ALLOC_PAD));
}

static void *
shifted_realloc(void *ptr, size_t size)
{
    if (size > (size_t)-1 - SHIFTED_ALLOC_PAD) {
        return NULL;
    }

    return shift_pointer(realloc(unshift_pointer(ptr),
                                 size + SHIFTED_ALLOC_PAD));
}

static void
shifted_free(void *ptr)
{
    if (ptr != NULL) {
        ++free_count;
    }

    free(unshift_pointer(ptr));
}

int
main(void)
{
    static unsigned char malformed_sixel[] = {
        0x1b, 'P', '1', '0', '0', '0', '0', '0', '0', '0', '0', '0', '0'
    };
    sixel_allocator_t *allocator;
    unsigned char *pixels;
    unsigned char *palette;
    SIXELSTATUS status;
    int width;
    int height;
    int ncolors;

    allocator = NULL;
    pixels = NULL;
    palette = NULL;
    width = 0;
    height = 0;
    ncolors = 0;

    status = sixel_allocator_new(&allocator,
                                 shifted_malloc,
                                 shifted_calloc,
                                 shifted_realloc,
                                 shifted_free);
    if (SIXEL_FAILED(status)) {
        return 2;
    }

    status = sixel_decode_raw(malformed_sixel,
                              (int)sizeof(malformed_sixel),
                              &pixels,
                              &width,
                              &height,
                              &palette,
                              &ncolors,
                              allocator);

    sixel_allocator_free(allocator, pixels);
    sixel_allocator_free(allocator, palette);
    sixel_allocator_unref(allocator);

    return SIXEL_FAILED(status) && free_count >= 2 ? 0: 1;
}
