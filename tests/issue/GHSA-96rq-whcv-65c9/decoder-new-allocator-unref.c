/*
 * Regression test for GHSA-96rq-whcv-65c9.
 *
 * sixel_decoder_new() takes a reference on the caller-supplied allocator and
 * stores it in decoder->allocator.  When one of the "-" placeholder strings
 * cannot be duplicated, the error path calls sixel_decoder_unref(), whose
 * destructor already releases that reference.  The extra sixel_allocator_unref()
 * that used to follow it over-released the allocator, dropping its reference
 * count to zero and freeing it while the caller still held a reference.  The
 * caller's own sixel_allocator_unref() below then operated on freed memory.
 *
 * The counting allocator lets the allocator struct (malloc #1) and the decoder
 * struct (malloc #2) succeed, then fails the first placeholder strdup
 * (malloc #3) to reach that error path.  A correct implementation frees the
 * allocator exactly once, here, from the caller's release.
 */

#include "config.h"

#include <stdlib.h>

#include <sixel.h>

enum {
    FAIL_AT_MALLOC = 3  /* first strdup_with_allocator() call in decoder_new */
};

static int malloc_calls;
static int allocator_free_count;
static void *tracked_allocator;

static void *
counting_malloc(size_t size)
{
    if (++malloc_calls == FAIL_AT_MALLOC) {
        return NULL;
    }
    return malloc(size);
}

static void
counting_free(void *ptr)
{
    if (ptr != NULL && ptr == tracked_allocator) {
        ++allocator_free_count;
    }
    free(ptr);
}

int
main(void)
{
    sixel_allocator_t *allocator;
    sixel_decoder_t *decoder;
    SIXELSTATUS status;

    allocator = NULL;
    decoder = NULL;

    status = sixel_allocator_new(&allocator,
                                 counting_malloc,
                                 NULL,
                                 NULL,
                                 counting_free);
    if (SIXEL_FAILED(status)) {
        return 2;
    }

    tracked_allocator = allocator;

    status = sixel_decoder_new(&decoder, allocator);

    /* The placeholder allocation must have failed and left no decoder. */
    if (!SIXEL_FAILED(status) || decoder != NULL) {
        sixel_allocator_unref(allocator);
        return 1;
    }

    /* The caller still holds its reference, so decoder_new must NOT have freed
     * the allocator.  The over-release bug dropped the count to zero and freed
     * it here; detecting that directly keeps the test independent of whether
     * the later use-after-free happens to trap. */
    if (allocator_free_count != 0) {
        return 1;
    }

    /* Release the caller's reference.  This must be the one and only free. */
    sixel_allocator_unref(allocator);

    return allocator_free_count == 1 ? 0: 1;
}
