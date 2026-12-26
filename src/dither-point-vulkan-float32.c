/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_VULKAN)
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "dither-common-pipeline.h"
#include "dither-point-vulkan-float32.h"
#include "dither-policy-bluenoise-cpu-8bit.h"
#include "gpu-compute-vulkan.h"
#include "loader-common.h"
#include "options.h"

/* Each method owns its pipeline. The submission gate protects the shared
 * staging space through the fence wait and the last host read. */
typedef struct {
    uint32_t count, colors, width;
    float strength;
} vk_point_params_t;

typedef struct {
    int method;
    char const *entry;
    sixel_vk_compute_t pipeline;
} vk_point_kernel_t;

static char const *const vk_point_source[] = {
#include "generated-vulkan/dither-point-vulkan-float32-shader.inc.h"
};
static sixel_vk_submission_t vk_point_submission =
    SIXEL_VK_SUBMISSION_INITIALIZER;
enum {
    POINT_PIXELS, POINT_PALETTE, POINT_PARAMS, POINT_RESULT, POINT_BLUE,
    POINT_BUFFERS
};
static sixel_vk_buffer_t vk_point_buffers[POINT_BUFFERS];

/* The fixed prefix matches the std430 BlueNoise block. The packed map
 * follows the weights on the GPU. The CPU reads the original map instead. */
typedef struct {
    uint32_t rgb, width, height, size;
    float tile[64 * 64], weights[256];
} vk_blue_table_t;

typedef struct {
    vk_blue_table_t table;
    unsigned char const *gradient;
} vk_blue_data_t;

static SIXELSTATUS
vk_blue_init(vk_blue_data_t *blue,
    sixel_gpu_bluenoise_rgbf32_request_t const *request)
{
    sixel_dither_policy_options_t const *options;
    vk_blue_table_t *table;
    float factor;
    int i;

    options = request->options;
    factor = options->bluenoise_gradient_factor;
    if (!isfinite(factor)) return SIXEL_BAD_ARGUMENT;
    if (options->bluenoise_size != 64) return SIXEL_FEATURE_ERROR;
    table = &blue->table;
    table->rgb = options->bluenoise_channel_rgb != 0;
    /* Fold both taps and the signed phase into one periodic tile. The
     * original float normalization must precede addition of the taps. */
    for (i = 0; i < 4096; ++i)
        table->tile[i] = sixel_bluenoise_sample(i % 64, i / 64,
            (unsigned int)options->bluenoise_phase_x,
            (unsigned int)options->bluenoise_phase_y, 0, 0);
    table->width = table->height = table->size = 0;
    if (factor <= 0.0f || !request->gradient || !request->gradient_size ||
            request->gradient_width <= 0 || request->gradient_height <= 0)
        return SIXEL_OK;
    /* The shader addresses gradient codes with a 32-bit linear index. */
    if ((uint32_t)request->gradient_width >
            UINT32_MAX / (uint32_t)request->gradient_height ||
            request->gradient_size > UINT32_MAX - sizeof(*table) - 3u)
        return SIXEL_BAD_ARGUMENT;
    table->width = (uint32_t)request->gradient_width;
    table->height = (uint32_t)request->gradient_height;
    table->size = (uint32_t)request->gradient_size;
    blue->gradient = request->gradient;
    /* Preserve CPU powf rounding without evaluating a power per pixel. */
    table->weights[0] = 1.0f;
    for (i = 1; i < 255; ++i)
        table->weights[i] = 1.0f - powf((float)i / 255.0f, factor);
    table->weights[255] = 0.0f;
    return SIXEL_OK;
}

/* Resolve only overlapping intervals or FP32 overflow. Rebuild the query
 * from the original coordinates, then follow the CPU exhaustive lookup's
 * double accumulation and strict comparison for first-register ties. */
static int
vk_point_recheck(int method, vk_point_params_t const *params, uint32_t id,
    float const *pixel, float const *palette, vk_blue_data_t const *blue)
{
    uint32_t x, y, phase, c, i, offset, channel;
    float query[3], noise, weight;
    double best, distance, gap;
    int index;

    x = id % params->width;
    y = id / params->width;
    weight = 1.0f;
    if (blue && x < blue->table.width && y < blue->table.height) {
        offset = y * blue->table.width + x;
        if (offset < blue->table.size)
            weight = blue->table.weights[blue->gradient[offset]];
    }
    for (c = 0; c < 3u; ++c) {
        noise = 0.0f;
        if (method == SIXEL_DIFFUSE_A_DITHER) {
            phase = (x + c * 67u + y * 236u) * 119u;
            noise = (float)(phase & 255u) / 128.0f - 1.0f;
        } else if (method == SIXEL_DIFFUSE_X_DITHER) {
            phase = ((x + c * 29u) ^ (y * 149u)) * 1234u;
            noise = (float)(phase & 511u) / 256.0f - 1.0f;
        } else if (blue) {
            channel = blue->table.rgb * (c + 1u);
            phase = ((y + 31u * channel) & 63u) * 64u +
                ((x + 17u * channel) & 63u);
            noise = blue->table.tile[phase];
        }
        noise = noise * params->strength * weight;
        query[c] = pixel[c] + noise * (32.0f / 255.0f);
    }
    best = DBL_MAX;
    index = -1;
    for (i = 0; i < params->colors; ++i) {
        distance = 0.0;
        for (c = 0; c < 3u; ++c) {
            gap = (double)query[c] - (double)palette[3u * i + c];
            distance += gap * gap;
        }
        if (distance < best) {
            best = distance;
            index = (int)i;
        }
    }
    return index;
}

