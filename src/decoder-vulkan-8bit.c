/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
#include "compat_stub.h"
#include "decoder-device.h"
#include "decoder-chunks.inc.h"
#include "gpu-compute-vulkan.h"
#include "sixel_decode_pixels.h"
#include <sixel_vulkan.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DECODER_GPU_GROUP 64u

enum decoder_gpu_binding {
    BODY, SEGMENTS, INFO, PARAMS, FLAGS, PIXELS, COLUMNS, BINDINGS
};

static char const *const decoder_source[] = {
#include "generated-vulkan/decoder-vulkan-8bit-shader.inc.h"
};
static char const *const decoder_entries[] = {
    "decoder_gpu_measure", "decoder_gpu_parse", "decoder_gpu_pack"
};
/* Each borrowed device owns its scratch and submission state. A frame has
 * its own column buffer because another decode can start before presentation
 * consumes the preceding frame. */
struct decoder_gpu_state {
    sixel_vk_compute_t stages[3];
    sixel_vk_buffer_t buffers[BINDINGS];
    sixel_vk_submission_t submission;
    int failed;
};

struct sixel_vulkan_decoder {
    sixel_vk_runtime_t runtime;
    struct decoder_gpu_state state;
    pthread_mutex_t queue_gate;
    unsigned int refs;
    unsigned int frames;
};

struct sixel_vulkan_band_frame {
    sixel_vulkan_decoder_t *decoder;
    sixel_vk_buffer_t columns;
    VkDeviceSize bytes;
    int width;
    int height;
    unsigned int refs;
    unsigned char palette[1024];
};

struct decoder_vk_resident_request {
    sixel_vulkan_decoder_t *decoder;
    sixel_vulkan_band_frame_t *frame;
};

/* Only the explicit resident decode flag consults this call-scoped binding.
 * Ordinary or nested CPU decodes do not pick up another decode's target. */
static __thread struct decoder_vk_resident_request *decoder_vk_resident_scope;
static struct decoder_gpu_state default_state = {
    .submission = SIXEL_VK_SUBMISSION_INITIALIZER
};

static SIXELSTATUS
parse_columns(unsigned char const *input,
    size_t length, size_t body, int width, int height, int initial_color,
    int trust_raster_size, uint64_t *columns, int *alpha_opaque,
    int *painted_outside_raster, sixel_decode_prescan_t const *plan,
    sixel_timeline_logger_t *logger,
    struct decoder_vk_resident_request *resident)
{
    sixel_vk_runtime_t *runtime;
    struct decoder_gpu_state *state;
    sixel_vulkan_band_frame_t *frame;
    sixel_vk_buffer_t const *bound[BINDINGS];
    decoder_gpu_segment_t *segments;
    decoder_gpu_params_t params;
    VkCommandBuffer command;
    size_t sizes[BINDINGS];
    size_t span, words, i;
    uint32_t capacity, count, end, reached, flags;
    uint32_t const *packed;
    int prescanned;
    char const *reason;
    SIXELSTATUS status, reserve_status;

    if (input == NULL || (columns == NULL && resident == NULL) ||
            alpha_opaque == NULL ||
            painted_outside_raster == NULL || body >= length ||
            length - body > UINT32_MAX / 2u || width <= 0 || height <= 0 ||
            initial_color < 0 || initial_color >= 256)
        return SIXEL_FALSE;
    params.width = (uint32_t)width;
    params.height = (uint32_t)height;
    params.bands = ((uint32_t)height + 5u) / 6u;
    params.initial_color = (uint32_t)initial_color;
    if ((size_t)width > SIZE_MAX / 24u / params.bands ||
            (uint32_t)width > UINT32_MAX / 6u / params.bands)
        return SIXEL_FALSE;
    span = length - body;
    words = (size_t)width * params.bands;
    capacity = (uint32_t)(span / 32u) + 1024u;
    if (capacity > DECODER_GPU_MAX_SEGMENTS)
        capacity = DECODER_GPU_MAX_SEGMENTS;
    sizes[BODY] = (span + 3u) & ~(size_t)3u;
    sizes[SEGMENTS] = (size_t)capacity * sizeof(*segments);
    sizes[INFO] = (size_t)capacity * 2u * sizeof(uint32_t);
    sizes[PARAMS] = sizeof(params);
    sizes[FLAGS] = sizeof(flags);
    sizes[PIXELS] = words * 6u * sizeof(uint32_t);
    sizes[COLUMNS] = words * sizeof(*columns);

