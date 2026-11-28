/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <string.h>

#include "lookup-policy-none-gpu.h"
#include "sixel_atomic.h"
#include "threading.h"

static struct {
    char const *format;
    SIXELSTATUS (*create)(sixel_allocator_t *,
        sixel_gpu_lookup_preparer_interface_t **);
} const none_backends[] = {
    { "metal.lookup-rgb8.v1", sixel_gpu_lookup_none_metal_8bit_create },
#if defined(HAVE_VULKAN)
    { "vulkan.lookup-rgb8.v1", sixel_gpu_lookup_none_vulkan_8bit_create },
#endif
#if defined(HAVE_WEBGPU)
    { "webgpu.lookup-rgb8.v1", sixel_gpu_lookup_none_webgpu_8bit_create },
#endif
};

#define NONE_GPU_BACKEND_COUNT (sizeof(none_backends) / sizeof(*none_backends))

/* Keep the format-neutral factory entry for callers that obtain a device
 * after constructing a preparer. Each selected backend owns its own plans. */
typedef struct none_gpu_selector {
    sixel_gpu_lookup_preparer_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_mutex_t gate;
    sixel_gpu_lookup_preparer_interface_t *preparers[NONE_GPU_BACKEND_COUNT];
} none_gpu_selector_t;

static void
none_gpu_selector_ref(sixel_gpu_lookup_preparer_interface_t *self)
{
    none_gpu_selector_t *selector;

    selector = (none_gpu_selector_t *)self;
    (void)sixel_atomic_fetch_add_u32(&selector->ref, 1U);
}

static void
none_gpu_selector_unref(sixel_gpu_lookup_preparer_interface_t *self)
{
    none_gpu_selector_t *selector;
    sixel_gpu_lookup_preparer_interface_t *preparer;
    sixel_allocator_t *allocator;
    size_t i;

    selector = (none_gpu_selector_t *)self;
    if (sixel_atomic_fetch_sub_u32(&selector->ref, 1U) != 1U) {
        return;
    }
    allocator = selector->allocator;
    for (i = 0U; i < NONE_GPU_BACKEND_COUNT; ++i) {
        preparer = selector->preparers[i];
        if (preparer != NULL) {
            preparer->vtbl->unref(preparer);
        }
    }
    sixel_mutex_destroy(&selector->gate);
    sixel_allocator_free(allocator, selector);
    sixel_allocator_unref(allocator);
}

static SIXELSTATUS
none_gpu_selector_prepare(sixel_gpu_lookup_preparer_interface_t const *self,
    sixel_lookup_execution_request_t const *request,
    sixel_gpu_device_interface_t *device,
    sixel_gpu_lookup_plan_interface_t **result)
{
    none_gpu_selector_t *selector;
    sixel_gpu_lookup_preparer_interface_t *preparer;
    char const *format;
    size_t i;
    SIXELSTATUS status;

    if (request == NULL || device == NULL || result == NULL ||
            request->working_palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = NULL;
    format = device->vtbl->program_format(device);
    if (format == NULL) {
        return SIXEL_FEATURE_ERROR;
    }
    for (i = 0U; i < NONE_GPU_BACKEND_COUNT; ++i) {
        if (strcmp(format, none_backends[i].format) == 0) {
            break;
        }
    }
    if (i == NONE_GPU_BACKEND_COUNT) {
        return SIXEL_FEATURE_ERROR;
    }

    selector = (none_gpu_selector_t *)self;
    status = SIXEL_OK;
    sixel_mutex_lock(&selector->gate);
    if (selector->preparers[i] == NULL) {
        status = none_backends[i].create(selector->allocator,
            &selector->preparers[i]);
    }
    preparer = selector->preparers[i];
    sixel_mutex_unlock(&selector->gate);
    if (status != SIXEL_OK) {
        return status;
    }
    return preparer->vtbl->prepare(preparer, request, device, result);
}

static sixel_gpu_lookup_preparer_vtbl_t const none_gpu_selector_vtbl = {
    none_gpu_selector_ref, none_gpu_selector_unref, none_gpu_selector_prepare
};

SIXELSTATUS
sixel_gpu_lookup_none_create(sixel_allocator_t *allocator,
    sixel_gpu_lookup_preparer_interface_t **result)
{
    none_gpu_selector_t *selector;
#if SIXEL_ENABLE_THREADS
    SIXELSTATUS status;
#endif

    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = NULL;
    selector = sixel_allocator_calloc(allocator, 1, sizeof(*selector));
    if (selector == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
#if SIXEL_ENABLE_THREADS
    status = sixel_mutex_init(&selector->gate);
    if (SIXEL_FAILED(status)) {
        sixel_allocator_free(allocator, selector);
        return status;
    }
#endif
    selector->iface.vtbl = &none_gpu_selector_vtbl;
    selector->ref = 1U;
    selector->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &selector->iface;
    return SIXEL_OK;
}
