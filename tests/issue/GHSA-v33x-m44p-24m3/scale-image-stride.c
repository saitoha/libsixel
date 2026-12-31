/*
 * Regression test for GHSA-v33x-m44p-24m3.
 *
 * sixel_helper_scale_image() computes its stride from the source pixelformat,
 * converts the pixels to RGB888, and then walks the converted (3-byte) buffer
 * using the source depth.  For a 32-bit source format the stride is 4, so the
 * scalers read past the RGB888 buffer the function allocated and write past the
 * caller's destination buffer.
 *
 * The fix re-derives the stride from the converted format.  This test scales a
 * 4x4 RGBA8888 image into an RGB888-sized destination; under AddressSanitizer
 * the stale 4-byte stride overruns either buffer.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

int
main(void)
{
    int const sw = 4, sh = 4, dw = 8, dh = 8;
    sixel_allocator_t *allocator = NULL;
    unsigned char *src = NULL;
    unsigned char *dst = NULL;
    SIXELSTATUS status;
    int ret = EXIT_FAILURE;

    if (SIXEL_FAILED(sixel_allocator_new(&allocator, malloc, calloc,
                                         realloc, free))) {
        return EXIT_FAILURE;
    }

    /* RGBA8888 source: 4 bytes per pixel */
    src = (unsigned char *)malloc((size_t)sw * sh * 4);
    /* destination sized for the RGB888 result the scaler must produce */
    dst = (unsigned char *)malloc((size_t)dw * dh * 3);
    if (src == NULL || dst == NULL) {
        goto end;
    }
    memset(src, 0x40, (size_t)sw * sh * 4);

    status = sixel_helper_scale_image(dst, src, sw, sh,
                                      SIXEL_PIXELFORMAT_RGBA8888,
                                      dw, dh, SIXEL_RES_NEAREST, allocator);
    if (SIXEL_FAILED(status)) {
        fprintf(stderr, "GHSA-v33x: sixel_helper_scale_image failed "
                "(status=%08x)\n", (unsigned int)status);
        goto end;
    }

    ret = EXIT_SUCCESS;

end:
    free(src);
    free(dst);
    sixel_allocator_unref(allocator);
    return ret;
}
