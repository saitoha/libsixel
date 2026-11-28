/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
#include "decoder-gpu.h"
#include "decoder-gpu-chunks.h"
#include "gpu-compute-vulkan.h"
#include <stdio.h>

#define DECODER_GPU_GROUP 64u

enum decoder_gpu_binding {
    BODY, SEGMENTS, INFO, PARAMS, FLAGS, PIXELS, COLUMNS, BINDINGS
};

static char const *const decoder_source[] = {
#include "generated-vulkan/decoder-gpu-shader.inc.h"
};
static char const *const decoder_entries[] = {
    "decoder_gpu_measure", "decoder_gpu_parse", "decoder_gpu_pack"
};
static sixel_vk_compute_t decoder_stages[3];
static sixel_vk_buffer_t decoder_buffers[BINDINGS];
static sixel_vk_submission_t decoder_submission =
    SIXEL_VK_SUBMISSION_INITIALIZER;
static int decoder_submission_failed;

SIXELSTATUS
sixel_decoder_gpu_parse_columns(unsigned char const *input,
    size_t length, size_t body, int width, int height, int initial_color,
    int trust_raster_size, uint64_t *columns, int *alpha_opaque,
    int *painted_outside_raster, sixel_decode_prescan_t const *plan,
    sixel_timeline_logger_t *logger)
{
    sixel_vk_runtime_t *runtime;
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

    if (input == NULL || columns == NULL || alpha_opaque == NULL ||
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

    if (pthread_mutex_trylock(&decoder_submission.gate) != 0)
        return SIXEL_FALSE;
    sixel_vk_lock();
    runtime = NULL;
    status = SIXEL_FALSE;
    reason = "fallback_unavailable";
    if (decoder_submission_failed)
        goto end;
    runtime = sixel_vk_runtime_get_locked();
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
        bound[i] = &decoder_buffers[i];
        if (i == PIXELS || i == INFO) {
            reserve_status = sixel_vk_buffer_reserve_device_usage(runtime,
                &decoder_buffers[i], sizes[i],
                i == PIXELS ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : 0);
        } else {
            reserve_status = sixel_vk_buffer_reserve(runtime, &decoder_buffers[i],
                sizes[i], i != COLUMNS && i != FLAGS);
        }
        if (reserve_status != SIXEL_OK)
            goto end;
    }

    segments = decoder_buffers[SEGMENTS].mapped;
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
    memcpy(decoder_buffers[BODY].mapped, input + body, end);
    memset((unsigned char *)decoder_buffers[BODY].mapped + end, 0,
        ((end + 3u) & ~3u) - end);
    memcpy(decoder_buffers[PARAMS].mapped, &params, sizeof(params));

    reason = "fallback_pipeline";
    for (i = 0; i < 3; ++i) {
        if (sixel_vk_compute_create(runtime, &decoder_stages[i],
                decoder_source, sizeof(decoder_source) /
                    sizeof(decoder_source[0]), decoder_entries[i],
                BINDINGS) != SIXEL_OK ||
                sixel_vk_compute_bind(runtime, &decoder_stages[i],
                    bound) != SIXEL_OK)
            goto end;
    }
    reason = "fallback_submission";
    if (sixel_vk_submission_begin(runtime, &decoder_submission,
            &command) != SIXEL_OK)
        goto end;
    sixel_vk_buffer_record_upload(command, &decoder_buffers[BODY],
        (end + 3u) & ~3u);
    sixel_vk_buffer_record_upload(command, &decoder_buffers[SEGMENTS],
        (size_t)count * sizeof(*segments));
    sixel_vk_buffer_record_upload(command, &decoder_buffers[PARAMS],
        sizeof(params));
    vkCmdFillBuffer(command, decoder_buffers[PIXELS].buffer, 0,
        sizes[PIXELS], 0);
    vkCmdFillBuffer(command, decoder_buffers[FLAGS].buffer, 0,
        sizeof(flags), 0);
    for (i = 0; i < 3; ++i) {
        sixel_vk_compute_barrier(command);
        sixel_vk_compute_dispatch(command, &decoder_stages[i],
            (uint32_t)(((i == 2 ? words : count) + DECODER_GPU_GROUP - 1u) /
                DECODER_GPU_GROUP));
    }
    sixel_vk_compute_download_barrier(command);
    sixel_vk_buffer_record_download(command, &decoder_buffers[COLUMNS],
        sizes[COLUMNS]);
    sixel_vk_buffer_record_download(command, &decoder_buffers[FLAGS],
        sizeof(flags));
    if (sixel_vk_submission_submit_and_wait(runtime, &decoder_submission,
            command) != SIXEL_OK) {
        /* The shared runtime cannot recreate a lost device. Keep these
         * resources retired and let subsequent frames decode on the CPU. */
        decoder_submission_failed = 1;
        goto end;
    }
    /* The fence makes the staged download available to the host. */
    memcpy(&flags, decoder_buffers[FLAGS].mapped, sizeof(flags));
    reason = "fallback_gpu_flags";
    if ((flags & DECODER_GPU_NEEDS_CPU) != 0u ||
            ((flags & DECODER_GPU_OUTSIDE) != 0u && !trust_raster_size))
        goto end;

    /* The shader writes two 32-bit lanes, so packing requires no shader
     * int64 feature. Publish the native CPU column words only on success. */
    packed = decoder_buffers[COLUMNS].mapped;
    for (i = 0; i < words; ++i)
        columns[i] = (uint64_t)packed[2 * i] |
            ((uint64_t)packed[2 * i + 1] << 32);
    *painted_outside_raster = (flags & DECODER_GPU_OUTSIDE) != 0u;
    *alpha_opaque = reached < params.bands ? -1 :
        (flags & DECODER_GPU_TRANSPARENT) == 0u;
    reason = prescanned ? "complete_prescan" : "complete";
    status = SIXEL_OK;
end:
    if (logger != NULL)
        sixel_timeline_logger_logf(logger, "decoder", "vulkan", reason, 0);
    if (runtime != NULL && runtime->debug)
        fprintf(stderr, "sixel vulkan: decoder band parse %s\n", reason);
    sixel_vk_unlock();
    sixel_vk_submission_leave(&decoder_submission);
    return status;
}
#endif
