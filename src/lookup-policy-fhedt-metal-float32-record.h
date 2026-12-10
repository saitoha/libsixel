/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_FHEDT_METAL_FLOAT32_RECORD_H
#define LIBSIXEL_LOOKUP_POLICY_FHEDT_METAL_FLOAT32_RECORD_H
#if defined(HAVE_METAL)
#import <Metal/Metal.h>
#include <sixel.h>

/* Record signed FHEDT seeds and candidates in a private reusable workspace. */
SIXELSTATUS sixel_lookup_fhedt_metal_float32_record_workspace(
    id<MTLCommandBuffer>, id<MTLBuffer>, uint32_t, id<MTLBuffer>,
    id<MTLBuffer> *, int);
#endif
#endif
