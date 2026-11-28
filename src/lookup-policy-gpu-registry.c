/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <string.h>
#include "lookup-policy-gpu.h"
#include "factory.h"
#include "lookup-policy-delaunay-gpu.h"
#include "lookup-policy-ordered-gpu.h"
#include "lookup-policy-vptree-gpu.h"
#include "lookup-policy-rbc-gpu.h"
#include "lookup-policy-mahalanobis-gpu.h"
#include "lookup-policy-certlut-gpu.h"
#include "lookup-policy-eytzinger-gpu.h"
#include "lookup-policy-gridlut-gpu.h"
#include "lookup-policy-blockcull-gpu.h"
#include "lookup-policy-5bit-gpu.h"
#include "lookup-policy-6bit-gpu.h"
#include "lookup-policy-fhedt-gpu.h"

/* These tables hold providers with direct constructors. Each format mask
 * describes the programs available from that provider. */
#define GPU_METAL 1
#define GPU_VULKAN 2
#define GPU_WEBGPU 4
static struct {
    int kind;
    int formats;
    SIXELSTATUS (*create)(sixel_allocator_t *,
        sixel_gpu_lookup_preparer_interface_t **);
} const gpu_lookup_registrations[] = {
    { SIXEL_LUT_POLICY_DELAUNAY, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_delaunay_create },
    { SIXEL_LUT_POLICY_ORDERED, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_ordered_create },
    { SIXEL_LUT_POLICY_VPTREE, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_vptree_create },
    { SIXEL_LUT_POLICY_RBC, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_rbc_create },
    { SIXEL_LUT_POLICY_MAHALANOBIS, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_mahalanobis_create },
    { SIXEL_LUT_POLICY_CERTLUT, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_certlut_create },
    { SIXEL_LUT_POLICY_EYTZINGER, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_eytzinger_create },
    { SIXEL_LUT_POLICY_GRIDLUT, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_gridlut_create },
    { SIXEL_LUT_POLICY_BLOCKCULL, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_blockcull_create }
};

/* These providers retain their own resolved settings, without exposing
 * configuration-specific branches to dither or palette application. */
static struct {
    int kind;
    int formats;
    SIXELSTATUS (*create)(sixel_allocator_t *,
        sixel_lookup_policy_configuration_t const *,
        sixel_gpu_lookup_preparer_interface_t **);
} const gpu_configured_registrations[] = {
    { SIXEL_LUT_POLICY_5BIT, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_5bit_create },
    { SIXEL_LUT_POLICY_6BIT, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_6bit_create },
    { SIXEL_LUT_POLICY_FHEDT, GPU_METAL | GPU_VULKAN | GPU_WEBGPU,
      sixel_gpu_lookup_fhedt_create }
};

int
sixel_gpu_lookup_registered(int kind)
{
    size_t i;

    if (kind == SIXEL_LUT_POLICY_NONE) {
#if defined(HAVE_METAL) || defined(HAVE_VULKAN) || defined(HAVE_WEBGPU)
        return 1;
#else
        return 0;
#endif
    }
    for (i = 0; i < sizeof(gpu_lookup_registrations) /
            sizeof(*gpu_lookup_registrations); ++i) {
        if (gpu_lookup_registrations[i].kind == kind) return 1;
    }
    for (i = 0; i < sizeof(gpu_configured_registrations) /
            sizeof(*gpu_configured_registrations); ++i) {
        if (gpu_configured_registrations[i].kind == kind) return 1;
    }
    return 0;
}

static int
gpu_lookup_format(char const *program_format)
{
    if (program_format == NULL) return 0;
    return strcmp(program_format, "metal.lookup-rgb8.v1") == 0 ? GPU_METAL
        : strcmp(program_format, "vulkan.lookup-rgb8.v1") == 0 ? GPU_VULKAN
        : strcmp(program_format, "webgpu.lookup-rgb8.v1") == 0 ? GPU_WEBGPU
        : 0;
}

/* NONE providers own distinct programs, chosen by the device's byte ABI. */
static char const *
gpu_lookup_none_class(int format)
{
    switch (format) {
#if defined(HAVE_METAL)
    case GPU_METAL:
        return "lookup/none.metal.8bit";
#endif
#if defined(HAVE_VULKAN)
    case GPU_VULKAN:
        return "lookup/none.vulkan.8bit";
#endif
#if defined(HAVE_WEBGPU)
    case GPU_WEBGPU:
        return "lookup/none.webgpu.8bit";
#endif
    default:
        return NULL;
    }
}

int
sixel_gpu_lookup_has_program(int kind, char const *program_format)
{
    size_t i;
    int format;

    format = gpu_lookup_format(program_format);
    if (kind == SIXEL_LUT_POLICY_NONE)
        return gpu_lookup_none_class(format) != NULL;
    for (i = 0; i < sizeof(gpu_lookup_registrations) /
            sizeof(*gpu_lookup_registrations); ++i) {
        if (gpu_lookup_registrations[i].kind == kind &&
                (gpu_lookup_registrations[i].formats & format) != 0) return 1;
    }
    for (i = 0; i < sizeof(gpu_configured_registrations) /
            sizeof(*gpu_configured_registrations); ++i) {
        if (gpu_configured_registrations[i].kind == kind &&
                (gpu_configured_registrations[i].formats & format) != 0)
            return 1;
    }
    return 0;
}

SIXELSTATUS
sixel_gpu_lookup_select(sixel_allocator_t *allocator,
    sixel_lookup_policy_configuration_t const *configuration,
    sixel_gpu_device_interface_t const *device,
    sixel_gpu_lookup_preparer_interface_t **result)
{
    size_t i;
    int format;
    char const *class_name;
    sixel_factory_t *factory;
    void *service;
    void *object;
    SIXELSTATUS status;

    if (configuration == NULL || device == NULL || result == NULL)
        return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    format = gpu_lookup_format(device->vtbl->program_format(device));
    if (configuration->kind == SIXEL_LUT_POLICY_NONE) {
        class_name = gpu_lookup_none_class(format);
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
    for (i = 0; i < sizeof(gpu_lookup_registrations) /
            sizeof(*gpu_lookup_registrations); ++i) {
        if (gpu_lookup_registrations[i].kind == configuration->kind &&
                (gpu_lookup_registrations[i].formats & format) != 0) {
            return gpu_lookup_registrations[i].create(allocator, result);
        }
    }
    for (i = 0; i < sizeof(gpu_configured_registrations) /
            sizeof(*gpu_configured_registrations); ++i) {
        if (gpu_configured_registrations[i].kind == configuration->kind &&
                (gpu_configured_registrations[i].formats & format) != 0) {
            return gpu_configured_registrations[i].create(allocator,
                configuration, result);
        }
    }
    return SIXEL_FEATURE_ERROR;
}
