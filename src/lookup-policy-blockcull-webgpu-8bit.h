/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_BLOCKCULL_WEBGPU_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_BLOCKCULL_WEBGPU_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/blockcull.webgpu.8bit if HAVE_WEBGPU */
SIXELSTATUS sixel_lookup_policy_blockcull_webgpu_8bit_new(sixel_allocator_t *,
    void **);
#endif
