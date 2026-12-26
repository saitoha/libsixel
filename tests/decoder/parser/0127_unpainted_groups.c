/* SPDX-License-Identifier: MIT */
/*
 * Sixteen-column groups that a delta image leaves unpainted keep their
 * pixels and coverage, and their alpha still counts for the opaque result.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sixel.h>
#include "src/decoder-image.h"

/* Four vector groups and a scalar tail; the last band has two rows. */
#define WIDTH 71
#define HEIGHT 14
#define BANDS 3
#define PIXELS (WIDTH * HEIGHT)

/* Groups 0 and 3 are blank, group 1 is painted in part and group 2 in full.
 * Row 4 leaves group 1 blank although the group has paint in other rows. */
static int
is_painted(int x, int y)
{
    int row;

    row = y % 6;
    if (x < 16 || (x >= 48 && x < 64)) return 0;
    if (x < 32) return row != 4 && (x + y) % 3 == 0;
    if (x < 48) return 1;
    return (x + row) % 2;
}

static int
index_at(int x, int y)
{
    return (x * 7 + y * 13) & 255;
}

/* HOLE is the offset of one transparent pixel, or -1. */
static int
check(int depth, int keep, int hole, sixel_allocator_t *allocator)
{
    static unsigned char before[PIXELS * 4];
    static unsigned char mask[PIXELS];
    image_buffer_t *image;
    unsigned char *pixels;
    unsigned char expected[4];
    uint64_t *word;
    unsigned short wide;
    int opaque;
    int result;
    int color;
    int ok;
    int i;
    int x;
    int y;

    ok = 0;
    image = calloc(1u, sizeof(*image));
    if (image == NULL) return 0;
    if (SIXEL_FAILED(image_buffer_init(image, WIDTH, HEIGHT, 0, depth, keep,
                                       allocator))) goto end;
    image->normal_columns = calloc(WIDTH * BANDS, sizeof(uint64_t));
    if (image->normal_columns == NULL) goto end;
    for (i = 0; i < 256; ++i) image->palette[i] = i * 0x010203;
    pixels = image->pixels.in_bytes;
    for (i = 0; i < PIXELS * depth; ++i) {
        pixels[i] = (unsigned char)(depth == 4 && i % 4 == 3 ? 255 : i * 5);
    }
    if (hole >= 0) pixels[hole * 4 + 3] = 254;
    memcpy(before, pixels, (size_t)(PIXELS * depth));
    for (i = 0; keep && i < PIXELS; ++i) {
        image->paint_mask[i] = i % 11 == 0 ? 255 : 0;
        mask[i] = image->paint_mask[i];
    }
    for (y = 0; y < HEIGHT; ++y) {
        for (x = 0; x < WIDTH; ++x) {
            word = image->normal_columns + y / 6 * WIDTH + x;
            /* An unpainted lane may hold a stale index. */
            *word |= (uint64_t)index_at(x, y) << (y % 6 * 8);
            if (is_painted(x, y)) *word |= UINT64_C(1) << (48 + y % 6);
        }
    }

    result = image_buffer_finalize_normal_bands(image, 0, BANDS);
    opaque = 1;
    for (i = 0; i < PIXELS; ++i) {
        x = i % WIDTH;
        y = i / WIDTH;
        memcpy(expected, before + i * depth, (size_t)depth);
        if (is_painted(x, y)) {
            wide = (unsigned short)index_at(x, y);
            color = image->palette[wide];
            if (depth == 1) {
                expected[0] = (unsigned char)wide;
            } else if (depth == 2) {
                memcpy(expected, &wide, sizeof(wide));
            } else {
                expected[0] = (unsigned char)(color >> 16);
                expected[1] = (unsigned char)(color >> 8);
                expected[2] = (unsigned char)color;
                expected[3] = 255;
            }
            mask[i] = 255;
        }
        if (depth == 4 && expected[3] != 255) opaque = 0;
        if (memcmp(pixels + i * depth, expected, (size_t)depth) != 0 ||
                (keep && image->paint_mask[i] != mask[i])) {
            fprintf(stderr, "depth %d mask %d: pixel %d,%d differs\n",
                    depth, keep, x, y);
            goto end;
        }
    }
    if (result != (depth == 4 ? opaque : -1)) {
        fprintf(stderr, "depth %d hole %d: result %d\n", depth, hole, result);
        goto end;
    }
    ok = 1;
end:
    free(image->normal_columns);
    sixel_allocator_free(allocator, image->pixels.p);
    sixel_allocator_free(allocator, image->paint_mask);
    free(image);
    return ok;
}

int
test_decoder_unpainted_groups(int argc, char **argv)
{
    /* None, then a blank group in the first and the last band, a kept pixel
     * of a partly painted group, a painted pixel, and the scalar tail. */
    static int const holes[] = {
        -1, 5, 13 * WIDTH + 50, 4 * WIDTH + 20, 40, 70
    };
    sixel_allocator_t *allocator;
    size_t i;
    int depth;
    int ok;

    (void)argc;
    (void)argv;
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, NULL, NULL, NULL,
                                         NULL))) return EXIT_FAILURE;
    ok = 1;
    for (depth = 1; depth <= 4; depth *= 2) {
        ok &= check(depth, 0, -1, allocator);
        ok &= check(depth, 1, -1, allocator);
    }
    for (i = 0; i < sizeof(holes) / sizeof(holes[0]); ++i) {
        ok &= check(4, 0, holes[i], allocator);
    }
    sixel_allocator_unref(allocator);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* Later cases in a unity build declare their own image dimensions. */
#undef PIXELS
#undef BANDS
#undef HEIGHT
#undef WIDTH
