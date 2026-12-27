/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include "scale.h"
#include <stdio.h>
#include <string.h>
#include "compat_stub.h"
#include "gpu-ycbcr.h"
#include "gpu-compute-vulkan.h"
#include "gpu-palette-vulkan.h"
#include "loader-common.h"

static char const *const ycbcr_vk_source[] = {
#include "generated-vulkan/scale-ycbcr-vulkan-8bit-shader.inc.h"
};

enum { YCBCR_VK_INPUT, YCBCR_VK_OUTPUT, YCBCR_VK_TAPS, YCBCR_VK_PARAMS,
       YCBCR_VK_COUNT };

/* Cache a small set of outputs while playback still owns earlier frames. */
#define SIXEL_YCBCR_RGB_CACHE 8

typedef struct sixel_ycbcr_vk_state {
    sixel_vk_runtime_t *runtime;
    sixel_vk_submission_t submission;
    sixel_vk_compute_t stage;
    sixel_vk_buffer_t buffers[YCBCR_VK_COUNT];
    sixel_gpu_buffer_interface_t *rgb[SIXEL_YCBCR_RGB_CACHE];
    int host_bound;
} sixel_ycbcr_vk_state_t;

static void
sixel_ycbcr_vk_destroy(void *state, sixel_allocator_t *allocator)
{
    sixel_ycbcr_vk_state_t *c = state;
    unsigned int i;

    for (i = 0; i < SIXEL_YCBCR_RGB_CACHE; ++i) {
        if (c->rgb[i] != NULL)
            c->rgb[i]->vtbl->unref(c->rgb[i]);
    }
    sixel_vk_lock();
    if (c->runtime != NULL) {
        sixel_vk_submission_destroy(c->runtime, &c->submission);
        sixel_vk_compute_destroy(c->runtime, &c->stage);
        for (i = 0; i < YCBCR_VK_COUNT; ++i) {
            sixel_vk_buffer_release(c->runtime, &c->buffers[i]);
        }
    } else {
        (void)pthread_mutex_destroy(&c->submission.gate);
    }
    sixel_vk_unlock();
    sixel_allocator_free(allocator, c);
}

