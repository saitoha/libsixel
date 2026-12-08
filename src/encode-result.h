/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_ENCODE_RESULT_H
#define LIBSIXEL_ENCODE_RESULT_H

#include <6cells.h>
#include "sixel_atomic.h"

/* Private producer access. Published rows are immutable; only the sole
 * producer can fill storage before publication. Consumers retain the owner. */
struct sixel_indexed_frame {
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_indexed_frame_description_t description;
    sixel_encode_identity_t identity;
    sixel_index_t *indexes;
    unsigned char *skip;
    size_t pixels;
    sixel_atomic_i32_t rows;
    sixel_atomic_i32_t state;
    sixel_retained_update_t *update; /* Pinned by each active resource user. */
    sixel_atomic_u32_t users;
    /* Optional shared GPU storage behind indexes and skip. Producers and
     * consumers on the same device bind it instead of copying the planes. */
    sixel_gpu_device_interface_t *gpu_device;
    sixel_gpu_buffer_interface_t *gpu_indexes;
    sixel_gpu_buffer_interface_t *gpu_skip;
    /* Optional device-only copy of indexes, requested by a consumer that
     * binds it in place. A GPU producer may leave it as the only current
     * copy; read indexes on the host only after sync_indexes. */
    sixel_gpu_buffer_interface_t *device_indexes;
};

struct sixel_stream_receipt {
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_encode_identity_t identity;
};

/* Like sixel_indexed_frame_new, but places indexes and skip in shared
 * buffers of device when it can allocate them; otherwise uses allocator. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_new_on_device(sixel_indexed_frame_t **result,
    sixel_indexed_frame_description_t const *description,
    sixel_allocator_t *allocator, sixel_gpu_device_interface_t *device);
/* Ask the producer to keep indexes on the device, before it runs. Only
 * thread-disabled WebGPU builds have such a producer; elsewhere, and when
 * the device declines, this leaves the frame unchanged. */
SIXEL_INTERNAL_API void
sixel_indexed_frame_request_device_indexes(sixel_indexed_frame_t *image);
/* Make the host indexes current: a no-op unless the producer left them on
 * the device only. Fails when the deferred device result was invalid. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_sync_indexes(sixel_indexed_frame_t *image);
SIXEL_INTERNAL_API void
sixel_indexed_frame_acquire_user(sixel_indexed_frame_t *image);
SIXEL_INTERNAL_API void
sixel_indexed_frame_release_user(sixel_indexed_frame_t *image);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_publish(sixel_indexed_frame_t *image, int rows);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_publish_applied(sixel_indexed_frame_t *image, int rows);
/* Adopt an opaque raster written by a completed fixed GPU kernel. Every
 * index must be below gpu_colors, the count used by the producer. Take
 * checks the storage and wire palette count before transferring ownership. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_take_gpu(sixel_indexed_frame_t **result,
    sixel_indexed_frame_take_request_t *request, sixel_allocator_t *allocator,
    unsigned int gpu_colors);
/* Only the fixed GPU kernel may use this publication: it already restricts
 * every painted index and writes canonical final skip codes. Imported or
 * pluggable-policy output must use the validating publication path. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_publish_gpu(sixel_indexed_frame_t *image);
/* Only completed ranges validated by the fixed GPU consumer qualify. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_publish_gpu_rows(sixel_indexed_frame_t *image, int rows);
SIXEL_INTERNAL_API void
sixel_indexed_frame_fail(sixel_indexed_frame_t *image);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_indexed_frame_complete(sixel_indexed_frame_t *image);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_stream_receipt_new(sixel_stream_receipt_t **result,
    sixel_encode_identity_t const *identity, sixel_allocator_t *allocator);

/* Internal deterministic GPU failure seam: 1 before dispatch, 2 after drain. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_retained_plane_test_gpu_fault(sixel_retained_plane_interface_t *plane,
    int fault);

/* @classid image/retained-plane */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_retained_plane_factory_new(sixel_allocator_t *allocator, void **object);

/* @classid processing/palette-apply */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_palette_apply_factory_new(sixel_allocator_t *allocator, void **object);

/* Rebind read aliases while the legacy encoder operation gate is held.
 * The next plane operation may replace storage; writes still require map. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_retained_plane_legacy_rebind(sixel_retained_plane_interface_t *self,
    unsigned char **rgb, unsigned char **valid);

#if defined(HAVE_METAL)
/* Commit a legacy indexed result in the wire plane, after output succeeds. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_retained_plane_legacy_metal(sixel_retained_plane_interface_t *self,
    sixel_indexed_frame_description_t const *description,
    unsigned char const *indexes, unsigned char const *skip,
    unsigned char const *wire, sixel_retained_update_stats_t *stats);
#endif

/* Only the serialized legacy adapter may use this paired mutable borrow. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_retained_plane_legacy_map(sixel_retained_plane_interface_t *self,
    unsigned char **rgb, unsigned char **valid);
SIXEL_INTERNAL_API void
sixel_retained_plane_legacy_unmap(sixel_retained_plane_interface_t *self);

#endif