    state = resident == NULL ? &default_state : &resident->decoder->state;
    frame = NULL;
    if (pthread_mutex_trylock(&state->submission.gate) != 0)
        return SIXEL_FALSE;
    sixel_vk_lock();
    runtime = NULL;
    status = SIXEL_FALSE;
    reason = "fallback_unavailable";
    if (state->failed)
        goto end;
    runtime = resident == NULL ? sixel_vk_runtime_get_locked()
                               : &resident->decoder->runtime;
    if (runtime == NULL)
        goto end;
    reason = "fallback_limits";
    if ((words + DECODER_GPU_GROUP - 1u) / DECODER_GPU_GROUP >
            runtime->properties.limits.maxComputeWorkGroupCount[0])
        goto end;
    for (i = 0; i < BINDINGS; ++i) {
        if (sizes[i] > runtime->properties.limits.maxStorageBufferRange)
            goto end;
    }
    reason = "fallback_allocation";
    for (i = 0; i < BINDINGS; ++i) {
        bound[i] = &state->buffers[i];
        if (i == COLUMNS && resident != NULL) {
            /* Bound the number of frames pinning device memory per queue. */
            if (resident->decoder->frames >= SIXEL_VK_RING ||
                    resident->frame != NULL)
                goto end;
            frame = calloc(1u, sizeof(*frame));
            if (frame == NULL)
                goto end;
            bound[i] = &frame->columns;
            reserve_status = sixel_vk_buffer_reserve_device(runtime,
                &frame->columns, sizes[i]);
        } else if (i == PIXELS || i == INFO) {
            reserve_status = sixel_vk_buffer_reserve_device_usage(runtime,
                &state->buffers[i], sizes[i],
                i == PIXELS ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : 0);
        } else {
            reserve_status = sixel_vk_buffer_reserve(runtime,
                &state->buffers[i], sizes[i], i != COLUMNS && i != FLAGS);
        }
        if (reserve_status != SIXEL_OK)
            goto end;
    }

    segments = state->buffers[SEGMENTS].mapped;
    count = plan == NULL ? 0u : decoder_gpu_rebase(plan, input, length, body,
        segments, capacity, &end, &reached);
    prescanned = count != 0u;
    if (!prescanned)
        count = decoder_gpu_split(input + body, (uint32_t)span,
            segments, capacity, &end, &reached);
    reason = "fallback_body";
    if (count == 0u || end == 0u ||
            (count + DECODER_GPU_GROUP - 1u) / DECODER_GPU_GROUP >
                runtime->properties.limits.maxComputeWorkGroupCount[0])
        goto end;
    params.segments = count;
    memcpy(state->buffers[BODY].mapped, input + body, end);
    memset((unsigned char *)state->buffers[BODY].mapped + end, 0,
        ((end + 3u) & ~3u) - end);
    memcpy(state->buffers[PARAMS].mapped, &params, sizeof(params));

