/*
 * Regression test for GHSA-cv2c-59gp-q695 and the 1.8.7-r3 ownership change.
 *
 * sixel_frame_init() takes over its buffers, and sixel_frame_init_borrowed()
 * never frees them.  Count live allocations to find a leak in the first and
 * a release of caller storage in the second.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sixel.h>

static int live_blocks;
static void const *lent[2];
static int lent_free_seen;

static void *
counted_malloc(size_t size)
{
    void *p;

    p = malloc(size);
    live_blocks += p != NULL;
    return p;
}

static void *
counted_calloc(size_t count, size_t size)
{
    void *p;

    p = calloc(count, size);
    live_blocks += p != NULL;
    return p;
}

static void *
counted_realloc(void *ptr, size_t size)
{
    void *p;

    p = realloc(ptr, size);
    live_blocks += ptr == NULL && p != NULL;
    return p;
}

static void
counted_free(void *ptr)
{
    if (ptr != NULL && (ptr == lent[0] || ptr == lent[1])) {
        lent_free_seen = 1;
        return;
    }
    live_blocks -= ptr != NULL;
    free(ptr);
}

static unsigned char *
new_block(sixel_allocator_t *allocator, size_t size)
{
    unsigned char *p;

    p = (unsigned char *)sixel_allocator_malloc(allocator, size);
    if (p == NULL) {
        exit(EXIT_FAILURE);
    }
    memset(p, 0, size);
    return p;
}

static int
expect(int condition, char const *message)
{
    if (!condition) {
        fprintf(stderr, "%s\n", message);
    }
    return condition;
}

/* Every handed-over buffer is freed exactly once. */
static int
test_transfer(sixel_allocator_t *allocator, int resize)
{
    sixel_frame_t *frame;
    unsigned char *pixels;
    unsigned char *palette;
    int before;
    int ok;

    before = live_blocks;
    frame = NULL;
    if (SIXEL_FAILED(sixel_frame_new(&frame, allocator))) {
        return 0;
    }
    pixels = new_block(allocator, 4);
    palette = new_block(allocator, 6);

    /* A rejected call leaves both buffers to the caller. */
    ok = expect(SIXEL_FAILED(sixel_frame_init(frame, pixels, 0, 2,
                                              SIXEL_PIXELFORMAT_PAL8,
                                              palette, 2)),
                "frame init accepted an empty image");
    pixels[0] = 1;
    palette[0] = 0xff;
    ok = ok && SIXEL_SUCCEEDED(sixel_frame_init(frame, pixels, 2, 2,
                                                SIXEL_PIXELFORMAT_PAL8,
                                                palette, 2));
    /* The same buffers again must not be freed while in use. */
    ok = ok && SIXEL_SUCCEEDED(sixel_frame_init(frame, pixels, 2, 2,
                                                SIXEL_PIXELFORMAT_PAL8,
                                                palette, 2));
    ok = ok && pixels[0] == 1 && palette[0] == 0xff;
    if (ok && resize) {
        ok = SIXEL_SUCCEEDED(sixel_frame_resize(frame, 1, 1,
                                                SIXEL_RES_NEAREST));
    }
    if (ok) {
        /* New buffers replace and free the previous ones. */
        ok = SIXEL_SUCCEEDED(sixel_frame_init(frame,
                                              new_block(allocator, 3), 1, 1,
                                              SIXEL_PIXELFORMAT_RGB888,
                                              NULL, -1));
    }
    sixel_frame_unref(frame);
    return expect(ok && live_blocks == before,
                  "sixel_frame_init() did not take over its buffers");
}

/* Lent buffers survive conversion, replacement and release. */
static int
test_borrow(sixel_allocator_t *allocator)
{
    sixel_frame_t *frame;
    unsigned char pixels[4] = { 0, 1, 1, 0 };
    unsigned char palette[6] = { 0, 0, 0, 255, 255, 255 };
    int before;
    int ok;

    before = live_blocks;
    frame = NULL;
    lent[0] = pixels;
    lent[1] = palette;
    lent_free_seen = 0;
    if (SIXEL_FAILED(sixel_frame_new(&frame, allocator))) {
        return 0;
    }
    /* Start from owned storage, which the borrowed buffers replace. */
    ok = SIXEL_SUCCEEDED(sixel_frame_init(frame, new_block(allocator, 3),
                                          1, 1, SIXEL_PIXELFORMAT_RGB888,
                                          NULL, -1));
    ok = ok && SIXEL_SUCCEEDED(sixel_frame_init_borrowed(
        frame, pixels, 2, 2, SIXEL_PIXELFORMAT_PAL8, palette, 2));
    ok = ok && SIXEL_SUCCEEDED(sixel_frame_resize(frame, 1, 1,
                                                  SIXEL_RES_NEAREST));
    sixel_frame_unref(frame);
    lent[0] = NULL;
    lent[1] = NULL;
    return expect(ok && !lent_free_seen && live_blocks == before,
                  "sixel_frame_init_borrowed() released or leaked storage");
}

int
main(void)
{
    sixel_allocator_t *allocator;
    int ok;

    allocator = NULL;
    if (SIXEL_FAILED(sixel_allocator_new(&allocator,
                                         counted_malloc,
                                         counted_calloc,
                                         counted_realloc,
                                         counted_free))) {
        return EXIT_FAILURE;
    }
    ok = test_transfer(allocator, 0);
    ok = test_transfer(allocator, 1) && ok;
    ok = test_borrow(allocator) && ok;
    sixel_allocator_unref(allocator);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
