/* SPDX-License-Identifier: MIT */
/* Fail every allocation in turn. A failure before the header must leave the
 * sink empty; a later one must still close the started DCS. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <sixel.h>

static int late_failure_countdown;

static int
late_failure_due(void)
{
    if (late_failure_countdown <= 0) return 0;
    return --late_failure_countdown == 0;
}

static void *
late_failure_malloc(size_t size)
{
    return late_failure_due() ? NULL : malloc(size);
}

static void *
late_failure_calloc(size_t count, size_t size)
{
    return late_failure_due() ? NULL : calloc(count, size);
}

static void *
late_failure_realloc(void *memory, size_t size)
{
    return late_failure_due() ? NULL : realloc(memory, size);
}

typedef struct late_failure_sink {
    char data[8192];
    size_t size;
    int overflow;
} late_failure_sink_t;

static int
late_failure_write(char *data, int size, void *priv)
{
    late_failure_sink_t *sink;

    sink = priv;
    if (size < 0 || (size_t)size > sizeof(sink->data) - sink->size) {
        sink->overflow = 1;
        return -1;
    }
    memcpy(sink->data + sink->size, data, (size_t)size);
    sink->size += (size_t)size;
    return size;
}

/* Return -1 on a broken stream, 0 for success, 1 for a failure before the
 * header and 2 for a failure after it. */
static int
late_failure_encode(int allocation)
{
    static unsigned char pixels[16 * 24];
    static unsigned char palette[] = {0, 0, 0, 255, 255, 255};
    static late_failure_sink_t sink;
    sixel_allocator_t *allocator;
    sixel_dither_t *dither;
    sixel_output_t *output;
    SIXELSTATUS status;
    size_t i;
    int result;

    result = -1;
    allocator = NULL;
    dither = NULL;
    output = NULL;
    memset(&sink, 0, sizeof(sink));
    for (i = 0; i < sizeof(pixels); ++i) {
        pixels[i] = (unsigned char)((i / 3u + i / 16u) & 1u);
    }
    late_failure_countdown = 0;
    if (SIXEL_FAILED(sixel_allocator_new(&allocator, late_failure_malloc,
            late_failure_calloc, late_failure_realloc, free)) ||
            SIXEL_FAILED(sixel_dither_new(&dither, 2, allocator)) ||
            SIXEL_FAILED(sixel_output_new(&output, late_failure_write,
                &sink, allocator))) goto end;
    sixel_dither_set_palette(dither, palette);
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_PAL8);
    late_failure_countdown = allocation;
    status = sixel_encode(pixels, 16, 24, 1, dither, output);
    late_failure_countdown = 0;
    if (sink.overflow) goto end;
    if (sink.size == 0) {
        result = SIXEL_FAILED(status) ? 1 : -1;
    } else if (sink.size >= 4 && memcmp(sink.data, "\033P", 2) == 0 &&
            memcmp(sink.data + sink.size - 2, "\033\\", 2) == 0) {
        result = SIXEL_FAILED(status) ? 2 : 0;
    }
end:
    late_failure_countdown = 0;
    sixel_output_unref(output);
    sixel_dither_unref(dither);
    sixel_allocator_unref(allocator);
    return result;
}

int
test_late_failure_closes_dcs(int argc, char **argv)
{
    int allocation, result, late;

    (void)argc;
    (void)argv;
    sixel_set_encoder_threads(1);
    late = 0;
    for (allocation = 1; allocation < 1000; ++allocation) {
        result = late_failure_encode(allocation);
        if (result < 0) return EXIT_FAILURE;
        if (result == 2) late = 1;
        /* Every allocation in the encode has now failed once. */
        if (result == 0) break;
    }
    return allocation < 1000 && late ? EXIT_SUCCESS : EXIT_FAILURE;
}
