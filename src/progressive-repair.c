/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <limits.h>
#include <math.h>
#include <string.h>
#include "progressive-repair.h"
#include "factory.h"

/* The result array of the IDL struct must hold the documented maximum. */
typedef char repair_sample_capacity_check[
    sizeof(((sixel_repair_gpu_result_t *)0)->samples) /
    sizeof(sixel_repair_gpu_sample_t) == SIXEL_REPAIR_GPU_SAMPLE_MAX ? 1 : -1];

struct sixel_repair_gpu {
    sixel_allocator_t *allocator;
    sixel_repair_gpu_backend_interface_t *backend;
    sixel_repair_gpu_lookup_scratch_t *lookup_scratch;
};

/* The build's repair class: Metal when built, Vulkan otherwise. */
static char const *
repair_gpu_class(void)
{
#if defined(HAVE_METAL)
    return "progressive/repair.metal.float32";
#elif defined(HAVE_VULKAN)
    return "progressive/repair.vulkan.float32";
#else
    return NULL;
#endif
}

/* The component is created on first use, so a cache never touches a device
 * before a scan or lookup is admitted. */
static SIXELSTATUS
repair_gpu_backend_get(sixel_repair_gpu_t *cache)
{
    SIXELSTATUS status;
    sixel_factory_t *factory;
    char const *name;
    void *service;

    if (cache->backend != NULL) return SIXEL_OK;
    name = repair_gpu_class();
    if (name == NULL) return SIXEL_FEATURE_ERROR;
    service = NULL;
    status = sixel_components_getservice("services/factory", &service);
    if (SIXEL_FAILED(status)) return SIXEL_FEATURE_ERROR;
    factory = (sixel_factory_t *)service;
    status = factory->vtbl->create(factory, name, cache->allocator,
        (void **)&cache->backend);
    factory->vtbl->unref(factory);
    return SIXEL_FAILED(status) ? SIXEL_FEATURE_ERROR : SIXEL_OK;
}

SIXELSTATUS
sixel_repair_gpu_new(sixel_repair_gpu_t **cache,
    sixel_allocator_t *allocator)
{
    SIXELSTATUS status;

    if (cache == NULL) return SIXEL_BAD_ARGUMENT;
    *cache = NULL;
    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (status != SIXEL_OK) return status;
    } else {
        sixel_allocator_ref(allocator);
    }
    *cache = sixel_allocator_calloc(allocator, 1, sizeof(**cache));
    if (*cache == NULL) {
        sixel_allocator_unref(allocator);
        return SIXEL_BAD_ALLOCATION;
    }
    (*cache)->allocator = allocator;
    return SIXEL_OK;
}

void
sixel_repair_gpu_evict(sixel_repair_gpu_t *cache)
{
    if (cache == NULL) return;
    if (cache->backend != NULL) {
        cache->backend->vtbl->unref(cache->backend);
    }
    cache->backend = NULL;
}

void
sixel_repair_gpu_free(sixel_repair_gpu_t *cache)
{
    sixel_allocator_t *allocator;

    if (cache == NULL) return;
    allocator = cache->allocator;
    sixel_repair_gpu_evict(cache);
    sixel_allocator_free(allocator, cache->lookup_scratch);
    sixel_allocator_free(allocator, cache);
    sixel_allocator_unref(allocator);
}

sixel_repair_gpu_lookup_scratch_t *
sixel_repair_gpu_lookup_scratch(sixel_repair_gpu_t *cache)
{
    if (cache->lookup_scratch == NULL) {
        cache->lookup_scratch = sixel_allocator_malloc(cache->allocator,
            sizeof(*cache->lookup_scratch));
    }
    return cache->lookup_scratch;
}

size_t
sixel_repair_gpu_project_capacity(uint64_t population, unsigned int total,
    uint64_t offset, unsigned int first, unsigned int capacity)
{
    uint64_t begin, end, rank, step, remainder;
    unsigned int ordinal;

    if (!total || first > total || population < total ||
            population > SIZE_MAX || offset > population)
        return 0u;
    if (capacity >= total - first)
        return SIZE_MAX;
    /* Find the first omitted rank. The shader uses this same quotient and
     * remainder form to stay within range even for large populations. */
    ordinal = first + capacity;
    step = population / total;
    remainder = population % total;
    begin = ordinal * step + ordinal * remainder / total;
    end = (ordinal + 1u) * step + (ordinal + 1u) * remainder / total;
    rank = begin + (end - begin - 1u) / 2u;
    return rank > offset ? (size_t)(rank - offset) : 0u;
}