    reason = "fallback_pipeline";
    for (i = 0; i < 3; ++i) {
        if (sixel_vk_compute_create(runtime, &state->stages[i],
                decoder_source, sizeof(decoder_source) /
                    sizeof(decoder_source[0]), decoder_entries[i],
                BINDINGS) != SIXEL_OK ||
                sixel_vk_compute_bind(runtime, &state->stages[i],
                    bound) != SIXEL_OK)
            goto end;
    }
    reason = "fallback_submission";
    if (sixel_vk_submission_begin(runtime, &state->submission,
            &command) != SIXEL_OK)
        goto end;
    sixel_vk_buffer_record_upload(command, &state->buffers[BODY],
        (end + 3u) & ~3u);
    sixel_vk_buffer_record_upload(command, &state->buffers[SEGMENTS],
        (size_t)count * sizeof(*segments));
    sixel_vk_buffer_record_upload(command, &state->buffers[PARAMS],
        sizeof(params));
    vkCmdFillBuffer(command, state->buffers[PIXELS].buffer, 0,
        sizes[PIXELS], 0);
    vkCmdFillBuffer(command, state->buffers[FLAGS].buffer, 0,
        sizeof(flags), 0);
    for (i = 0; i < 3; ++i) {
        sixel_vk_compute_barrier(command);
        sixel_vk_compute_dispatch(command, &state->stages[i],
            (uint32_t)(((i == 2 ? words : count) + DECODER_GPU_GROUP - 1u) /
                DECODER_GPU_GROUP));
    }
    sixel_vk_compute_download_barrier(command);
    if (resident == NULL)
        sixel_vk_buffer_record_download(command, &state->buffers[COLUMNS],
            sizes[COLUMNS]);
    sixel_vk_buffer_record_download(command, &state->buffers[FLAGS],
        sizeof(flags));
    if (sixel_vk_submission_submit_and_wait(runtime, &state->submission,
            command) != SIXEL_OK) {
        /* The shared runtime cannot recreate a lost device. Keep these
         * resources retired and let subsequent frames decode on the CPU. */
        state->failed = 1;
        goto end;
    }
    /* The fence makes the staged download available to the host. */
    memcpy(&flags, state->buffers[FLAGS].mapped, sizeof(flags));
    reason = "fallback_gpu_flags";
    if ((flags & DECODER_GPU_NEEDS_CPU) != 0u ||
            ((flags & DECODER_GPU_OUTSIDE) != 0u && !trust_raster_size))
        goto end;

    if (frame != NULL) {
        frame->decoder = resident->decoder;
        frame->decoder->refs++;
        frame->decoder->frames++;
        frame->refs = 1u;
        frame->bytes = sizes[COLUMNS];
        frame->width = width;
        frame->height = height;
        resident->frame = frame;
        frame = NULL;
    } else {
        /* Native columns use two shader lanes without an int64 feature. */
        packed = state->buffers[COLUMNS].mapped;
        for (i = 0; i < words; ++i)
            columns[i] = (uint64_t)packed[2 * i] |
                ((uint64_t)packed[2 * i + 1] << 32);
    }
    *painted_outside_raster = (flags & DECODER_GPU_OUTSIDE) != 0u;
    *alpha_opaque = reached < params.bands ? -1 :
        (flags & DECODER_GPU_TRANSPARENT) == 0u;
    reason = resident != NULL ? "complete_resident" :
        (prescanned ? "complete_prescan" : "complete");
    status = SIXEL_OK;
end:
    if (frame != NULL) {
        sixel_vk_buffer_release(runtime, &frame->columns);
        free(frame);
    }
    if (logger != NULL)
        sixel_timeline_logger_logf(logger, "decoder", "vulkan", reason, 0);
    if (runtime != NULL && runtime->debug)
        fprintf(stderr, "sixel vulkan: decoder band parse %s\n", reason);
    sixel_vk_unlock();
    sixel_vk_submission_leave(&state->submission);
    return status;
}
SIXELSTATUS
sixel_decoder_gpu_parse_columns(unsigned char const *input,
    size_t length, size_t body, int width, int height, int initial_color,
    int trust_raster_size, uint64_t *columns, int *alpha_opaque,
    int *painted_outside_raster, sixel_decode_prescan_t const *plan,
    sixel_timeline_logger_t *logger)
{
    return parse_columns(input, length, body, width, height, initial_color,
        trust_raster_size, columns, alpha_opaque, painted_outside_raster,
        plan, logger, NULL);
}

