/*
 * Regression test for GHSA-8rff-g942-rpc5 / GHSA-q88w-9hq9-2q3g /
 * GHSA-vj7w-gpv8-w8m7 (issue #231).
 *
 * load_jpeg() multiplied width * height * components in int before widening to
 * size_t.  A JPEG whose SOF declares 65500 x 21858 wraps that product:
 *   65500 * 21858 * 3 = 4295097000, which truncates to 129704 in 32-bit int.
 * The decoder then allocated 129704 bytes and jpeg_read_scanlines() wrote the
 * true 65500 * 3 = 196500 bytes per row past the buffer.
 *
 * The fixture poc_jpeg_dimension_overflow.jpg is a valid baseline JPEG whose
 * SOF dimension fields were patched to those values.  An allocator watcher
 * flags the wrapped 129704-byte request: before the fix load_jpeg() asks for
 * it, after the fix the size is computed in size_t, rejected as an overflow,
 * and the wrapped allocation never happens.
 */

#include <stdio.h>
#include <stdlib.h>

#include <sixel.h>

#define WRAPPED_BYTES 129704u

static int watch_enabled;
static int wrapped_seen;

static void *
watched_malloc(size_t size)
{
    if (watch_enabled && size == (size_t)WRAPPED_BYTES) {
        wrapped_seen = 1;
    }
    return malloc(size);
}

static void *
watched_calloc(size_t nmemb, size_t size)
{
    if (watch_enabled && nmemb * size == (size_t)WRAPPED_BYTES) {
        wrapped_seen = 1;
    }
    return calloc(nmemb, size);
}

static void *
watched_realloc(void *ptr, size_t size)
{
    if (watch_enabled && size == (size_t)WRAPPED_BYTES) {
        wrapped_seen = 1;
    }
    return realloc(ptr, size);
}

static void
watched_free(void *ptr)
{
    free(ptr);
}

static SIXELSTATUS
discard_frame(sixel_frame_t *frame, void *context)
{
    (void)frame;
    (void)context;
    return SIXEL_OK;
}

int
main(int argc, char *argv[])
{
    SIXELSTATUS status;
    sixel_allocator_t *allocator;
    char const *path;
    int nret;

    allocator = NULL;
    nret = EXIT_FAILURE;

    /* the Makefile passes the fixture path as argv[1] */
    path = (argc > 1) ? argv[1]
                      : "tests/issue/GHSA-8rff-g942-rpc5/"
                        "poc_jpeg_dimension_overflow.jpg";

    status = sixel_allocator_new(&allocator,
                                 watched_malloc,
                                 watched_calloc,
                                 watched_realloc,
                                 watched_free);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    watch_enabled = 1;
    wrapped_seen = 0;

    /*
     * The decode is expected to fail (the fixture carries no 65500-wide scan
     * data); we only care that it fails cleanly and never requests the wrapped
     * under-sized buffer.
     */
    status = sixel_helper_load_image_file(path,
                                          1,     /* fstatic */
                                          1,     /* fuse_palette */
                                          256,   /* reqcolors */
                                          NULL,  /* bgcolor */
                                          SIXEL_LOOP_DISABLE,
                                          discard_frame,
                                          0,     /* finsecure */
                                          NULL,  /* cancel_flag */
                                          NULL,  /* context */
                                          allocator);
    (void)status;
    watch_enabled = 0;

    if (wrapped_seen) {
        fprintf(stderr,
                "GHSA-8rff: load_jpeg requested the wrapped %u-byte buffer; "
                "the int multiplication overflow is not fixed\n",
                (unsigned int)WRAPPED_BYTES);
        goto end;
    }

    nret = EXIT_SUCCESS;

end:
    sixel_allocator_unref(allocator);
    return nret;
}