static SIXELSTATUS
sixel_ycbcr_vk_create(void **out, sixel_ycbcr_gpu_plan_t const *plan,
    sixel_ycbcr_gpu_taps_t const *taps, sixel_allocator_t *allocator)
{
    sixel_ycbcr_vk_state_t *c;
    VkDeviceSize sizes[YCBCR_VK_COUNT];
    VkCommandBuffer command;
    SIXELSTATUS status = SIXEL_NOT_IMPLEMENTED;
    unsigned int i;

    c = sixel_allocator_calloc(allocator, 1, sizeof(*c));
    if (c == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    if (!sixel_vk_submission_init(&c->submission)) {
        sixel_allocator_free(allocator, c);
        return SIXEL_RUNTIME_ERROR;
    }
    sixel_vk_lock();
    c->runtime = sixel_vk_runtime_get_locked();
    if (c->runtime == NULL) {
        goto end;
    }
    if (c->runtime->properties.limits.maxComputeWorkGroupSize[0] < 256 ||
        c->runtime->properties.limits.maxComputeWorkGroupInvocations < 256 ||
        (plan->output_bytes / 3 + 255) / 256 > 65535u) {
        goto end;
    }
    status = sixel_vk_compute_create(c->runtime, &c->stage,
        ycbcr_vk_source, sizeof(ycbcr_vk_source) / sizeof(ycbcr_vk_source[0]),
        "ycbcr_rgb8", YCBCR_VK_COUNT);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sizes[YCBCR_VK_INPUT] = (plan->input_bytes + 3u) & ~(VkDeviceSize)3u;
    sizes[YCBCR_VK_TAPS] = plan->taps_bytes;
    sizes[YCBCR_VK_PARAMS] = sizeof(sixel_ycbcr_gpu_params_t);
    for (i = 0; i < YCBCR_VK_COUNT; ++i) {
        if (i == YCBCR_VK_OUTPUT)
            continue;
        status = sixel_vk_buffer_reserve(c->runtime, &c->buffers[i],
                                         sizes[i], 1);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    memcpy(c->buffers[YCBCR_VK_TAPS].mapped, taps, plan->taps_bytes);
    status = sixel_vk_submission_begin(c->runtime, &c->submission, &command);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_vk_buffer_record_upload(command, &c->buffers[YCBCR_VK_TAPS],
                                  plan->taps_bytes);
    status = sixel_vk_submission_submit_and_wait(c->runtime, &c->submission,
                                                 command);
end:
    sixel_vk_unlock();
    if (SIXEL_FAILED(status)) {
        sixel_ycbcr_vk_destroy(c, allocator);
        return status;
    }
    *out = c;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_ycbcr_vk_output(sixel_ycbcr_vk_state_t *c, size_t bytes,
    sixel_gpu_buffer_interface_t **out, unsigned char **mapping)
{
    sixel_gpu_buffer_interface_t *buffer;
    SIXELSTATUS status;
    void *memory;
    unsigned int i;

    for (i = 0; i < SIXEL_YCBCR_RGB_CACHE; ++i) {
        if (c->rgb[i] == NULL || sixel_gpu_vulkan_buffer_idle(c->rgb[i]))
            break;
    }
    buffer = i < SIXEL_YCBCR_RGB_CACHE ? c->rgb[i] : NULL;
    if (buffer == NULL) {
        status = sixel_gpu_vulkan_create_rgb_buffer(bytes, &buffer);
        if (SIXEL_FAILED(status))
            return status;
        if (i < SIXEL_YCBCR_RGB_CACHE)
            c->rgb[i] = buffer;
    }
    if (i < SIXEL_YCBCR_RGB_CACHE)
        buffer->vtbl->ref(buffer);
    status = buffer->vtbl->shared_memory(buffer, &memory);
    if (SIXEL_FAILED(status)) {
        buffer->vtbl->unref(buffer);
        return status;
    }
    *out = buffer;
    *mapping = memory;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_ycbcr_vk_run(void *state, sixel_ycbcr_gpu_plan_t const *plan,
    sixel_ycbcr_gpu_params_t const *p, sixel_ycbcr_frame_view_t const *source,
    unsigned char *dst, size_t stride, sixel_gpu_buffer_interface_t **out,
    unsigned char **mapping)
{
    sixel_ycbcr_vk_state_t *c = state;
    sixel_vk_buffer_t const *binding[YCBCR_VK_COUNT];
    sixel_gpu_buffer_interface_t *buffer;
    unsigned char *memory;
    size_t bytes;
    VkCommandBuffer command;
    SIXELSTATUS status;
    unsigned int i;

    bytes = (plan->output_bytes + 3u) & ~(size_t)3u;
    buffer = NULL;
    memory = NULL;
    if (out != NULL) {
        status = sixel_ycbcr_vk_output(c, bytes, &buffer, &memory);
        if (SIXEL_FAILED(status))
            return status;
    }
    sixel_ycbcr_gpu_upload(c->buffers[YCBCR_VK_INPUT].mapped, p, source);
    memcpy(c->buffers[YCBCR_VK_PARAMS].mapped, p, sizeof(*p));
    sixel_vk_lock();
    for (i = 0; i < YCBCR_VK_COUNT; ++i)
        binding[i] = &c->buffers[i];
    if (buffer != NULL) {
        binding[YCBCR_VK_OUTPUT] =
            sixel_gpu_vulkan_frame_buffer(buffer, memory, bytes);
        status = binding[YCBCR_VK_OUTPUT] == NULL ? SIXEL_LOGIC_ERROR :
            SIXEL_OK;
    } else {
        status = sixel_vk_buffer_reserve(c->runtime,
            &c->buffers[YCBCR_VK_OUTPUT], bytes, 0);
    }
    if (status == SIXEL_OK && (buffer != NULL || !c->host_bound)) {
        status = sixel_vk_compute_bind(c->runtime, &c->stage, binding);
        c->host_bound = status == SIXEL_OK && buffer == NULL;
    }
    if (status == SIXEL_OK)
        status = sixel_vk_submission_begin(c->runtime, &c->submission,
                                           &command);
    if (status == SIXEL_OK) {
        sixel_vk_buffer_record_upload(command, &c->buffers[YCBCR_VK_INPUT],
            (plan->input_bytes + 3u) & ~(VkDeviceSize)3u);
        sixel_vk_buffer_record_upload(command, &c->buffers[YCBCR_VK_PARAMS],
                                      sizeof(*p));
        sixel_vk_compute_barrier(command);
        sixel_vk_compute_dispatch(command, &c->stage,
            (uint32_t)((plan->output_bytes / 3 + 255) / 256));
        if (buffer == NULL) {
            sixel_vk_compute_download_barrier(command);
            sixel_vk_buffer_record_download(command,
                &c->buffers[YCBCR_VK_OUTPUT], bytes);
        } else {
            /* Palette shaders and the CPU sampler share this buffer. */
            sixel_vk_record_barrier(command,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                VK_PIPELINE_STAGE_HOST_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT);
        }
        status = sixel_vk_submission_submit_and_wait(c->runtime,
            &c->submission, command);
    }
    sixel_vk_unlock();
    if (SIXEL_FAILED(status)) {
        if (buffer != NULL)
            buffer->vtbl->unref(buffer);
        return status;
    }
    if (buffer == NULL) {
        sixel_ycbcr_gpu_readback(dst, stride,
            c->buffers[YCBCR_VK_OUTPUT].mapped, p);
    } else {
        *out = buffer;
        *mapping = memory;
    }
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXRGB|stage=convert|readback=%" SIXEL_PRI_SIZE "\n",
            SIXEL_PRINTF_SIZE(buffer == NULL ? plan->output_bytes : 0));
    }
    return SIXEL_OK;
}

/* Reuse the source packing and axis construction of the byte converter.
 * Only the output is retained by the caller, with one reference per frame. */
struct sixel_ycbcr_rgbf32_vulkan {
    sixel_color_def_t *definition;
    sixel_ycbcr_sdr_t sdr;
    float transfer[262145];
};

SIXELAPI SIXELSTATUS
sixel_ycbcr_rgbf32_vulkan_new(sixel_ycbcr_rgbf32_vulkan_t **out)
{
    sixel_ycbcr_rgbf32_vulkan_t *c;
    int available;

    if (!out) return SIXEL_BAD_ARGUMENT;
    *out = NULL;
    sixel_vk_lock();
    available = sixel_vk_runtime_get_locked() != NULL;
    sixel_vk_unlock();
    if (!available) return SIXEL_NOT_IMPLEMENTED;
    c = calloc(1, sizeof(*c));
    if (!c) return SIXEL_BAD_ALLOCATION;
    c->definition = sixel_color_def_new_named("srgb-linear");
    if (!c->definition) {
        free(c);
        return SIXEL_BAD_ALLOCATION;
    }
    *out = c;
    return SIXEL_OK;
}

SIXELAPI void
sixel_ycbcr_rgbf32_vulkan_free(sixel_ycbcr_rgbf32_vulkan_t *c)
{
    if (!c) return;
    sixel_color_def_free(c->definition);
    free(c);
}

SIXELSTATUS
sixel_scale_ycbcr_vulkan_float32(sixel_ycbcr_rgbf32_vulkan_t *c,
    sixel_ycbcr_frame_view_t const *view, sixel_ycbcr_gpu_params_t *p,
    int nearest, int fixed, sixel_ycbcr_sdr_t const *sdr, sixel_frame_t **out)
{
    static sixel_vk_steps_t stage = SIXEL_VK_STEPS_INIT;
    sixel_ycbcr_def_config_t d = {0};
    sixel_gpu_buffer_interface_t *buffer = NULL;
    sixel_ycbcr_gpu_taps_t *taps;
    sixel_vk_buffer_t const *native;
    sixel_vk_io_t io[5];
    unsigned char *input;
    void *memory;
    size_t bytes, length, filters;
    double x;
    uint32_t i, jobs;
    SIXELSTATUS status;

    d.struct_size = sizeof(d);
    status = sixel_ycbcr_def_get(view->definition, &d);
    if (status != SIXEL_OK) return status;
    bytes = (size_t)p->width * p->height * 3u * sizeof(float);
    if (bytes > SIXEL_ALLOCATE_BYTES_MAX) return SIXEL_BAD_ARGUMENT;
    length = p->cb_offset + 2u * p->cw * ((view->height + 1u) / 2u);
    filters = fixed ? 1u : 2u * (p->width + p->height);
    input = malloc(length);
    taps = calloc(filters, sizeof(*taps));
    status = SIXEL_BAD_ALLOCATION;
    if (!input || !taps) goto end;
    sixel_ycbcr_gpu_upload(input, p, view);
    if (fixed) {
        p->transfer |= 4u;
    } else {
        sixel_scale_ycbcr_gpu_axis(taps, view->width, p->width, -1, 0);
        sixel_scale_ycbcr_gpu_axis(taps + p->width, view->width, p->width,
                                  d.chroma_x_half, nearest);
        sixel_scale_ycbcr_gpu_axis(taps + 2u * p->width,
                                  view->height, p->height, -1, 0);
        sixel_scale_ycbcr_gpu_axis(taps + 2u * p->width + p->height,
            view->height, p->height, d.chroma_y_half, nearest);
    }
    /* Stretch the dark end for transfer curves with a steep toe. */
    if (!c->sdr.struct_size || c->sdr.eotf != sdr->eotf ||
            c->sdr.exponent != sdr->exponent ||
            c->sdr.tone_gamma != sdr->tone_gamma ||
            c->sdr.exposure != sdr->exposure) {
        for (i = 0; i <= 262144; ++i) {
            x = (double)i / 262144;
            if (p->transfer & 2u) {
                x *= x;
                x *= x;
            }
            c->transfer[i] = (float)fmin(FLT_MAX,
                sixel_scale_sdr_linear(sdr, x * 4.0));
        }
        c->sdr = *sdr;
    }
    status = sixel_gpu_vulkan_create_linear_buffer(bytes, &buffer);
    if (status != SIXEL_OK) goto end;
    status = buffer->vtbl->shared_memory(buffer, &memory);
    if (status != SIXEL_OK) goto end;
    native = sixel_gpu_vulkan_frame_buffer(buffer, memory, bytes);
    if (!native) {
        status = SIXEL_NOT_IMPLEMENTED;
        goto end;
    }
    io[0] = (sixel_vk_io_t){input, NULL, length};
    io[1] = (sixel_vk_io_t){NULL, memory, bytes};
    io[2] = (sixel_vk_io_t){taps, NULL, filters * sizeof(*taps)};
    io[3] = (sixel_vk_io_t){p, NULL, sizeof(*p)};
    io[4] = (sixel_vk_io_t){c->transfer, NULL, sizeof(c->transfer)};
    /* The shared dispatcher counts groups of 128, this shader uses 256. */
    jobs = (p->width * p->height + 1u) / 2u;
    status = sixel_vk_run_steps_bound(&stage, ycbcr_vk_source,
        sizeof(ycbcr_vk_source) / sizeof(ycbcr_vk_source[0]),
        "ycbcr_rgbf32", 0, io, 5, &jobs, 1, 1, native);
    if (status == SIXEL_OK)
        status = sixel_ycbcr_gpu_linear_frame_new(out, p->width, p->height,
            memory, buffer, c->definition);
end:
    if (buffer && status != SIXEL_OK) buffer->vtbl->unref(buffer);
    free(taps);
    free(input);
    return status;
}

sixel_ycbcr_gpu_ops_t const sixel_ycbcr_gpu_vulkan = {
    sixel_ycbcr_vk_create, sixel_ycbcr_vk_destroy, sixel_ycbcr_vk_run,
    NULL
};
#endif
