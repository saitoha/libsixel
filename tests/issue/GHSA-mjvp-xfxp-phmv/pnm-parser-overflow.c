/*
 * Regression test for GHSA-mjvp-xfxp-phmv (issue #229).
 *
 * load_pnm() parsed the maxval and the pixel samples with
 *
 *     n = n * 10 + (*s - '0');
 *
 * and relied on an "n >= 0" post-check for the samples and an after-the-loop
 * range check for the maxval.  Signed integer overflow is undefined behaviour,
 * so a crafted PNM with an over-long decimal field (e.g. the maxval or a pixel
 * sample) overflows the int and traps under a UBSan build.
 *
 * The fix bounds each field before the multiply.  This test compiles the
 * loader with -fsanitize=undefined in trap mode (wired by the build rule),
 * which needs no sanitizer runtime and so also builds with MinGW.  It feeds
 * the two overflow inputs straight to load_pnm().  On the vulnerable loader
 * the process traps; on the fixed loader the oversized fields are rejected
 * cleanly and a valid image still loads.
 */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

/* pull in the static load_pnm() with the UBSan instrumentation of this TU */
#include "frompnm.c"

static int
run(char const *name, unsigned char const *data, size_t len, int expect_ok)
{
    sixel_allocator_t *allocator = NULL;
    unsigned char *pixels = NULL;
    unsigned char *palette = NULL;
    int width = 0, height = 0, ncolors = 0, pixelformat = 0;
    SIXELSTATUS status;
    unsigned char *buf;
    int ok;

    if (SIXEL_FAILED(sixel_allocator_new(&allocator, malloc, calloc,
                                         realloc, free))) {
        return 0;
    }
    /* load_pnm takes a writable buffer */
    buf = malloc(len);
    memcpy(buf, data, len);

    status = load_pnm(buf, (int)len, allocator, &pixels,
                      &width, &height, &palette, &ncolors, &pixelformat);

    ok = SIXEL_SUCCEEDED(status) ? 1 : 0;
    if (ok != expect_ok) {
        fprintf(stderr,
                "GHSA-mjvp: %s: expected %s, got status=%08x\n",
                name, expect_ok ? "success" : "rejection",
                (unsigned int)status);
    }
    sixel_allocator_free(allocator, pixels);
    free(buf);
    sixel_allocator_unref(allocator);
    return ok == expect_ok;
}

int
main(void)
{
    /* over-long pixel sample -> component parser overflow (frompnm.c:261) */
    static unsigned char const poc_sample[] =
        "P2\n2 2\n255\n99999999999999999999 1 2 3\n";
    /* over-long maxval -> depth parser overflow (frompnm.c:210) */
    static unsigned char const poc_maxval[] =
        "P2\n2 2\n99999999999999999999\n1 2 3 4\n";
    /* a well-formed ASCII graymap used as a negative control */
    static unsigned char const valid_pnm[] =
        "P2\n2 2\n255\n10 20 30 40\n";
    int ok = 1;

    ok &= run("oversized sample", poc_sample, sizeof(poc_sample) - 1, 0);
    ok &= run("oversized maxval", poc_maxval, sizeof(poc_maxval) - 1, 0);
    ok &= run("valid graymap", valid_pnm, sizeof(valid_pnm) - 1, 1);

    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
