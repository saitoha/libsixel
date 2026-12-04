/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_LOOKUP_POLICY_MAHALANOBIS_GPU_H
#define LIBSIXEL_LOOKUP_POLICY_MAHALANOBIS_GPU_H
#include <sixel.h>
#include <6cells.h>
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_lookup_mahalanobis_create(
    sixel_allocator_t *, sixel_gpu_lookup_preparer_interface_t **);
#if defined(HAVE_METAL)
void sixel_lookup_mahalanobis_metal_8bit_prepare_async(int method);
#endif
#endif