SIXELSTATUS
sixel_decoder_gpu_parse_resident(unsigned char const *input,
    size_t length, size_t body, int width, int height, int initial_color,
    int trust_raster_size, int *alpha_opaque, int *painted_outside_raster,
    sixel_decode_prescan_t const *plan, sixel_timeline_logger_t *logger)
{
    if (decoder_vk_resident_scope == NULL ||
            decoder_vk_resident_scope->decoder == NULL)
        return SIXEL_FALSE;
    return parse_columns(input, length, body, width, height, initial_color,
        trust_raster_size, NULL, alpha_opaque, painted_outside_raster,
        plan, logger, decoder_vk_resident_scope);
}

SIXELAPI SIXELSTATUS
sixel_vulkan_decoder_create(sixel_vulkan_decoder_device_t const *device,
                            sixel_vulkan_decoder_t **out)
{
    sixel_vulkan_decoder_t *decoder;
    sixel_vk_runtime_t *runtime;
    char const *debug;

    if (out == NULL)
        return SIXEL_BAD_ARGUMENT;
    *out = NULL;
    if (device == NULL || device->physical == VK_NULL_HANDLE ||
            device->device == VK_NULL_HANDLE || device->queue == VK_NULL_HANDLE)
        return SIXEL_BAD_ARGUMENT;
    if (device->api_version < VK_API_VERSION_1_2 ||
            !device->storage_buffer_8bit)
        return SIXEL_FEATURE_ERROR;
#if !SIXEL_ENABLE_THREADS
    return SIXEL_FEATURE_ERROR;
#endif
    decoder = calloc(1u, sizeof(*decoder));
    if (decoder == NULL)
        return SIXEL_BAD_ALLOCATION;
    if (pthread_mutex_init(&decoder->queue_gate, NULL) != 0) {
        free(decoder);
        return SIXEL_RUNTIME_ERROR;
    }
    if (!sixel_vk_submission_init(&decoder->state.submission)) {
        (void)pthread_mutex_destroy(&decoder->queue_gate);
        free(decoder);
        return SIXEL_RUNTIME_ERROR;
    }
    decoder->refs = 1u;
    runtime = &decoder->runtime;
    runtime->physical = device->physical;
    runtime->device = device->device;
    runtime->queue = device->queue;
    runtime->queue_family = device->queue_family;
    runtime->queue_gate = &decoder->queue_gate;
    vkGetPhysicalDeviceProperties(runtime->physical, &runtime->properties);
    vkGetPhysicalDeviceMemoryProperties(runtime->physical, &runtime->memory);
    debug = sixel_compat_getenv("SIXEL_VULKAN_DEBUG");
    runtime->debug = debug != NULL && *debug != '\0' && strcmp(debug, "0") != 0;
    *out = decoder;
    return SIXEL_OK;
}

static void
decoder_unref_locked(sixel_vulkan_decoder_t *decoder)
{
    size_t i;

    if (--decoder->refs != 0)
        return;
    for (i = 0; i < 3; ++i)
        sixel_vk_compute_destroy(&decoder->runtime, &decoder->state.stages[i]);
    for (i = 0; i < BINDINGS; ++i)
        sixel_vk_buffer_release(&decoder->runtime, &decoder->state.buffers[i]);
    sixel_vk_submission_destroy(&decoder->runtime, &decoder->state.submission);
    (void)pthread_mutex_destroy(&decoder->queue_gate);
    free(decoder);
}

SIXELAPI void
sixel_vulkan_decoder_ref(sixel_vulkan_decoder_t *decoder)
{
    sixel_vk_lock();
    decoder->refs++;
    sixel_vk_unlock();
}

SIXELAPI void
sixel_vulkan_decoder_unref(sixel_vulkan_decoder_t *decoder)
{
    if (decoder != NULL) {
        sixel_vk_lock();
        decoder_unref_locked(decoder);
        sixel_vk_unlock();
    }
}

SIXELAPI void
sixel_vulkan_decoder_queue_lock(sixel_vulkan_decoder_t *decoder)
{
    if (decoder != NULL)
        (void)pthread_mutex_lock(&decoder->queue_gate);
}