static int
sixel_repair_gpu_request_valid(sixel_repair_gpu_request_t const *request)
{
    sixel_repair_gpu_view_t const *view;
    size_t i, capacity, eligible;

    if (request == NULL) return 0;
    view = &request->view;
    if (request->policy < SIXEL_GPU_POLICY_OFF ||
            request->policy > SIXEL_GPU_POLICY_OFFLOAD ||
            view->source == NULL ||
            (!request->canonical_mask && view->retained == NULL) ||
            view->domain == NULL || view->valid == NULL ||
            view->width <= 0 || view->height <= 0 ||
            view->plane_width <= 0 || view->plane_height <= 0 ||
            view->width > view->plane_width ||
            view->height > view->plane_height ||
            view->origin_x < 0 || view->origin_y < 0 ||
            view->origin_x > view->plane_width - view->width ||
            view->origin_y > view->plane_height - view->height ||
            (size_t)view->width > SIZE_MAX / (size_t)view->height ||
            view->count != (size_t)view->width * view->height ||
            view->count > SIZE_MAX / (6 * sizeof(float) + 2) ||
            request->count == 0 ||
            request->count > SIXEL_REPAIR_GPU_BATCH_MAX ||
            request->sample_limit > SIXEL_REPAIR_GPU_SAMPLE_MAX ||
            !isfinite(request->stop_squared) || request->stop_squared < 0 ||
            !isfinite(request->selection_squared) ||
            request->selection_squared < 0 ||
            (request->preselected != 0 && request->preselected != 1) ||
            (request->preselected && request->filter == NULL) ||
            (request->canonical_mask && (!request->preselected ||
                request->sample_total == 0))) {
        return 0;
    }
#if !defined(HAVE_METAL)
    if (request->canonical_mask) return 0;
#endif
    if (request->positions == NULL) {
        if (request->first > view->count ||
                request->count > view->count - request->first)
            return 0;
    } else {
        if (request->first != 0 || request->count > view->count)
            return 0;
        for (i = 0; i < request->count; ++i) {
            if (request->positions[i] >= view->count ||
                    (i && request->positions[i] <= request->positions[i - 1]))
                return 0;
        }
    }
    if (request->sample_total != 0) {
        if (!request->preselected || request->sample_total > 65536 ||
                request->sample_total > request->sample_population ||
                request->sample_population > view->count ||
                request->sample_offset > request->sample_population ||
                request->sample_first > request->sample_total ||
                request->sample_limit == 0)
            return 0;
        capacity = sixel_repair_gpu_project_capacity(
            request->sample_population, request->sample_total,
            request->sample_offset, request->sample_first,
            request->sample_limit);
        if (request->count > capacity) {
            /* The supplied mask bounds the eligible count even when the
             * view's domain or valid plane removes additional positions. */
            eligible = 0u;
            for (i = 0; i < request->count; ++i) {
                if (request->filter[i] && ++eligible > capacity)
                    return 0;
            }
        }
    }
    return 1;
}

SIXELSTATUS
sixel_repair_gpu_scan(sixel_repair_gpu_t *cache,
    sixel_repair_gpu_request_t const *request,
    sixel_repair_gpu_result_t *result)
{
    SIXELSTATUS status;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    memset(result, 0, sizeof(*result));
    if (cache == NULL || !sixel_repair_gpu_request_valid(request)) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->policy == SIXEL_GPU_POLICY_OFF ||
            (request->policy == SIXEL_GPU_POLICY_AUTO &&
             request->count < request->auto_threshold)) {
        return SIXEL_FALSE;
    }
    status = repair_gpu_backend_get(cache);
    if (status == SIXEL_OK) {
        status = cache->backend->vtbl->scan(cache->backend, request, result);
    }
    if (status == SIXEL_OK) return status;
    /* A failed batch never publishes partial samples or reusable GPU state.
     * AUTO and OFFLOAD may continue on the CPU; FORCE preserves the
     * backend error. */
    sixel_repair_gpu_evict(cache);
    memset(result, 0, sizeof(*result));
    return request->policy != SIXEL_GPU_POLICY_FORCE ? SIXEL_FALSE : status;
}

SIXELSTATUS
sixel_repair_gpu_lookup(sixel_repair_gpu_t *cache,
    sixel_repair_gpu_lookup_t const *request,
    sixel_repair_gpu_match_t *matches)
{
    SIXELSTATUS status;

    if (cache == NULL || request == NULL || matches == NULL ||
            request->queries == NULL || request->palette == NULL ||
            request->count == 0 ||
            request->count > SIXEL_REPAIR_GPU_BATCH_MAX ||
            request->colors == 0 || request->colors > 255 ||
            request->policy < SIXEL_GPU_POLICY_OFF ||
            request->policy > SIXEL_GPU_POLICY_OFFLOAD) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->policy == SIXEL_GPU_POLICY_OFF) return SIXEL_FALSE;
    status = repair_gpu_backend_get(cache);
    if (status == SIXEL_OK) {
        status = cache->backend->vtbl->lookup(cache->backend, request,
            matches);
    }
    if (status == SIXEL_OK) return status;
    sixel_repair_gpu_evict(cache);
    return request->policy != SIXEL_GPU_POLICY_FORCE ? SIXEL_FALSE : status;
}
