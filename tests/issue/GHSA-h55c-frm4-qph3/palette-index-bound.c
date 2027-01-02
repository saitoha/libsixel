/*
 * Regression test for GHSA-h55c-frm4-qph3.
 *
 * Resizing a paletted frame used each pixel as a palette subscript without
 * comparing it with the number of colors, so memory after the palette became
 * part of the image.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

enum { SIDE = 8, SECRET = 0x5a };

/* Only ncolors entries are declared; the rest of the table is a secret. */
static int
resize_case(int pixelformat, int fill, int ncolors, int expected)
{
    unsigned char pixels[SIDE * SIDE];
    unsigned char palette[256 * 3];
    unsigned char const *result;
    sixel_frame_t *frame;
    SIXELSTATUS status;
    int ok;
    int i;

    memset(pixels, fill, sizeof(pixels));
    memset(palette, SECRET, sizeof(palette));
    memset(palette, 0x20, (size_t)ncolors * 3);

    frame = NULL;
    status = sixel_frame_new(&frame, NULL);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_frame_init_borrowed(frame, pixels, SIDE, SIDE,
                                           pixelformat, palette, ncolors);
    }
    if (SIXEL_FAILED(status)) {
        sixel_frame_unref(frame);
        return 0;
    }
    status = sixel_frame_resize(frame, SIDE / 2, SIDE / 2, SIXEL_RES_NEAREST);
    if (expected < 0) {
        /* The failed call leaves the frame as it was. */
        ok = status == SIXEL_BAD_INPUT &&
            sixel_frame_get_pixelformat(frame) == pixelformat &&
            sixel_frame_get_pixels(frame) == pixels;
    } else {
        ok = SIXEL_SUCCEEDED(status);
        result = sixel_frame_get_pixels(frame);
        for (i = 0; ok && i < SIDE / 2 * SIDE / 2 * 3; ++i) {
            ok = result[i] == expected;
        }
    }
    if (!ok) {
        fprintf(stderr, "format %#x, index bits %#x, %d colors: %#x\n",
                (unsigned int)pixelformat, (unsigned int)fill, ncolors,
                (unsigned int)status);
    }
    sixel_frame_unref(frame);
    return ok;
}

int
main(void)
{
    int ok;

    /* indexes inside the palette */
    ok = resize_case(SIXEL_PIXELFORMAT_PAL8, 3, 4, 0x20);
    ok = resize_case(SIXEL_PIXELFORMAT_PAL1, 0xff, 2, 0x20) && ok;
    ok = resize_case(SIXEL_PIXELFORMAT_PAL4, 0xff, 16, 0x20) && ok;
    /* indexes after its end */
    ok = resize_case(SIXEL_PIXELFORMAT_PAL8, 4, 4, -1) && ok;
    ok = resize_case(SIXEL_PIXELFORMAT_PAL8, 254, 4, -1) && ok;
    ok = resize_case(SIXEL_PIXELFORMAT_PAL4, 0xff, 4, -1) && ok;
    ok = resize_case(SIXEL_PIXELFORMAT_PAL2, 0xff, 2, -1) && ok;
    ok = resize_case(SIXEL_PIXELFORMAT_PAL1, 0xff, 1, -1) && ok;
    /* an unpainted pixel of a decoded image shows the background */
    ok = resize_case(SIXEL_PIXELFORMAT_PAL8, 255, 4, 253) && ok;
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