SIXELAPI void
sixel_vulkan_decoder_queue_unlock(sixel_vulkan_decoder_t *decoder)
{
    if (decoder != NULL)
        (void)pthread_mutex_unlock(&decoder->queue_gate);
}

SIXELAPI SIXELSTATUS
sixel_vulkan_decoder_decode(sixel_vulkan_decoder_t *decoder,
                            sixel_vulkan_decode_request_t const *request,
                            sixel_decode_result_t *result,
                            sixel_vulkan_band_frame_t **frame)
{
    struct decoder_vk_resident_request work;
    sixel_decode_options_t options;
    sixel_allocator_t *allocator;
    SIXELSTATUS status;

    if (frame == NULL)
        return SIXEL_BAD_ARGUMENT;
    *frame = NULL;
    if (request == NULL || result == NULL)
        return SIXEL_BAD_ARGUMENT;
    memset(&options, 0, sizeof(options));
    if (request->options != NULL)
        options = *request->options;
    if (decoder_vk_resident_scope != NULL)
        return SIXEL_BAD_ARGUMENT;
    options.preferred_pixelformat = SIXEL_PIXELFORMAT_BANDCOLUMNS;
    options.flags &= ~(SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL |
                       SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL |
                       SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL);
    if (decoder != NULL) {
        options.flags |= SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL |
                         SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL |
                         SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL;
    }
    allocator = request->allocator;
    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (SIXEL_FAILED(status))
            return status;
    } else {
        sixel_allocator_ref(allocator);
    }
    work.decoder = decoder;
    work.frame = NULL;
    decoder_vk_resident_scope = &work;
    status = sixel_decode_pixels_mapped_prescan(request->data, request->size,
        &options, request->transform, request->prescan, result, allocator);
    decoder_vk_resident_scope = NULL;
    if (work.frame != NULL) {
        if (status == SIXEL_OK && result->pixels != NULL &&
                result->pixelformat == SIXEL_PIXELFORMAT_BANDCOLUMNS &&
                result->width == work.frame->width &&
                result->height == work.frame->height) {
            memcpy(work.frame->palette, result->pixels,
                   sizeof(work.frame->palette));
            sixel_allocator_free(allocator, result->pixels);
            result->pixels = NULL;
            *frame = work.frame;
        } else {
            sixel_vulkan_band_frame_unref(work.frame);
            if (status == SIXEL_OK) {
                if (result->pixels != NULL)
                    sixel_allocator_free(allocator, result->pixels);
                options.flags &= ~(SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL |
                    SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL |
                    SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL);
                status = sixel_decode_pixels_mapped_prescan(request->data,
                    request->size, &options, request->transform,
                    request->prescan, result, allocator);
            }
        }
    }
    sixel_allocator_unref(allocator);
    return status;
}

SIXELAPI void
sixel_vulkan_band_frame_view(sixel_vulkan_band_frame_t const *frame,
                            sixel_vulkan_band_view_t *view)
{
    view->device = frame->decoder->runtime.device;
    view->columns = frame->columns.buffer;
    view->columns_bytes = frame->bytes;
    view->palette_rgba = frame->palette;
}

SIXELAPI void
sixel_vulkan_band_frame_ref(sixel_vulkan_band_frame_t *frame)
{
    sixel_vk_lock();
    frame->refs++;
    sixel_vk_unlock();
}

SIXELAPI void
sixel_vulkan_band_frame_unref(sixel_vulkan_band_frame_t *frame)
{
    sixel_vulkan_decoder_t *decoder;

    if (frame == NULL)
        return;
    sixel_vk_lock();
    if (--frame->refs == 0) {
        decoder = frame->decoder;
        sixel_vk_buffer_release(&decoder->runtime, &frame->columns);
        decoder->frames--;
        free(frame);
        decoder_unref_locked(decoder);
    }
    sixel_vk_unlock();
}
#endif
