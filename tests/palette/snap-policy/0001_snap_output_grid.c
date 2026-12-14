/* SPDX-License-Identifier: MIT */
/* Check ACT fixed points against the emitted SIXEL RGB definitions. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat_stub.h"

int
test_palette_0045_snap_grid(int argc, char **argv)
{
    FILE *stream;
    unsigned char data[773];
    size_t length;
    unsigned int count;
    unsigned int index;
    unsigned int channel;
    unsigned int percent;
    unsigned int rgb[3];
    unsigned int seen;
    char const *cursor;

    if (argc != 3) {
        return EXIT_FAILURE;
    }
    stream = sixel_compat_fopen(argv[1], "rb");
    if (stream == NULL) {
        return EXIT_FAILURE;
    }
    length = fread(data, 1u, sizeof(data), stream);
    fclose(stream);
    if (length != 772u) {
        return EXIT_FAILURE;
    }
    count = (unsigned int)data[768] * 256u + data[769];
    if (count == 0u) {
        count = 256u;
    }
    if (count > 256u) {
        return EXIT_FAILURE;
    }
    for (index = 0u; index < count * 3u; ++index) {
        percent = (100u * data[index] + 127u) / 255u;
        if ((255u * percent + 50u) / 100u != data[index]) {
            return EXIT_FAILURE;
        }
    }
    seen = 0u;
    cursor = argv[2];
    while ((cursor = strchr(cursor, '#')) != NULL) {
        if (sixel_compat_sscanf(cursor, "#%u;2;%u;%u;%u", &index,
                   &rgb[0], &rgb[1], &rgb[2]) == 4) {
            if (index >= count) {
                return EXIT_FAILURE;
            }
            for (channel = 0u; channel < 3u; ++channel) {
                if (rgb[channel] > 100u
                        || (255u * rgb[channel] + 50u) / 100u
                            != data[index * 3u + channel]) {
                    return EXIT_FAILURE;
                }
            }
            ++seen;
        }
        ++cursor;
    }
    return seen == count ? EXIT_SUCCESS : EXIT_FAILURE;
}
