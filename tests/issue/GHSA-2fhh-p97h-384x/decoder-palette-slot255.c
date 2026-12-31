/*
 * Regression test for GHSA-2fhh-p97h-384x, GHSA-369r-5h82-m443 and
 * GHSA-9583-g9fx-cq59.
 *
 * Undrawn pixels in a decoded SIXEL carry palette index 255 (bgindex = -1,
 * memset to 0xff).  The two public decoders returned a palette that did not
 * cover that index:
 *
 *   - sixel_decode_raw() allocated max(ncolors, 256) * 3 bytes but copied only
 *     ncolors entries, so slot 255 stayed uninitialized heap (CWE-908) and was
 *     disclosed through sixel2png / write_png_to_file.
 *   - sixel_decode() (deprecated) allocated exactly ncolors * 3 bytes, so a
 *     consumer mapping index 255 read past the allocation (CWE-125).
 *
 * The fix copies every allocated slot in sixel_decode_raw() and floors the
 * allocation of sixel_decode() at SIXEL_PALETTE_MAX, matching its twin.
 *
 * Test A fills every allocation with a canary and checks that slot 255 is
 * written (catches the uninitialized read without a memory sanitizer).
 * Test B reads slot 255 of sixel_decode()'s palette; under AddressSanitizer a
 * short allocation aborts here.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

#define CANARY 0xAA

static int canary_on = 0;

static void *
canary_malloc(size_t n)
{
    void *p = malloc(n);
    if (p != NULL && canary_on) {
        memset(p, CANARY, n);
    }
    return p;
}

static void *
plain_calloc(size_t nmemb, size_t size)
{
    return calloc(nmemb, size);
}

static void *
plain_realloc(void *p, size_t n)
{
    return realloc(p, n);
}

static void
plain_free(void *p)
{
    free(p);
}

int
main(void)
{
    /* a valid 4x4 one-color sixel (img2sixel output): ncolors < 256 */
    static unsigned char sixel[] =
        "\x1bPq\"1;1;4;4#0;2;97;0;0-#0!4N\x1b\\";
    int const len = (int)(sizeof(sixel) - 1);
    sixel_allocator_t *allocator = NULL;
    unsigned char *pixels = NULL;
    unsigned char *palette = NULL;
    int width = 0, height = 0, ncolors = 0;
    SIXELSTATUS status;
    int ret = EXIT_FAILURE;

    if (SIXEL_FAILED(sixel_allocator_new(&allocator, canary_malloc,
                                         plain_calloc, plain_realloc,
                                         plain_free))) {
        return EXIT_FAILURE;
    }

    /* Test A: sixel_decode_raw must initialize palette slot 255 */
    canary_on = 1;
    status = sixel_decode_raw(sixel, len, &pixels, &width, &height,
                              &palette, &ncolors, allocator);
    canary_on = 0;
    if (SIXEL_FAILED(status)) {
        fprintf(stderr, "GHSA-2fhh: sixel_decode_raw failed (status=%08x)\n",
                (unsigned int)status);
        goto end;
    }
    if (ncolors >= SIXEL_PALETTE_MAX) {
        fprintf(stderr, "GHSA-2fhh: test needs ncolors < 256 (got %d)\n",
                ncolors);
        goto end;
    }
    if (palette[255 * 3 + 0] == CANARY &&
        palette[255 * 3 + 1] == CANARY &&
        palette[255 * 3 + 2] == CANARY) {
        fprintf(stderr,
                "GHSA-2fhh/369r: palette slot 255 left uninitialized\n");
        goto end;
    }
    free(pixels);
    free(palette);
    pixels = NULL;
    palette = NULL;

    /* Test B: sixel_decode must allocate a palette that covers index 255 */
    {
        unsigned char *pixels2 = NULL;
        unsigned char *palette2 = NULL;
        int width2 = 0, height2 = 0, ncolors2 = 0;
        volatile unsigned char probe;

        status = sixel_decode(sixel, len, &pixels2, &width2, &height2,
                              &palette2, &ncolors2, malloc);
        if (SIXEL_FAILED(status)) {
            fprintf(stderr, "GHSA-9583: sixel_decode failed (status=%08x)\n",
                    (unsigned int)status);
            goto end;
        }
        /* in bounds only once the allocation is floored at SIXEL_PALETTE_MAX */
        probe = palette2[255 * 3 + 2];
        (void)probe;
        /* pixels2/palette2 are intentionally leaked (detect_leaks=0): the
         * decoder's internal allocator owns them and the probe above is the
         * only thing under test. */
        (void)pixels2;
    }

    ret = EXIT_SUCCESS;

end:
    sixel_allocator_unref(allocator);
    free(pixels);
    free(palette);
    return ret;
}
