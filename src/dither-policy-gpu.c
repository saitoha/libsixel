/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <string.h>

#include "dither-policy-gpu.h"
#include "dither-policy-none-metal-8bit.h"
#include "dither-policy-none-vulkan-8bit.h"
#include "dither-policy-none-webgpu-8bit.h"
#include "dither-policy-a-dither-gpu.h"
#include "dither-policy-x-dither-gpu.h"
#include "dither-policy-bluenoise-gpu.h"
#include "factory.h"

/* Dither configuration can precede device acquisition. That caller uses
 * the same build-selected backend as the synchronous byte executor. */
static char const *
sixel_gpu_dither_none_byte_class(sixel_gpu_device_interface_t const *device)
{
    char const *format;

    if (device == NULL) {
#if defined(HAVE_METAL)
        return "dither/none.metal.8bit";
#elif defined(HAVE_WEBGPU)
        return "dither/none.webgpu.8bit";
#elif defined(HAVE_VULKAN)
        return "dither/none.vulkan.8bit";
#else
        return NULL;
#endif
    }
    format = device->vtbl->program_format(device);
    if (format == NULL) return NULL;
#if defined(HAVE_METAL)
    if (strcmp(format, "metal.lookup-rgb8.v1") == 0)
        return "dither/none.metal.8bit";
#endif
#if defined(HAVE_VULKAN)
    if (strcmp(format, "vulkan.lookup-rgb8.v1") == 0)
        return "dither/none.vulkan.8bit";
#endif
#if defined(HAVE_WEBGPU)
    if (strcmp(format, "webgpu.lookup-rgb8.v1") == 0)
        return "dither/none.webgpu.8bit";
#endif
    return NULL;
}

/* Selection belongs to this composition root, never the native executor. */
static struct {
    int method;
    sixel_gpu_dither_program_t const *program;
    SIXELSTATUS (*create)(sixel_allocator_t *, void **);
} const byte_dithers[] = {
    { SIXEL_DIFFUSE_A_DITHER, &sixel_dither_a_dither_gpu_program,
      sixel_dither_policy_a_dither_gpu_new },
    { SIXEL_DIFFUSE_X_DITHER, &sixel_dither_x_dither_gpu_program,
      sixel_dither_policy_x_dither_gpu_new },
    { SIXEL_DIFFUSE_BLUENOISE_DITHER, &sixel_dither_bluenoise_gpu_program,
      sixel_dither_policy_bluenoise_gpu_new },
};

sixel_gpu_dither_program_t const *
sixel_gpu_dither_byte_program(int method)
{
    size_t i;

    if (method == SIXEL_DIFFUSE_NONE) {
#if defined(HAVE_METAL)
        return &sixel_dither_none_metal_8bit_program;
#elif defined(HAVE_WEBGPU)
        return &sixel_dither_none_webgpu_8bit_program;
#elif defined(HAVE_VULKAN)
        return &sixel_dither_none_vulkan_8bit_program;
#else
        return NULL;
#endif
    }
    for (i = 0; i < sizeof(byte_dithers) / sizeof(*byte_dithers); ++i)
        if (byte_dithers[i].method == method) return byte_dithers[i].program;
    return NULL;
}

SIXELSTATUS
sixel_gpu_dither_byte_create(sixel_allocator_t *allocator, int method,
    sixel_gpu_device_interface_t const *device,
    sixel_gpu_dither_preparer_interface_t **result)
{
    char const *class_name;
    sixel_factory_t *factory;
    void *service;
    void *object;
    SIXELSTATUS status;
    size_t i;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    if (method == SIXEL_DIFFUSE_NONE) {
        class_name = sixel_gpu_dither_none_byte_class(device);
        if (class_name == NULL) return SIXEL_FEATURE_ERROR;
        status = sixel_factory_get_default(&service);
        if (status != SIXEL_OK) return status;
        factory = service;
        status = factory->vtbl->create(factory, class_name, allocator,
            &object);
        factory->vtbl->unref(factory);
        if (status == SIXEL_OK) *result = object;
        return status;
    }
    for (i = 0; i < sizeof(byte_dithers) / sizeof(*byte_dithers); ++i)
        if (byte_dithers[i].method == method)
            return byte_dithers[i].create(allocator, (void **)result);
    return SIXEL_FEATURE_ERROR;
}

SIXELSTATUS
sixel_gpu_dither_compat_prepare(sixel_allocator_t *allocator,
    sixel_dither_policy_prepare_request_t const *configuration,
    sixel_gpu_dither_prepare_request_t const *request,
    sixel_gpu_dither_plan_interface_t **result)
{
    sixel_gpu_dither_preparer_interface_t *preparer;
    SIXELSTATUS status;

    if (result == NULL || configuration == NULL || request == NULL)
        return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    status = sixel_gpu_dither_byte_create(allocator,
        configuration->options.method_for_diffuse, request->device, &preparer);
    if (status != SIXEL_OK) return status;
    status = preparer->vtbl->configure(preparer, configuration);
    if (status == SIXEL_OK)
        status = preparer->vtbl->prepare(preparer, request, result);
    preparer->vtbl->unref(preparer);
    return status;
}
