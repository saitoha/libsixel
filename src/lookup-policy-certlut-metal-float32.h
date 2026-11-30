/* SPDX-License-Identifier: MIT */
#ifndef SIXEL_LOOKUP_POLICY_CERTLUT_METAL_FLOAT32_H
#define SIXEL_LOOKUP_POLICY_CERTLUT_METAL_FLOAT32_H

#include <6cells.h>

#if defined(HAVE_METAL)
/* @classid lookup/certlut.metal.float32 if HAVE_METAL */
SIXELSTATUS sixel_lookup_policy_certlut_metal_float32_new(
    sixel_allocator_t *allocator, void **result);
void sixel_lookup_policy_certlut_metal_float32_prepare_async(void);
#endif
#endif
