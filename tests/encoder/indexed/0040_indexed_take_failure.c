/* SPDX-License-Identifier: MIT */
/* Failed import leaves both source allocations with the caller. */
#include <stdlib.h>
#include "../../_support/codec/indexed_component_common.h"

int
test_indexed_indexed_take_failure(int argc, char **argv)
{
    indexed_fixture_t f;
    sixel_indexed_frame_take_request_t request;
    sixel_indexed_frame_t *image;
    sixel_wire_palette_view_t wire;
    int ok;

    (void)argc;
    (void)argv;
    image = NULL;
    ok = 0;
    if (!indexed_fixture_init(&f)) goto end;
    memset(&request, 0, sizeof(request));
    request.description = f.image->description;
    request.indexes = f.image->indexes;
    request.indexes_size = 2 * sizeof(*request.indexes);
    request.skip = f.image->skip;
    request.skip_size = 2;
    request.indexes[0] = 3;
    ok = sixel_indexed_frame_take(&image, &request, f.allocator) ==
            SIXEL_BAD_ARGUMENT && image == NULL &&
        request.indexes == f.image->indexes && request.skip == f.image->skip;
    if (!ok ||
            sixel_wire_palette_get_view(request.description.palette, &wire) !=
                SIXEL_OK) {
        ok = 0;
        goto end;
    }
    request.description.keycolor = -1;
    /* A fixed producer's count cannot certify a different wire palette. */
    request.skip = NULL;
    request.skip_size = 0;
    ok = sixel_indexed_frame_take_gpu(&image, &request, f.allocator,
            (unsigned int)wire.count + 1U) == SIXEL_BAD_ARGUMENT &&
        image == NULL && request.indexes == f.image->indexes;
end:
    indexed_fixture_destroy(&f);
    return ok ? 0 : 1;
}
