/*
 * Regression test for issue #235:
 *
 *   sixel_frame_new(&frame, NULL) must not leak the default allocator it
 *   creates internally.  sixel_allocator_new() hands back an object with a
 *   reference count of one; sixel_frame_new() then takes its own reference for
 *   the frame.  Unless the creator's reference is released, sixel_frame_unref()
 *   -> sixel_frame_destroy() drops only the frame's reference and the allocator
 *   object (40 bytes on LP64) is leaked on every call.
 *
 * Rather than depend on a leak sanitizer (unavailable on some platforms, e.g.
 * macOS), this test compiles allocator.c and frame.c directly and routes their
 * heap calls through counting wrappers, then asserts the live-block count
 * returns to its starting value after one new/unref cycle.
 */
#include "config.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <sixel.h>

/*
 * Count heap blocks the compiled-in library sources hold.  The wrapper bodies
 * are defined *before* the malloc/calloc/realloc/free macros below, so they
 * call the real C library functions rather than recursing.
 */
static long live_blocks = 0;

static void *
counting_malloc(size_t n)
{
    void *p = malloc(n);
    if (p != NULL) {
        live_blocks++;
    }
    return p;
}

static void *
counting_calloc(size_t count, size_t size)
{
    void *p = calloc(count, size);
    if (p != NULL) {
        live_blocks++;
    }
    return p;
}

static void *
counting_realloc(void *ptr, size_t n)
{
    int existed = (ptr != NULL);
    void *p = realloc(ptr, n);
    if (p != NULL && !existed) {
        live_blocks++;
    }
    return p;
}

static void
counting_free(void *ptr)
{
    if (ptr != NULL) {
        live_blocks--;
    }
    free(ptr);
}

/*
 * Route every heap call inside the library sources included below through the
 * counters above.  The system headers were already pulled in, so their own
 * declarations are left untouched by these macros.
 */
#define malloc  counting_malloc
#define calloc  counting_calloc
#define realloc counting_realloc
#define free    counting_free

/*
 * Stubs for the helpers that frame.c references but this test never exercises:
 * only the new/unref path is taken, so none of these are actually called.
 */
void
sixel_helper_set_additional_message(const char *message)
{
    (void)message;
}

int
sixel_helper_compute_depth(int pixelformat)
{
    (void)pixelformat;
    return 3;
}

SIXELSTATUS
sixel_helper_normalize_pixelformat(
    unsigned char *dst, int *dst_pixelformat,
    unsigned char const *src, int src_pixelformat,
    int width, int height)
{
    (void)dst; (void)dst_pixelformat; (void)src;
    (void)src_pixelformat; (void)width; (void)height;
    return SIXEL_FALSE;
}

SIXELSTATUS
sixel_helper_scale_image(
    unsigned char *dst, unsigned char const *src,
    int srcw, int srch, int pixelformat,
    int dstw, int dsth, int method_for_resampling,
    sixel_allocator_t *allocator)
{
    (void)dst; (void)src; (void)srcw; (void)srch; (void)pixelformat;
    (void)dstw; (void)dsth; (void)method_for_resampling; (void)allocator;
    return SIXEL_FALSE;
}

#include "allocator.c"
#include "frame.c"

int
main(void)
{
    SIXELSTATUS status;
    sixel_frame_t *frame = NULL;
    long before;
    long leaked;

    before = live_blocks;

    status = sixel_frame_new(&frame, NULL);
    if (SIXEL_FAILED(status)) {
        fprintf(stderr, "sixel_frame_new() unexpectedly failed\n");
        return 1;
    }
    sixel_frame_unref(frame);

    leaked = live_blocks - before;
    if (leaked != 0) {
        fprintf(stderr,
            "FAIL (issue #235): sixel_frame_new(&frame, NULL) + "
            "sixel_frame_unref() left %ld heap block(s) live; the internally "
            "created default allocator was leaked\n", leaked);
        return 1;
    }

    printf("issue #235 OK: default allocator balanced (0 blocks leaked)\n");
    return 0;
}
