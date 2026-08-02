/*
 * Regression test for issue #226 and nearby allocator-owned dither buffers.
 *
 * These paths allocate replaceable or temporary buffers through a custom
 * allocator.  They must release those buffers through the same allocator,
 * because the returned pointer is not guaranteed to be a libc malloc pointer.
 */

#include "config.h"

#include <limits.h>
#include <stdlib.h>

#include <sixel.h>

#include "dither.h"

enum {
    SHIFTED_ALLOC_PAD = 16
};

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
    free(unshift_pointer(ptr));
}

static int
new_shifted_allocator(sixel_allocator_t **allocator)
{
    SIXELSTATUS status;

    status = sixel_allocator_new(allocator,
                                 shifted_malloc,
                                 shifted_calloc,
                                 shifted_realloc,
                                 shifted_free);
    return SIXEL_SUCCEEDED(status);
}

static int
test_decoder_setopt_allocator_free(void)
{
    sixel_allocator_t *allocator;
    sixel_decoder_t *decoder;
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    decoder = NULL;
    nret = 0;

    if (!new_shifted_allocator(&allocator)) {
        goto end;
    }
    status = sixel_decoder_new(&decoder, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_decoder_setopt(decoder, SIXEL_OPTFLAG_INPUT, "input.six");
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_decoder_setopt(decoder, SIXEL_OPTFLAG_OUTPUT, "out.png");
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    nret = 1;

end:
    sixel_decoder_unref(decoder);
    sixel_allocator_unref(allocator);
    return nret;
}

static int
test_dither_initialize_allocator_free(void)
{
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    unsigned char pixels[1];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    dither = NULL;
    pixels[0] = 0x80;
    nret = 0;

    if (!new_shifted_allocator(&allocator)) {
        goto end;
    }
    status = sixel_dither_new(&dither, 2, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_dither_initialize(dither,
                                     pixels,
                                     1,
                                     1,
                                     SIXEL_PIXELFORMAT_G8,
                                     SIXEL_LARGE_NORM,
                                     SIXEL_REP_CENTER_BOX,
                                     SIXEL_QUALITY_LOW);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    nret = 1;

end:
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return nret;
}

static int
test_dither_apply_normalized_allocator_free(void)
{
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_index_t *indexed;
    unsigned char palette[6];
    unsigned char pixels[1];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    dither = NULL;
    indexed = NULL;
    palette[0] = 0x00;
    palette[1] = 0x00;
    palette[2] = 0x00;
    palette[3] = 0xff;
    palette[4] = 0xff;
    palette[5] = 0xff;
    pixels[0] = 0x80;
    nret = 0;

    if (!new_shifted_allocator(&allocator)) {
        goto end;
    }
    status = sixel_dither_new(&dither, 2, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_dither_set_palette(dither, palette);
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_G8);

    indexed = sixel_dither_apply_palette(dither, pixels, 1, 1);
    if (indexed == NULL) {
        goto end;
    }

    nret = 1;

end:
    if (allocator != NULL && indexed != NULL) {
        sixel_allocator_free(allocator, indexed);
    }
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return nret;
}

static int
test_dither_apply_failure_allocator_free(void)
{
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_index_t *indexed;
    unsigned char palette[6];
    unsigned char pixels[3];
    SIXELSTATUS status;
    int nret;

    allocator = NULL;
    dither = NULL;
    indexed = NULL;
    palette[0] = 0x00;
    palette[1] = 0x00;
    palette[2] = 0x00;
    palette[3] = 0x01;
    palette[4] = 0x02;
    palette[5] = 0x03;
    pixels[0] = 0x00;
    pixels[1] = 0x00;
    pixels[2] = 0x00;
    nret = 0;

    if (!new_shifted_allocator(&allocator)) {
        goto end;
    }
    status = sixel_dither_new(&dither, 2, allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_dither_set_palette(dither, palette);
    sixel_dither_set_complexion_score(dither, INT_MAX);

    indexed = sixel_dither_apply_palette(dither, pixels, 1, 1);
    if (indexed != NULL) {
        goto end;
    }

    nret = 1;

end:
    if (allocator != NULL && indexed != NULL) {
        sixel_allocator_free(allocator, indexed);
    }
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return nret;
}

int
main(void)
{
    int nret;

    nret = EXIT_FAILURE;
    if (!test_decoder_setopt_allocator_free()) {
        goto end;
    }
    if (!test_dither_initialize_allocator_free()) {
        goto end;
    }
    if (!test_dither_apply_normalized_allocator_free()) {
        goto end;
    }
    if (!test_dither_apply_failure_allocator_free()) {
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    return nret;
}