/* The runtime lock covers recording and submission, but CPU rechecks do
 * not need to block other Vulkan stages. */
static SIXELSTATUS
vk_point_submit(sixel_vk_runtime_t *runtime, vk_point_kernel_t *kernel,
    vk_point_params_t const *params, float const *pixels, float const *palette,
    vk_blue_data_t const *blue)
{
    sixel_vk_buffer_t const *bound[POINT_BUFFERS];
    void const *inputs[POINT_RESULT];
    size_t sizes[POINT_BUFFERS];
    VkCommandBuffer command;
    unsigned int i, bindings;
    unsigned char *data;
    SIXELSTATUS status;

    if (runtime == NULL) {
        sixel_helper_set_additional_message(
            "Vulkan FP32 palette application needs a compute device.");
        return SIXEL_FEATURE_ERROR;
    }
    sizes[POINT_PIXELS] = (size_t)params->count * 3u * sizeof(float);
    sizes[POINT_PALETTE] = (size_t)params->colors * 3u * sizeof(float);
    sizes[POINT_PARAMS] = sizeof(*params);
    sizes[POINT_RESULT] = (size_t)params->count * sizeof(uint32_t);
    bindings = blue ? POINT_BUFFERS : POINT_BLUE;
    if (blue) {
        sizes[POINT_BLUE] = sizeof(blue->table) +
            ((blue->table.size + 3u) & ~3u);
    }
    /* Decline oversized buffers before allocating or reading caller data. */
    for (i = 0; i < bindings; ++i) {
        if (sizes[i] > runtime->properties.limits.maxStorageBufferRange) {
            sixel_helper_set_additional_message(
                "Vulkan FP32 palette buffer exceeds the device limit.");
            return SIXEL_FEATURE_ERROR;
        }
    }
    status = sixel_vk_compute_create(runtime, &kernel->pipeline,
        vk_point_source, sizeof(vk_point_source) / sizeof(vk_point_source[0]),
        kernel->entry, bindings);
    if (status != SIXEL_OK) return status;
    inputs[POINT_PIXELS] = pixels;
    inputs[POINT_PALETTE] = palette;
    inputs[POINT_PARAMS] = params;
    for (i = 0; i < bindings; ++i) {
        status = sixel_vk_buffer_reserve(runtime, &vk_point_buffers[i],
            sizes[i], i != POINT_RESULT);
        if (status != SIXEL_OK) return status;
        bound[i] = &vk_point_buffers[i];
        if (i < POINT_RESULT)
            memcpy(bound[i]->mapped, inputs[i], sizes[i]);
    }
    if (blue) {
        data = bound[POINT_BLUE]->mapped;
        memcpy(data, &blue->table, sizeof(blue->table));
        data += sizeof(blue->table);
        if (blue->table.size)
            memcpy(data, blue->gradient, blue->table.size);
        /* The last shader load can straddle the end of the map. */
        memset(data + blue->table.size, 0,
            sizes[POINT_BLUE] - sizeof(blue->table) - blue->table.size);
    }
    status = sixel_vk_compute_bind(runtime, &kernel->pipeline, bound);
    if (status != SIXEL_OK) return status;
    status = sixel_vk_submission_begin(runtime, &vk_point_submission, &command);
    if (status != SIXEL_OK) return status;
    for (i = 0; i < bindings; ++i) {
        if (i != POINT_RESULT)
            sixel_vk_buffer_record_upload(command, bound[i], sizes[i]);
    }
    sixel_vk_compute_barrier(command);
    sixel_vk_compute_dispatch(command, &kernel->pipeline,
        (params->count - 1u) / 128u + 1u);
    sixel_vk_compute_download_barrier(command);
    sixel_vk_buffer_record_download(command, bound[POINT_RESULT],
        sizes[POINT_RESULT]);
    return sixel_vk_submission_submit_and_wait(runtime, &vk_point_submission,
        command);
}

