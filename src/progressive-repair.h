/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_PROGRESSIVE_REPAIR_H
#define LIBSIXEL_PROGRESSIVE_REPAIR_H

#include <stddef.h>
#include <stdint.h>
#include <sixel.h>
#include <6cells.h>

#define SIXEL_REPAIR_GPU_BATCH_MAX 262144U
#define SIXEL_REPAIR_GPU_SAMPLE_MAX 128U

#if defined(HAVE_METAL)
# define SIXEL_REPAIR_GPU_SCAN_QUANTUM 65536U
# define SIXEL_REPAIR_GPU_LOOKUP_QUANTUM 65536U
#else
# define SIXEL_REPAIR_GPU_SCAN_QUANTUM SIXEL_REPAIR_GPU_SAMPLE_MAX
# define SIXEL_REPAIR_GPU_LOOKUP_QUANTUM 256U
#endif

typedef struct sixel_repair_gpu sixel_repair_gpu_t;

/* Immutable, canonical working-space triples, never RGB888 reinterpreted as
 * floats. Both planes cover the bound rectangle; absolute coordinates refer
 * to its origin in the retained surface. The owner changes the corresponding
 * revision whenever pixels or masks change. No device copy owns history. */
size_t
sixel_repair_gpu_project_capacity(uint64_t population, unsigned int total,
    uint64_t offset, unsigned int first, unsigned int capacity);

typedef struct sixel_repair_gpu_lookup_scratch {
    float queries[3u * SIXEL_REPAIR_GPU_LOOKUP_QUANTUM];
    size_t positions[SIXEL_REPAIR_GPU_LOOKUP_QUANTUM];
    sixel_repair_gpu_match_t matches[SIXEL_REPAIR_GPU_LOOKUP_QUANTUM];
} sixel_repair_gpu_lookup_scratch_t;

/* Optional storage for extended batches. It survives a device eviction
 * until the owner finishes with the corresponding host batch. */
sixel_repair_gpu_lookup_scratch_t *
sixel_repair_gpu_lookup_scratch(sixel_repair_gpu_t *cache);

/* Calls on one cache are serialized by its owner. A scan is synchronous and
 * bounded; cancellation/update checks belong between batches, never between
 * submission and completion. Eviction cannot change authoritative history. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_repair_gpu_new(sixel_repair_gpu_t **cache,
    sixel_allocator_t *allocator);
SIXEL_INTERNAL_API void
sixel_repair_gpu_free(sixel_repair_gpu_t *cache);
SIXEL_INTERNAL_API void
sixel_repair_gpu_evict(sixel_repair_gpu_t *cache);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_repair_gpu_scan(sixel_repair_gpu_t *cache,
    sixel_repair_gpu_request_t const *request,
    sixel_repair_gpu_result_t *result);
/* AUTO admission is decided for the complete selected population by the
 * owner, before splitting application into bounded batches. FALSE requests
 * CPU fallback; output matches remain untouched on every unsuccessful call. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_repair_gpu_lookup(sixel_repair_gpu_t *cache,
    sixel_repair_gpu_lookup_t const *request,
    sixel_repair_gpu_match_t *matches);

#endif
