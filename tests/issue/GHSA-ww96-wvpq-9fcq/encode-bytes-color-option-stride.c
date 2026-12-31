/*
 * Regression test for GHSA-ww96-wvpq-9fcq
 * (duplicates GHSA-98v3-6wg4-j4jf, GHSA-4gvv-gmh3-7w4g, GHSA-vgcj-c44g-gvwj).
 *
 * sixel_encoder_prepare_palette() returns early for the non-default color
 * options -e/-I/-b/-m without calling sixel_dither_set_pixelformat(), so the
 * dither keeps its constructor default SIXEL_PIXELFORMAT_RGB888 (3 bytes per
 * pixel).  A paletted, grayscale or 15/16-bit frame is then walked as
 * width * height * 3 bytes, reading and writing past the smaller buffer.
 *
 * The fix rejects that combination with SIXEL_BAD_INPUT.  Before the fix this
 * program overflows the heap (a crash under AddressSanitizer); after the fix
 * every triggering case must fail cleanly, and the safe cases must still work.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

#define WIDTH  64
#define HEIGHT 64

static unsigned char g_palette[256 * 3];

static void
fill_palette(void)
{
    int i;

    for (i = 0; i < 256; ++i) {
        g_palette[i * 3 + 0] = (unsigned char)i;
        g_palette[i * 3 + 1] = (unsigned char)i;
        g_palette[i * 3 + 2] = (unsigned char)i;
    }
}

/*
 * Returns the raw status of encoding WIDTH x HEIGHT pixels of the given
 * pixelformat under a single color option.  buf_bytes is the true size of the
 * caller buffer for that pixelformat.
 */
static SIXELSTATUS
run_case(int optflag, char const *optarg, int pixelformat, size_t buf_bytes)
{
    SIXELSTATUS status;
    sixel_encoder_t *encoder = NULL;
    unsigned char *pixels = NULL;
    unsigned char *palette = NULL;
    int ncolors = 0;

    pixels = (unsigned char *)malloc(buf_bytes);
    if (pixels == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    memset(pixels, 0x5a, buf_bytes);

    if (pixelformat & SIXEL_FORMATTYPE_PALETTE) {
        palette = g_palette;
        ncolors = 256;
    }

    status = sixel_encoder_new(&encoder, NULL);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_encoder_setopt(encoder, SIXEL_OPTFLAG_OUTPUT, "/dev/null");
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (optflag != 0) {
        status = sixel_encoder_setopt(encoder, optflag, optarg);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    status = sixel_encoder_encode_bytes(encoder, pixels, WIDTH, HEIGHT,
                                        pixelformat, palette, ncolors);

end:
    sixel_encoder_unref(encoder);
    free(pixels);
    return status;
}

int
main(void)
{
    static int const options[] = {
        SIXEL_OPTFLAG_MONOCHROME,
        SIXEL_OPTFLAG_HIGH_COLOR,
        SIXEL_OPTFLAG_BUILTIN_PALETTE,
    };
    static char const *const optargs[] = {
        NULL,
        NULL,
        "xterm256",
    };
    /* every pixelformat below is smaller than WIDTH * HEIGHT * 3 */
    static int const packed_formats[] = {
        SIXEL_PIXELFORMAT_PAL8,   /* 1 byte / pixel */
        SIXEL_PIXELFORMAT_PAL4,   /* 4 bits / pixel */
        SIXEL_PIXELFORMAT_PAL1,   /* 1 bit  / pixel */
        SIXEL_PIXELFORMAT_G8,     /* 1 byte / pixel */
        SIXEL_PIXELFORMAT_G4,     /* 4 bits / pixel */
        SIXEL_PIXELFORMAT_RGB565, /* 2 bytes / pixel */
        SIXEL_PIXELFORMAT_GA88,   /* 2 bytes / pixel */
    };
    static size_t const packed_bytes[] = {
        (size_t)WIDTH * HEIGHT,
        (size_t)WIDTH * HEIGHT / 2u,
        (size_t)WIDTH * HEIGHT / 8u,
        (size_t)WIDTH * HEIGHT,
        (size_t)WIDTH * HEIGHT / 2u,
        (size_t)WIDTH * HEIGHT * 2u,
        (size_t)WIDTH * HEIGHT * 2u,
    };
    SIXELSTATUS status;
    size_t oi;
    size_t fi;

    fill_palette();

    /*
     * 1. Every (non-default color option) x (sub-3-byte format) must be
     *    rejected, not crash and not silently succeed.
     */
    for (oi = 0; oi < sizeof(options) / sizeof(options[0]); ++oi) {
        for (fi = 0; fi < sizeof(packed_formats) / sizeof(packed_formats[0]);
             ++fi) {
            status = run_case(options[oi], optargs[oi],
                              packed_formats[fi], packed_bytes[fi]);
            if (!SIXEL_FAILED(status)) {
                fprintf(stderr,
                        "GHSA-ww96: option 0x%02x with pixelformat 0x%04x "
                        "was not rejected (status=%08x)\n",
                        (unsigned int)options[oi],
                        (unsigned int)packed_formats[fi],
                        (unsigned int)status);
                return EXIT_FAILURE;
            }
        }
    }

    /*
     * 2. Negative controls: the guard must not break legitimate usage.
     *    (a) default color option with a paletted frame still encodes.
     *    (b) a non-default color option with a real 24-bit frame still encodes.
     */
    status = run_case(0, NULL, SIXEL_PIXELFORMAT_PAL8, (size_t)WIDTH * HEIGHT);
    if (SIXEL_FAILED(status)) {
        fprintf(stderr,
                "GHSA-ww96: default option + PAL8 was wrongly rejected "
                "(status=%08x)\n", (unsigned int)status);
        return EXIT_FAILURE;
    }

    status = run_case(SIXEL_OPTFLAG_MONOCHROME, NULL,
                      SIXEL_PIXELFORMAT_RGB888, (size_t)WIDTH * HEIGHT * 3u);
    if (SIXEL_FAILED(status)) {
        fprintf(stderr,
                "GHSA-ww96: monochrome + RGB888 was wrongly rejected "
                "(status=%08x)\n", (unsigned int)status);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