static SIXELSTATUS
vk_point_map(vk_point_kernel_t *kernel, float const *pixels, size_t count,
    uint32_t width, float const *palette, int colors, float strength,
    sixel_gpu_bluenoise_rgbf32_request_t const *request, sixel_index_t *dest)
{
    static vk_blue_data_t blue_data;
    vk_blue_data_t *blue;
    vk_point_params_t params;
    uint32_t *indexes;
    uint32_t i, rechecks;
    int index;
    SIXELSTATUS status;

    if (!pixels || !palette || !dest || !count || count > UINT32_MAX ||
            count > SIZE_MAX / (3u * sizeof(float)) || colors < 1 ||
            colors > SIXEL_PALETTE_MAX || !isfinite(strength))
        return SIXEL_BAD_ARGUMENT;
    params.count = (uint32_t)count;
    params.colors = (uint32_t)colors;
    params.width = width;
    params.strength = strength;
    sixel_vk_submission_enter(&vk_point_submission);
    blue = NULL;
    if (request) {
        blue = &blue_data;
        status = vk_blue_init(blue, request);
        if (status != SIXEL_OK) goto done;
    }
    sixel_vk_lock();
    status = vk_point_submit(sixel_vk_runtime_get_locked(), kernel, &params,
        pixels, palette, blue);
    sixel_vk_unlock();
    if (status != SIXEL_OK) goto done;

    /* Keep the destination intact until all input reads have succeeded,
     * even when it aliases the input or the last query is invalid. */
    indexes = vk_point_buffers[POINT_RESULT].mapped;
    rechecks = 0;
    for (i = 0; i < params.count; ++i) {
        if (indexes[i] < params.colors) continue;
        index = vk_point_recheck(kernel->method, &params, i, pixels + 3u * i,
            palette, blue);
        if (index < 0) {
            sixel_helper_set_additional_message(
                "Vulkan FP32 query has no finite distance.");
            status = SIXEL_BAD_INPUT;
            goto done;
        }
        indexes[i] = (uint32_t)index;
        ++rechecks;
    }
    for (i = 0; i < params.count; ++i)
        dest[i] = (sixel_index_t)indexes[i];
    if (sixel_trace_topic_is_enabled("gpu_contract"))
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|backend=vulkan|"
            "precision=float32|kernel=%s|pixels=%u|cpu_rechecks=%u"
            "|gradient_bytes=%u\n", kernel->entry, (unsigned int)count,
            (unsigned int)rechecks, blue ? (unsigned int)blue->table.size : 0u);
done:
    blue_data.gradient = NULL;
    sixel_vk_submission_leave(&vk_point_submission);
    return status;
}

/* Factory instances have process lifetime and borrow all frame storage. */
static void
vk_plain_ref(sixel_gpu_dither_rgbf32_interface_t *self)
{
    (void)self;
}

static SIXELSTATUS
vk_plain_apply(sixel_gpu_dither_rgbf32_interface_t *self, float const *pixels,
    size_t count, float const *palette, int colors, sixel_index_t *dest)
{
    static vk_point_kernel_t plain = { SIXEL_DIFFUSE_NONE, "map_none", {0} };

    (void)self;
    return vk_point_map(&plain, pixels, count, 1u, palette, colors, 0.0f,
        NULL, dest);
}

SIXELSTATUS
sixel_dither_policy_none_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static sixel_gpu_dither_rgbf32_vtbl_t const vtbl = {
        vk_plain_ref, vk_plain_ref, vk_plain_apply
    };
    static sixel_gpu_dither_rgbf32_interface_t plain = { &vtbl };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &plain;
    return SIXEL_OK;
}

typedef sixel_gpu_positional_dither_rgbf32_interface_t vk_positional_t;
typedef struct {
    vk_positional_t base;
    vk_point_kernel_t kernel;
} vk_positional_component_t;

static void
vk_positional_ref(vk_positional_t *self)
{
    (void)self;
}

static SIXELSTATUS
vk_positional_apply(vk_positional_t *self, float const *pixels, int width,
    int height, float const *palette, int colors, float strength, int override,
    sixel_index_t *dest)
{
    vk_point_kernel_t *kernel;

    if (width <= 0 || height <= 0 ||
            (size_t)width > UINT32_MAX / (size_t)height)
        return SIXEL_BAD_ARGUMENT;
    kernel = &((vk_positional_component_t *)self)->kernel;
    if (!override) {
        strength = sixel_dither_positional_auto_strength(
            kernel->method, colors);
        if (kernel->method == SIXEL_DIFFUSE_A_DITHER)
            (void)sixel_option_resolve_registered_float_binding(
                SIXEL_OPTION_SCHEMA_DIFFUSION, "a_dither",
                SIXEL_SUBOPTION_BINDING_ID_2(a_dither_strength,
                    a_dither_strength_override), &strength);
        else
            (void)sixel_option_resolve_registered_float_binding(
                SIXEL_OPTION_SCHEMA_DIFFUSION, "x_dither",
                SIXEL_SUBOPTION_BINDING_ID_2(x_dither_strength,
                    x_dither_strength_override), &strength);
    }
    return vk_point_map(kernel, pixels, (size_t)width * (size_t)height,
        (uint32_t)width, palette, colors, strength, NULL, dest);
}

