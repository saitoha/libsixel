/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include <stdlib.h>
#include <string.h>
#include "component_common.h"
#include "src/lookup-policy-device.h"
#include "src/lookup-policy-ordered-metal-8bit.h"

typedef struct fixture_buffer {
    sixel_gpu_buffer_interface_t iface;
    size_t bytes;
    unsigned int refs;
} fixture_buffer_t;

static void
fixture_buffer_ref(sixel_gpu_buffer_interface_t *self)
{
    ++((fixture_buffer_t *)self)->refs;
}

static void
fixture_buffer_unref(sixel_gpu_buffer_interface_t *self)
{
    if (--((fixture_buffer_t *)self)->refs == 0) free(self);
}

static size_t
fixture_buffer_size(sixel_gpu_buffer_interface_t const *self)
{
    return ((fixture_buffer_t const *)self)->bytes;
}

static sixel_gpu_buffer_vtbl_t const fixture_buffer_vtbl = {
    fixture_buffer_ref, fixture_buffer_unref, fixture_buffer_size, NULL
};

static void
fixture_device_ref(sixel_gpu_device_interface_t *self)
{
    (void)self;
}

static char const *
fixture_format(sixel_gpu_device_interface_t const *self)
{
    (void)self;
    return "metal.lookup-rgb8.v1";
}

static SIXELSTATUS
fixture_allocate(sixel_gpu_device_interface_t *self, size_t bytes,
    sixel_gpu_buffer_interface_t **result)
{
    fixture_buffer_t *buffer;

    (void)self;
    buffer = calloc(1, sizeof(*buffer));
    if (buffer == NULL) return SIXEL_BAD_ALLOCATION;
    buffer->iface.vtbl = &fixture_buffer_vtbl;
    buffer->bytes = bytes;
    buffer->refs = 1;
    *result = &buffer->iface;
    return SIXEL_OK;
}

static sixel_gpu_device_vtbl_t const fixture_device_vtbl = {
    fixture_device_ref, fixture_device_ref, fixture_format, fixture_allocate
};

/* NONE providers are built per backend. Use a matching mock device so
 * their cache contract can be checked without physical GPU access. */
static char const *
fixture_none_format(sixel_gpu_device_interface_t const *self)
{
    (void)self;
#if defined(HAVE_METAL)
    return "metal.lookup-rgb8.v1";
#elif defined(HAVE_VULKAN)
    return "vulkan.lookup-rgb8.v1";
#elif defined(HAVE_WEBGPU)
    return "webgpu.lookup-rgb8.v1";
#else
    return NULL;
#endif
}

static sixel_gpu_device_vtbl_t const fixture_none_device_vtbl = {
    fixture_device_ref, fixture_device_ref, fixture_none_format,
    fixture_allocate
};

int
gpu_component_set_palette(gpu_component_fixture_t *fixture, unsigned char r)
{
    unsigned char colors[6];
    sixel_palette_entries_request_t entries;

    memset(colors, 0, sizeof(colors));
    colors[0] = r;
    colors[3] = 255;
    entries.entries = colors;
    entries.colors = 2;
    entries.depth = 3;
    return fixture->palette->vtbl->init_entries(fixture->palette, &entries)
        == SIXEL_OK;
}

int
gpu_component_select(gpu_component_fixture_t *fixture, int kind,
    sixel_gpu_device_interface_t *device)
{
    void *object;
    sixel_lookup_policy_configuration_t configuration;
    static int const policies[] = {
        SIXEL_LUT_POLICY_VPTREE, SIXEL_LUT_POLICY_ORDERED,
        SIXEL_LUT_POLICY_RBC, SIXEL_LUT_POLICY_MAHALANOBIS,
        SIXEL_LUT_POLICY_CERTLUT, SIXEL_LUT_POLICY_NONE,
        SIXEL_LUT_POLICY_DELAUNAY, SIXEL_LUT_POLICY_EYTZINGER,
        SIXEL_LUT_POLICY_GRIDLUT, SIXEL_LUT_POLICY_BLOCKCULL,
        SIXEL_LUT_POLICY_5BIT, SIXEL_LUT_POLICY_6BIT,
        SIXEL_LUT_POLICY_FHEDT
    };
    SIXELSTATUS status;

    memset(fixture, 0, sizeof(*fixture));
    fixture->device.vtbl = fixture->other_device.vtbl = &fixture_device_vtbl;
    if (sixel_allocator_new(&fixture->allocator, NULL, NULL, NULL, NULL)
            != SIXEL_OK) return 0;
    object = NULL;
    if (sixel_palette_factory_new(fixture->allocator, &object) != SIXEL_OK) {
        return 0;
    }
    fixture->palette = object;
    if (!gpu_component_set_palette(fixture, 17)) return 0;
    if (kind < 0 || (size_t)kind >= sizeof(policies) / sizeof(*policies))
        return 0;
    memset(&configuration, 0, sizeof(configuration));
    configuration.kind = policies[kind];
    if (configuration.kind == SIXEL_LUT_POLICY_NONE) {
        fixture->device.vtbl = &fixture_none_device_vtbl;
        fixture->other_device.vtbl = &fixture_none_device_vtbl;
    }
    configuration.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    configuration.fhedt_resolution = 64;
    configuration.fhedt_refine = 1;
    configuration.fhedt_weights[0] = configuration.fhedt_weights[1] =
        configuration.fhedt_weights[2] = 1.0;
    if (configuration.kind == SIXEL_LUT_POLICY_ORDERED) {
        /* Cache tests use the portable provider with a mock Metal device. */
        status = sixel_lookup_policy_ordered_metal_8bit_new(
            fixture->allocator, &object);
        if (status == SIXEL_OK) fixture->provider = object;
    } else {
        status = sixel_gpu_lookup_select(fixture->allocator, &configuration,
            device != NULL ? device : &fixture->device, &fixture->provider);
    }
    if (status != SIXEL_OK) return 0;
    fixture->request.working_palette = fixture->palette;
    fixture->request.ncolors = 2;
    fixture->request.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    fixture->request.colorspace = SIXEL_COLORSPACE_SRGB;
    return 1;
}

int
gpu_component_open(gpu_component_fixture_t *fixture, int kind)
{
    if (!gpu_component_select(fixture, kind, NULL)) return 0;
    return fixture->provider->vtbl->prepare(fixture->provider,
        &fixture->request, &fixture->device, &fixture->plan) == SIXEL_OK;
}

void
gpu_component_close(gpu_component_fixture_t *fixture)
{
    if (fixture->second != NULL) {
        (void)fixture->second->vtbl->finish(fixture->second, SIXEL_RUNTIME_ERROR);
        fixture->second->vtbl->unref(fixture->second);
    }
    if (fixture->binding != NULL) {
        (void)fixture->binding->vtbl->finish(fixture->binding,
            SIXEL_RUNTIME_ERROR);
        fixture->binding->vtbl->unref(fixture->binding);
    }
    if (fixture->other != NULL) fixture->other->vtbl->unref(fixture->other);
    if (fixture->plan != NULL) fixture->plan->vtbl->unref(fixture->plan);
    if (fixture->provider != NULL) {
        fixture->provider->vtbl->unref(fixture->provider);
    }
    if (fixture->palette != NULL) fixture->palette->vtbl->unref(fixture->palette);
    sixel_allocator_unref(fixture->allocator);
}
