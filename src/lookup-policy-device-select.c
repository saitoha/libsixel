/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdio.h>
#include <string.h>
#include "factory.h"
#include "lookup-policy-device.h"

/* The device ABI supplies the backend. Class availability and construction
 * both come from the central factory. */
static char const *
gpu_lookup_class(int kind, char const *format, char *name, size_t size)
{
    char const *backend;
    char const *policy;
    int length;

    if (format == NULL) return NULL;
    if (strcmp(format, "metal.lookup-rgb8.v1") == 0) {
        backend = "metal";
    } else if (strcmp(format, "vulkan.lookup-rgb8.v1") == 0) {
        backend = "vulkan";
    } else if (strcmp(format, "webgpu.lookup-rgb8.v1") == 0) {
        backend = "webgpu";
    } else {
        return NULL;
    }
    switch (kind) {
    case SIXEL_LUT_POLICY_NONE: policy = "none"; break;
    case SIXEL_LUT_POLICY_5BIT: policy = "5bit"; break;
    case SIXEL_LUT_POLICY_6BIT: policy = "6bit"; break;
    case SIXEL_LUT_POLICY_CERTLUT: policy = "certlut"; break;
    case SIXEL_LUT_POLICY_FHEDT: policy = "fhedt"; break;
    case SIXEL_LUT_POLICY_EYTZINGER: policy = "eytzinger"; break;
    case SIXEL_LUT_POLICY_VPTREE: policy = "vptree"; break;
    case SIXEL_LUT_POLICY_RBC: policy = "rbc"; break;
    case SIXEL_LUT_POLICY_MAHALANOBIS: policy = "mahalanobis"; break;
    case SIXEL_LUT_POLICY_DELAUNAY: policy = "delaunay"; break;
    case SIXEL_LUT_POLICY_BLOCKCULL: policy = "blockcull"; break;
    case SIXEL_LUT_POLICY_GRIDLUT: policy = "gridlut"; break;
    case SIXEL_LUT_POLICY_ORDERED: policy = "ordered"; break;
    default: return NULL;
    }
    length = snprintf(name, size, "lookup/%s.%s.8bit", policy, backend);
    if (length < 0 || (size_t)length >= size) return NULL;
    return name;
}

int
sixel_gpu_lookup_has_program(int kind, char const *program_format)
{
    char name[48];

    return gpu_lookup_class(kind, program_format, name, sizeof(name)) != NULL &&
        sixel_factory_has_class(name);
}

int
sixel_gpu_lookup_registered(int kind)
{
    return sixel_gpu_lookup_has_program(kind, "metal.lookup-rgb8.v1") ||
        sixel_gpu_lookup_has_program(kind, "vulkan.lookup-rgb8.v1") ||
        sixel_gpu_lookup_has_program(kind, "webgpu.lookup-rgb8.v1");
}

SIXELSTATUS
sixel_gpu_lookup_select(sixel_allocator_t *allocator,
    sixel_lookup_policy_configuration_t const *configuration,
    sixel_gpu_device_interface_t const *device,
    sixel_gpu_lookup_preparer_interface_t **result)
{
    char name[48];
    sixel_factory_t *factory;
    sixel_gpu_lookup_preparer_interface_t *provider;
    void *service;
    void *object;
    SIXELSTATUS status;

    if (configuration == NULL || device == NULL || result == NULL)
        return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    if (gpu_lookup_class(configuration->kind,
            device->vtbl->program_format(device), name, sizeof(name)) == NULL ||
            !sixel_factory_has_class(name)) return SIXEL_FEATURE_ERROR;
    status = sixel_factory_get_default(&service);
    if (status != SIXEL_OK) return status;
    factory = service;
    status = factory->vtbl->create(factory, name, allocator, &object);
    factory->vtbl->unref(factory);
    if (status != SIXEL_OK) return status;
    provider = object;
    if (provider->vtbl->configure != NULL) {
        status = provider->vtbl->configure(provider, configuration);
        if (status != SIXEL_OK) {
            provider->vtbl->unref(provider);
            return status;
        }
    }
    *result = provider;
    return SIXEL_OK;
}