/* Only exhaustive lookup is supported. Never silently substitute it for
 * a supplied program or reinterpret another backend's native storage. */
static SIXELSTATUS
vk_positional_lookup(vk_positional_t *self, float const *pixels, int width,
    int height, float const *palette, int colors, float strength, int override,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, sixel_index_t *dest)
{
    if (lookup) return SIXEL_FEATURE_ERROR;
    return vk_positional_apply(self, pixels, width, height, palette, colors,
        strength, override, dest);
}

static void
vk_positional_prepare(vk_positional_t *self,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup)
{
    (void)self;
    (void)lookup;
}

static SIXELSTATUS
vk_positional_native(vk_positional_t *self, float const *pixels, int width,
    int height, float const *palette, int colors, float strength, int override,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, void *native,
    sixel_index_t *dest)
{
    if (native) return SIXEL_FEATURE_ERROR;
    return vk_positional_lookup(self, pixels, width, height, palette, colors,
        strength, override, lookup, dest);
}

static sixel_gpu_positional_dither_rgbf32_vtbl_t const vk_positional_vtbl = {
    vk_positional_ref, vk_positional_ref, vk_positional_apply,
    vk_positional_lookup, vk_positional_prepare, vk_positional_lookup,
    vk_positional_native
};

SIXELSTATUS
sixel_dither_policy_a_dither_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static vk_positional_component_t component = {
        { &vk_positional_vtbl }, { SIXEL_DIFFUSE_A_DITHER, "map_a_dither", {0} }
    };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &component.base;
    return SIXEL_OK;
}

SIXELSTATUS
sixel_dither_policy_x_dither_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static vk_positional_component_t component = {
        { &vk_positional_vtbl }, { SIXEL_DIFFUSE_X_DITHER, "map_x_dither", {0} }
    };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &component.base;
    return SIXEL_OK;
}

typedef sixel_gpu_bluenoise_dither_rgbf32_interface_t vk_blue_t;

static void
vk_blue_ref(vk_blue_t *self)
{
    (void)self;
}

static SIXELSTATUS
vk_blue_apply(vk_blue_t *self, sixel_gpu_bluenoise_rgbf32_request_t const *r,
    sixel_index_t *dest)
{
    static vk_point_kernel_t kernel = {
        SIXEL_DIFFUSE_BLUENOISE_DITHER, "map_bluenoise", {0}
    };

    (void)self;
    if (!r || !r->options || r->width <= 0 || r->height <= 0 ||
            (size_t)r->width > UINT32_MAX / (size_t)r->height)
        return SIXEL_BAD_ARGUMENT;
    return vk_point_map(&kernel, r->pixels,
        (size_t)r->width * (size_t)r->height, (uint32_t)r->width,
        r->palette, r->ncolors,
        r->options->bluenoise_strength, r, dest);
}

static SIXELSTATUS
vk_blue_lookup(vk_blue_t *self, sixel_gpu_bluenoise_rgbf32_request_t const *r,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, sixel_index_t *dest)
{
    if (lookup) return SIXEL_FEATURE_ERROR;
    return vk_blue_apply(self, r, dest);
}

static void
vk_blue_prepare(vk_blue_t *self,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup)
{
    (void)self;
    (void)lookup;
}

static SIXELSTATUS
vk_blue_native(vk_blue_t *self, sixel_gpu_bluenoise_rgbf32_request_t const *r,
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup, void *native,
    sixel_index_t *dest)
{
    if (native) return SIXEL_FEATURE_ERROR;
    return vk_blue_lookup(self, r, lookup, dest);
}

SIXELSTATUS
sixel_dither_policy_bluenoise_vulkan_float32_new(sixel_allocator_t *allocator,
    void **result)
{
    static sixel_gpu_bluenoise_dither_rgbf32_vtbl_t const vtbl = {
        vk_blue_ref, vk_blue_ref, vk_blue_apply, vk_blue_lookup,
        vk_blue_prepare, vk_blue_lookup, vk_blue_native
    };
    static vk_blue_t component = { &vtbl };

    if (!allocator || !result) return SIXEL_BAD_ARGUMENT;
    *result = &component;
    return SIXEL_OK;
}
#endif
