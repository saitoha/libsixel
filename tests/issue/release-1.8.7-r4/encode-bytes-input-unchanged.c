/*
 * Regression test for 1.8.7-r3: sixel_encoder_encode_bytes() encoded the
 * buffers of its caller in place, so a crop option rewrote the input image.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

#define SIDE 16

#if defined(_WIN32) && !defined(__CYGWIN__)
# define NULL_DEVICE "NUL"
#else
# define NULL_DEVICE "/dev/null"
#endif

static int
test_input(int pixelformat, int depth, char const *bgcolor)
{
    unsigned char pixels[SIDE * SIDE * 4];
    unsigned char copy[SIDE * SIDE * 4];
    unsigned char palette[256 * 3];
    unsigned char palette_copy[256 * 3];
    sixel_encoder_t *encoder;
    SIXELSTATUS status;
    int indexed;
    int i;

    for (i = 0; i < SIDE * SIDE * depth; ++i) {
        pixels[i] = (unsigned char)(i * 37 + 11);
    }
    for (i = 0; i < 256 * 3; ++i) {
        palette[i] = (unsigned char)(i * 5);
    }
    memcpy(copy, pixels, sizeof(copy));
    memcpy(palette_copy, palette, sizeof(palette_copy));
    indexed = pixelformat == SIXEL_PIXELFORMAT_PAL8;

    encoder = NULL;
    status = sixel_encoder_new(&encoder, NULL);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_OUTFILE,
                                      NULL_DEVICE);
    }
    /* Cropping does not support RGBA8888, whose alpha removal is tested. */
    if (SIXEL_SUCCEEDED(status) && bgcolor == NULL) {
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_CROP,
                                      "8x8+4+4");
    }
    if (SIXEL_SUCCEEDED(status) && bgcolor != NULL) {
        status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_BGCOLOR, bgcolor);
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_encode_bytes(encoder, pixels, SIDE, SIDE,
                                            pixelformat,
                                            indexed ? palette : NULL,
                                            indexed ? 256 : 0);
    }
    sixel_encoder_unref(encoder);
    if (SIXEL_FAILED(status)) {
        fprintf(stderr, "pixelformat %#x: encoding failed: %#x\n",
                pixelformat, status);
        return 0;
    }
    if (memcmp(pixels, copy, (size_t)(SIDE * SIDE * depth)) != 0 ||
            memcmp(palette, palette_copy, sizeof(palette)) != 0) {
        fprintf(stderr, "pixelformat %#x: the input was modified\n",
                pixelformat);
        return 0;
    }
    return 1;
}

int
main(void)
{
    int ok;

    ok = test_input(SIXEL_PIXELFORMAT_RGB888, 3, NULL);
    ok = test_input(SIXEL_PIXELFORMAT_RGBA8888, 4, "#fff") && ok;
    ok = test_input(SIXEL_PIXELFORMAT_G8, 1, NULL) && ok;
    ok = test_input(SIXEL_PIXELFORMAT_PAL8, 1, NULL) && ok;
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
