/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdio.h>
#include <string.h>

#include "dither-policy-device.h"
#include "factory.h"
#include "dither-policy-none-metal-8bit.h"
#include "dither-policy-a-dither-metal-8bit.h"
#include "dither-policy-x-dither-metal-8bit.h"
#include "dither-policy-bluenoise-metal-8bit.h"
#include "dither-policy-none-vulkan-8bit.h"
#include "dither-policy-a-dither-vulkan-8bit.h"
#include "dither-policy-x-dither-vulkan-8bit.h"
#include "dither-policy-bluenoise-vulkan-8bit.h"
#include "dither-policy-none-webgpu-8bit.h"
#include "dither-policy-a-dither-webgpu-8bit.h"
#include "dither-policy-x-dither-webgpu-8bit.h"
#include "dither-policy-bluenoise-webgpu-8bit.h"

/* Configuration can precede device acquisition. Use the same backend
 * preference as the synchronous palette executor when no device is given. */
static char const *
sixel_gpu_dither_byte_backend(sixel_gpu_device_interface_t const *device)
{
    char const *format;

    if (device == NULL) {
#if defined(HAVE_METAL)
        return "metal";
#elif defined(HAVE_WEBGPU)
        return "webgpu";
#elif defined(HAVE_VULKAN)
        return "vulkan";
#else
        /* The portable Metal configurators also validate requests in
         * CPU-only builds. No native executor is selected here. */
        return "metal";
#endif
    }
    format = device->vtbl->program_format(device);
    if (format == NULL) return NULL;
#if defined(HAVE_METAL)
    if (strcmp(format, "metal.lookup-rgb8.v1") == 0) return "metal";
#endif
#if defined(HAVE_VULKAN)
    if (strcmp(format, "vulkan.lookup-rgb8.v1") == 0) return "vulkan";
#endif
#if defined(HAVE_WEBGPU)
    if (strcmp(format, "webgpu.lookup-rgb8.v1") == 0) return "webgpu";
#endif
    return NULL;
}

char const *
sixel_gpu_dither_byte_class(int method,
    sixel_gpu_device_interface_t const *device, char *class_name,
    size_t class_name_size)
{
    char const *backend;
    char const *policy;
    int length;

    backend = sixel_gpu_dither_byte_backend(device);
    if (backend == NULL) return NULL;
    switch (method) {
    case SIXEL_DIFFUSE_NONE: policy = "none"; break;
    case SIXEL_DIFFUSE_A_DITHER: policy = "a_dither"; break;
    case SIXEL_DIFFUSE_X_DITHER: policy = "x_dither"; break;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER: policy = "bluenoise"; break;
    case SIXEL_DIFFUSE_FS: policy = "fs"; break;
    case SIXEL_DIFFUSE_ATKINSON: policy = "atkinson"; break;
    case SIXEL_DIFFUSE_JAJUNI: policy = "jajuni"; break;
    case SIXEL_DIFFUSE_STUCKI: policy = "stucki"; break;
    case SIXEL_DIFFUSE_BURKES: policy = "burkes"; break;
    case SIXEL_DIFFUSE_SIERRA1: policy = "sierra1"; break;
    case SIXEL_DIFFUSE_SIERRA2: policy = "sierra2"; break;
    case SIXEL_DIFFUSE_SIERRA3: policy = "sierra3"; break;
    case SIXEL_DIFFUSE_LSO2: policy = "lso2"; break;
    default: return NULL;
    }
    length = snprintf(class_name, class_name_size, "dither/%s.%s.8bit",
        policy, backend);
    if (length < 0 || (size_t)length >= class_name_size) return NULL;
    return class_name;
}

sixel_gpu_dither_program_t const *
sixel_gpu_dither_byte_program(int method)
{
#if defined(HAVE_METAL)
    switch (method) {
    case SIXEL_DIFFUSE_NONE:
        return &sixel_dither_none_metal_8bit_program;
    case SIXEL_DIFFUSE_A_DITHER:
        return &sixel_dither_a_dither_metal_8bit_program;
    case SIXEL_DIFFUSE_X_DITHER:
        return &sixel_dither_x_dither_metal_8bit_program;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return &sixel_dither_bluenoise_metal_8bit_program;
    default: break;
    }
#elif defined(HAVE_WEBGPU)
    switch (method) {
    case SIXEL_DIFFUSE_NONE:
        return &sixel_dither_none_webgpu_8bit_program;
    case SIXEL_DIFFUSE_A_DITHER:
        return &sixel_dither_a_dither_webgpu_8bit_program;
    case SIXEL_DIFFUSE_X_DITHER:
        return &sixel_dither_x_dither_webgpu_8bit_program;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return &sixel_dither_bluenoise_webgpu_8bit_program;
    default: break;
    }
#elif defined(HAVE_VULKAN)
    switch (method) {
    case SIXEL_DIFFUSE_NONE:
        return &sixel_dither_none_vulkan_8bit_program;
    case SIXEL_DIFFUSE_A_DITHER:
        return &sixel_dither_a_dither_vulkan_8bit_program;
    case SIXEL_DIFFUSE_X_DITHER:
        return &sixel_dither_x_dither_vulkan_8bit_program;
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return &sixel_dither_bluenoise_vulkan_8bit_program;
    default: break;
    }
#else
    (void)method;
#endif
    return NULL;
}

SIXELSTATUS
sixel_gpu_dither_byte_create(sixel_allocator_t *allocator, int method,
    sixel_gpu_device_interface_t const *device,
    sixel_gpu_dither_preparer_interface_t **result)
{
    char class_name[48];
    sixel_factory_t *factory;
    void *service;
    void *object;
    SIXELSTATUS status;

    if (result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    if (sixel_gpu_dither_byte_class(method, device, class_name,
            sizeof(class_name)) == NULL ||
            !sixel_factory_has_class(class_name))
        return SIXEL_FEATURE_ERROR;
    status = sixel_factory_get_default(&service);
    if (status != SIXEL_OK) return status;
    factory = service;
    status = factory->vtbl->create(factory, class_name, allocator, &object);
    factory->vtbl->unref(factory);
    if (status == SIXEL_OK) *result = object;
    return status;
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
    if (sixel_gpu_dither_byte_program(
            configuration->options.method_for_diffuse) == NULL)
        return SIXEL_FEATURE_ERROR;
    status = sixel_gpu_dither_byte_create(allocator,
        configuration->options.method_for_diffuse, request->device, &preparer);
    if (status != SIXEL_OK) return status;
    status = preparer->vtbl->configure(preparer, configuration);
    if (status == SIXEL_OK)
        status = preparer->vtbl->prepare(preparer, request, result);
    preparer->vtbl->unref(preparer);
    return status;
}
