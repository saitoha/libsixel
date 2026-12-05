/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_GRIDLUT_WEBGPU_8BIT_H
#define LIBSIXEL_LOOKUP_POLICY_GRIDLUT_WEBGPU_8BIT_H
#include <sixel.h>
#include <6cells.h>

/* @classid lookup/gridlut.webgpu.8bit if HAVE_WEBGPU */
SIXELSTATUS sixel_lookup_policy_gridlut_webgpu_8bit_new(sixel_allocator_t *,
    void **);
#endif
