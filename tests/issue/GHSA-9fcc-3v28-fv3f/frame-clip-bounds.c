/*
 * Regression test for GHSA-9fcc-3v28-fv3f.
 *
 * sixel_frame_clip() copied from outside the frame, or wrote past its end,
 * when the rectangle did not lie inside the frame.
 */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

enum { WIDTH = 19, HEIGHT = 2, DEPTH = 3, GUARD = 1024 };

/* Clip the middle of a larger block, so a stray access stays in memory. */
static int
clip_case(int x, int y, int width, int height, int accept)
{
    unsigned char block[GUARD + WIDTH * HEIGHT * DEPTH + GUARD];
    unsigned char before[sizeof(block)];
    unsigned char *pixels;
    sixel_frame_t *frame;
    SIXELSTATUS status;
    size_t i;
    int ok;
    int row;

    for (i = 0; i < sizeof(block); ++i) {
        block[i] = (unsigned char)(i * 7 + 3);
    }
    memcpy(before, block, sizeof(block));
    pixels = block + GUARD;

    frame = NULL;
    status = sixel_frame_new(&frame, NULL);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_frame_init_borrowed(frame, pixels, WIDTH, HEIGHT,
                                           SIXEL_PIXELFORMAT_RGB888, NULL, -1);
    }
    if (SIXEL_FAILED(status)) {
        sixel_frame_unref(frame);
        return 0;
    }
    status = sixel_frame_clip(frame, x, y, width, height);
    if (accept) {
        ok = SIXEL_SUCCEEDED(status) &&
            sixel_frame_get_width(frame) == width &&
            sixel_frame_get_height(frame) == height;
        for (row = 0; ok && row < height; ++row) {
            ok = memcmp(pixels + row * width * DEPTH,
                        before + GUARD + ((y + row) * WIDTH + x) * DEPTH,
                        (size_t)(width * DEPTH)) == 0;
        }
    } else {
        ok = status == SIXEL_BAD_INPUT &&
            sixel_frame_get_width(frame) == WIDTH &&
            sixel_frame_get_height(frame) == HEIGHT &&
            memcmp(block, before, sizeof(block)) == 0;
    }
    if (!ok) {
        fprintf(stderr, "clip %dx%d+%d+%d: unexpected result %#x\n",
                width, height, x, y, (unsigned int)status);
    }
    sixel_frame_unref(frame);
    return ok;
}

int
main(void)
{
    int ok;

    ok = clip_case(0, 0, WIDTH, HEIGHT, 1);
    ok = clip_case(WIDTH - 1, HEIGHT - 1, 1, 1, 1) && ok;
    ok = clip_case(3, 1, 8, 1, 1) && ok;
    ok = clip_case(10, 1, 32, 8, 0) && ok;
    ok = clip_case(1, 0, WIDTH, HEIGHT, 0) && ok;
    ok = clip_case(0, 1, WIDTH, HEIGHT, 0) && ok;
    ok = clip_case(-1, 0, 1, 1, 0) && ok;
    ok = clip_case(0, -1, 1, 1, 0) && ok;
    ok = clip_case(WIDTH, 0, 1, 1, 0) && ok;
    ok = clip_case(0, HEIGHT, 1, 1, 0) && ok;
    ok = clip_case(INT_MAX, 0, 1, 1, 0) && ok;
    ok = clip_case(0, INT_MAX, 1, 1, 0) && ok;
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
