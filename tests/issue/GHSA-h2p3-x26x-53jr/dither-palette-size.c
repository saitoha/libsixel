/*
 * Regression test for GHSA-h2p3-x26x-53jr.
 *
 * sixel_dither_new() allocated only the requested colors, while
 * sixel_helper_write_image_file() reads the entry of any 8-bit pixel.  The
 * object must have the size of a full palette and hold no stale memory.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

enum { BLOCKS = 64, FULL = 256 * 3 };

static struct {
    unsigned char *start;
    size_t size;
} blocks[BLOCKS];
static int nblocks;

/* Keep the size of every block and fill it with a recognizable value. */
static void *
watched_malloc(size_t size)
{
    void *p;

    p = malloc(size);
    if (p != NULL) {
        memset(p, 0x5a, size);
        if (nblocks < BLOCKS) {
            blocks[nblocks].start = p;
            blocks[nblocks].size = size;
            ++nblocks;
        }
    }
    return p;
}

/* Bytes from p to the end of the block that holds it. */
static size_t
bytes_left(unsigned char const *p)
{
    int i;

    for (i = nblocks - 1; i >= 0; --i) {
        if (p >= blocks[i].start && p < blocks[i].start + blocks[i].size) {
            return (size_t)(blocks[i].start + blocks[i].size - p);
        }
    }
    return 0;
}

static int
palette_is_full(sixel_allocator_t *allocator, int ncolors)
{
    sixel_dither_t *dither;
    unsigned char const *palette;
    int ok;
    int i;

    dither = NULL;
    nblocks = 0;
    if (SIXEL_FAILED(sixel_dither_new(&dither, ncolors, allocator))) {
        return 0;
    }
    palette = sixel_dither_get_palette(dither);
    ok = sixel_dither_get_num_of_palette_colors(dither) == ncolors &&
        bytes_left(palette) >= FULL;
    for (i = 0; ok && i < FULL; ++i) {
        ok = palette[i] == 0;
    }
    if (!ok) {
        fprintf(stderr, "%d colors: the palette is short or stale\n", ncolors);
    }
    sixel_dither_unref(dither);
    return ok;
}

int
main(void)
{
    sixel_allocator_t *allocator;
    int ok;

    allocator = NULL;
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, watched_malloc,
                                         NULL, NULL, free))) {
        return EXIT_FAILURE;
    }
    ok = palette_is_full(allocator, 256);
    ok = palette_is_full(allocator, 16) && ok;
    ok = palette_is_full(allocator, 1) && ok;
    sixel_allocator_unref(allocator);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
