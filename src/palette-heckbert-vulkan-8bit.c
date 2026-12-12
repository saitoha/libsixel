/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "palette-heckbert-vulkan-8bit.h"
#include "sixel_atomic.h"
#include "gpu-compute-vulkan.h"
#include "planner-feedback.h"
#include "palette-resident-vulkan-8bit.h"

static char const *const heckbert_source[] = {
#include "generated-vulkan/palette-heckbert-vulkan-8bit-shader.inc.h"
};
static sixel_vk_compute_t heckbert_stage;
static VkQueryPool heckbert_times;
static VkCommandPool heckbert_pool;
static VkCommandBuffer heckbert_command;
static VkFence heckbert_fence;
/* A solve owns its buffers until its fence signals; other GPU stages may
 * record and submit while this mutex is held without taking this mutex. */
static pthread_mutex_t heckbert_mutex = PTHREAD_MUTEX_INITIALIZER;

enum {
    HECKBERT_POINTS, HECKBERT_ORDER, HECKBERT_SCRATCH,
    HECKBERT_BOXES, HECKBERT_PARAMS, HECKBERT_RESULT,
    HECKBERT_BUFFERS
};

typedef struct heckbert_params {
    uint32_t count;
    uint32_t colors;
    uint32_t total;
    float weights[3];
} heckbert_params_t;

typedef struct heckbert_box {
    uint32_t start;
    uint32_t size;
    uint32_t sum;
    float priority;
} heckbert_box_t;

/* The solver mutex protects these buffers across the unlocked fence wait. */
static sixel_vk_buffer_t heckbert_buffers[HECKBERT_BUFFERS];

static SIXELSTATUS
heckbert_submission_init(sixel_vk_runtime_t *runtime)
{
    VkCommandPoolCreateInfo pool;
    VkCommandBufferAllocateInfo command;
    VkFenceCreateInfo fence;
    VkQueryPoolCreateInfo query;

    if (heckbert_fence != VK_NULL_HANDLE) return SIXEL_OK;
    memset(&pool, 0, sizeof(pool));
    pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = runtime->compute_queue_family;
    if (vkCreateCommandPool(runtime->device, &pool, NULL,
            &heckbert_pool) != VK_SUCCESS) return SIXEL_RUNTIME_ERROR;
    memset(&command, 0, sizeof(command));
    command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command.commandPool = heckbert_pool;
    command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command.commandBufferCount = 1u;
    if (vkAllocateCommandBuffers(runtime->device, &command,
            &heckbert_command) != VK_SUCCESS) return SIXEL_RUNTIME_ERROR;
    memset(&fence, 0, sizeof(fence));
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (vkCreateFence(runtime->device, &fence, NULL,
            &heckbert_fence) != VK_SUCCESS) return SIXEL_RUNTIME_ERROR;
    if (runtime->compute_timestamps_supported) {
        memset(&query, 0, sizeof(query));
        query.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        query.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query.queryCount = 4u;
        (void)vkCreateQueryPool(runtime->device, &query, NULL,
            &heckbert_times);
    }
    return SIXEL_OK;
}

int
sixel_palette_heckbert_vulkan_8bit_choose(int gpu_policy)
{
    sixel_vk_runtime_t *runtime;
    int gpu;

    double load;
    int windows;
    int admitted;

    if (gpu_policy == SIXEL_GPU_POLICY_OFF) {
        return 0;
    }
    sixel_vk_lock();
    runtime = sixel_vk_runtime_get_locked();
    if (runtime == NULL) {
        sixel_vk_unlock();
        return 0;
    }
    /* The planner weighs this solve against the other Vulkan stages. */
    gpu = sixel_planner_feedback_place(SIXEL_PLANNER_STAGE_VULKAN_HECKBERT,
        gpu_policy, NULL) == SIXEL_PLANNER_PLACE_GPU;
    if (runtime->debug) {
        sixel_planner_feedback_load(&load, &windows, &admitted);
        fprintf(stderr,
            "LSXHECKCHOICE|gpu=%d|load=%.3f|windows=%d|admitted=%d\n",
            gpu, load, windows, admitted);
    }
    sixel_vk_unlock();
    return gpu;
}

/* The device limits never change, so the first answer is kept. Callers
 * hold the runtime lock, which also guards the cached value. */
static int heckbert_threads_known;
static uint32_t heckbert_threads_value;

/* The 256-bin scan needs complete subgroups and at least 256 lanes. */
static uint32_t
heckbert_threads_query(sixel_vk_runtime_t *runtime)
{
    VkPhysicalDeviceSubgroupProperties subgroup;
    VkPhysicalDeviceProperties2 properties;
    VkPhysicalDeviceLimits const *limits;
    uint32_t required;
    uint32_t threads;
    uint32_t width;

    memset(&subgroup, 0, sizeof(subgroup));
    subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    memset(&properties, 0, sizeof(properties));
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &subgroup;
    vkGetPhysicalDeviceProperties2(runtime->physical, &properties);
    required = VK_SUBGROUP_FEATURE_BASIC_BIT |
        VK_SUBGROUP_FEATURE_BALLOT_BIT |
        VK_SUBGROUP_FEATURE_SHUFFLE_BIT |
        VK_SUBGROUP_FEATURE_ARITHMETIC_BIT;
    width = subgroup.subgroupSize;
    if ((subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) == 0 ||
            (subgroup.supportedOperations & required) != required ||
            width < 8u || width > 64u || (width & (width - 1u)) != 0u ||
            256u % width != 0u) return 0u;
    limits = &runtime->properties.limits;
    if (limits->maxComputeSharedMemorySize < 32768u) return 0u;
    threads = limits->maxComputeWorkGroupInvocations;
    if (threads > limits->maxComputeWorkGroupSize[0])
        threads = limits->maxComputeWorkGroupSize[0];
    if (threads > 1024u) threads = 1024u;
    if (threads > 128u * width) threads = 128u * width;
    threads -= threads % width;
    return threads >= 256u ? threads : 0u;
}

uint32_t
sixel_vk_heckbert_threads(sixel_vk_runtime_t *runtime)
{
    if (!heckbert_threads_known) {
        heckbert_threads_value = heckbert_threads_query(runtime);
        heckbert_threads_known = 1;
    }
    return heckbert_threads_value;
}

static SIXELSTATUS
heckbert_reserve(sixel_vk_runtime_t *runtime, int slot, size_t bytes)
{
    if (slot == HECKBERT_POINTS || slot == HECKBERT_PARAMS)
        return sixel_vk_buffer_reserve(runtime, &heckbert_buffers[slot],
            bytes, 1);
    if (slot == HECKBERT_SCRATCH)
        return sixel_vk_buffer_reserve_device(runtime,
            &heckbert_buffers[slot], bytes);
    return sixel_vk_buffer_reserve_readback(runtime,
        &heckbert_buffers[slot], bytes);
}

/* Keep unsupported populations on the CPU: FP32 represents integers only
 * through 2^24. The fixed histogram bound protects bucket rank sorting. */
static int
heckbert_gpu_admission(sixel_heckbert_solve_request_t const *request,
    uint32_t *total)
{
    unsigned int i, plane;
    double value;

    if (request->count > 4096u) return 0;
    for (plane = 0u; plane < 3u; ++plane) {
        if (!isfinite(request->axis_weights[plane]) ||
                request->axis_weights[plane] < 0.0) return 0;
    }
    *total = 0u;
    for (i = 0u; i < request->count; ++i) {
        if (request->weights[i] == 0u ||
                request->weights[i] > (1u << 24) - *total) return 0;
        *total += request->weights[i];
        for (plane = 0u; plane < 3u; ++plane) {
            value = request->tuples[(size_t)i * 3u + plane];
            if (!isfinite(value) || value < 0.0 || value > 255.0)
                return 0;
        }
    }
    return 1;
}

/* Reject an incomplete partition or invalid order before output escapes. */
static int
heckbert_result_valid(uint32_t const *order, heckbert_box_t const *boxes,
    uint32_t *seen, uint32_t count, uint32_t colors, uint32_t box_count)
{
    uint32_t i;
    uint32_t index;
    uint32_t start;

    if (box_count == 0u || box_count > colors) return 0;
    memset(seen, 0, (size_t)count * sizeof(*seen));
    for (i = 0u; i < count; ++i) {
        index = order[i];
        if (index >= count || seen[index] != 0u) return 0;
        seen[index] = 1u;
    }
    memset(seen, 0, (size_t)count * sizeof(*seen));
    for (i = 0u; i < box_count; ++i) {
        start = boxes[i].start;
        if (start >= count || boxes[i].size == 0u ||
                boxes[i].size > count - start || seen[start] != 0u)
            return 0;
        seen[start] = boxes[i].size;
    }
    start = 0u;
    for (i = 0u; i < box_count; ++i) {
        if (start >= count || seen[start] == 0u) return 0;
        start += seen[start];
    }
    return start == count;
}

static SIXELSTATUS
heckbert_gpu_vulkan_solve(
    sixel_heckbert_solve_request_t const *request)
{
    sixel_vk_runtime_t *runtime;
    sixel_vk_buffer_t const *bound[HECKBERT_BUFFERS];
    VkCommandBuffer command;
    VkCommandBufferBeginInfo begin;
    VkSubmitInfo submit;
    VkResult vk_status;
    size_t lengths[HECKBERT_BUFFERS];
    float *points;
    heckbert_params_t *params;
    heckbert_box_t const *boxes;
    uint32_t const *order;
    uint32_t const *result;
    uint64_t stamps[4];
    uint64_t mask;
    unsigned long long busy;
    uint32_t threads;
    uint32_t total;
    unsigned int index;
    unsigned int plane;
    double entered;
    double locked;
    double prepared;
    double waited;
    double finished;
    double busy_ms;
    double kernel_ms;
    double transfer_ms;
    double wait_ms;
    SIXELSTATUS status;

    if (!heckbert_gpu_admission(request, &total))
        return SIXEL_FEATURE_ERROR;
    lengths[HECKBERT_POINTS] = (size_t)request->count * 4u * sizeof(float);
    lengths[HECKBERT_ORDER] = (size_t)request->count * sizeof(uint32_t);
    lengths[HECKBERT_SCRATCH] = lengths[HECKBERT_ORDER];
    lengths[HECKBERT_BOXES] = 256u * sizeof(heckbert_box_t);
    lengths[HECKBERT_PARAMS] = sizeof(heckbert_params_t);
    lengths[HECKBERT_RESULT] = sizeof(uint32_t);
    entered = sixel_vk_now_ms();
    (void)pthread_mutex_lock(&heckbert_mutex);
    sixel_vk_lock();
    locked = sixel_vk_now_ms();
    runtime = sixel_vk_runtime_get_locked();
    status = SIXEL_FEATURE_ERROR;
    if (runtime == NULL) goto end;
    threads = sixel_vk_heckbert_threads(runtime);
    if (threads == 0u) goto end;
    /* Only NVIDIA's proprietary driver has passed the subgroup replay tests. */
    status = sixel_vk_compute_create_specialized(runtime, &heckbert_stage,
        heckbert_source, sizeof(heckbert_source) /
            sizeof(heckbert_source[0]), "heckbert_solve", HECKBERT_BUFFERS,
        threads, 0u, runtime->driver_id == VK_DRIVER_ID_NVIDIA_PROPRIETARY);
    if (status != SIXEL_OK) goto end;
    status = heckbert_submission_init(runtime);
    if (status != SIXEL_OK) goto end;
    for (index = 0u; index < HECKBERT_BUFFERS; ++index) {
        status = heckbert_reserve(runtime, (int)index, lengths[index]);
        if (status != SIXEL_OK) goto end;
        bound[index] = &heckbert_buffers[index];
    }
    points = heckbert_buffers[HECKBERT_POINTS].mapped;
    for (index = 0u; index < request->count; ++index) {
        for (plane = 0u; plane < 3u; ++plane)
            points[(size_t)index * 4u + plane] =
                (float)request->tuples[(size_t)index * 3u + plane];
        points[(size_t)index * 4u + 3u] =
            (float)request->weights[index];
    }
    params = heckbert_buffers[HECKBERT_PARAMS].mapped;
    params->count = request->count;
    params->colors = request->colors;
    params->total = total;
    for (plane = 0u; plane < 3u; ++plane)
        params->weights[plane] = (float)request->axis_weights[plane];
    status = sixel_vk_compute_bind(runtime, &heckbert_stage, bound);
    if (status != SIXEL_OK) goto end;
    command = heckbert_command;
    if (vkResetCommandBuffer(command, 0u) != VK_SUCCESS) {
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }
    memset(&begin, 0, sizeof(begin));
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) {
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }
    if (heckbert_times != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(command, heckbert_times, 0u, 4u);
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            heckbert_times, 0u);
    }
    sixel_vk_buffer_record_upload(command,
        &heckbert_buffers[HECKBERT_POINTS], lengths[HECKBERT_POINTS]);
    sixel_vk_buffer_record_upload(command,
        &heckbert_buffers[HECKBERT_PARAMS], lengths[HECKBERT_PARAMS]);
    sixel_vk_compute_barrier(command);
    if (heckbert_times != VK_NULL_HANDLE)
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            heckbert_times, 1u);
    sixel_vk_compute_dispatch(command, &heckbert_stage, 1u);
    if (heckbert_times != VK_NULL_HANDLE)
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            heckbert_times, 2u);
    sixel_vk_compute_download_barrier(command);
    for (index = HECKBERT_ORDER; index < HECKBERT_BUFFERS; ++index) {
        if (index == HECKBERT_SCRATCH || index == HECKBERT_PARAMS) continue;
        sixel_vk_buffer_record_download(command,
            &heckbert_buffers[index], lengths[index]);
    }
    if (heckbert_times != VK_NULL_HANDLE)
        vkCmdWriteTimestamp(command, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            heckbert_times, 3u);
    if (vkEndCommandBuffer(command) != VK_SUCCESS ||
            vkResetFences(runtime->device, 1u,
                &heckbert_fence) != VK_SUCCESS) {
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }
    memset(&submit, 0, sizeof(submit));
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1u;
    submit.pCommandBuffers = &command;
    prepared = sixel_vk_now_ms();
    vk_status = vkQueueSubmit(runtime->compute_queue, 1u, &submit,
        heckbert_fence);
    if (vk_status != VK_SUCCESS) {
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }
    /* No shared runtime state is used until the private fence completes. */
    sixel_vk_unlock();
    vk_status = vkWaitForFences(runtime->device, 1u, &heckbert_fence,
        VK_TRUE, UINT64_MAX);
    waited = sixel_vk_now_ms();
    sixel_vk_lock();
    if (vk_status != VK_SUCCESS) {
        status = SIXEL_RUNTIME_ERROR;
        goto end_unlocked;
    }
    kernel_ms = 0.0;
    busy_ms = waited - prepared;
    if (heckbert_times != VK_NULL_HANDLE &&
            vkGetQueryPoolResults(runtime->device, heckbert_times, 0u, 4u,
                sizeof(stamps), stamps, sizeof(stamps[0]),
                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) ==
                    VK_SUCCESS) {
        mask = runtime->compute_timestamp_mask;
        kernel_ms = (double)((stamps[2] - stamps[1]) & mask) *
            runtime->timestamp_period / 1000000.0;
        busy_ms = (double)((stamps[3] - stamps[0]) & mask) *
            runtime->timestamp_period / 1000000.0;
    }
    busy = (unsigned long long)(busy_ms * 1000000.0);
    sixel_gpu_statistics_record(busy);
    if (runtime->debug) {
        fprintf(stderr, "LSXHECKTIME|colors=%u|kernel=%.6f\n",
            request->colors, kernel_ms);
    }
    for (index = HECKBERT_ORDER; index < HECKBERT_BUFFERS; ++index) {
        if (index == HECKBERT_SCRATCH || index == HECKBERT_PARAMS) continue;
        status = sixel_vk_buffer_invalidate(runtime,
            &heckbert_buffers[index], lengths[index]);
        if (status != SIXEL_OK) goto end_unlocked;
    }
    result = heckbert_buffers[HECKBERT_RESULT].mapped;
    order = heckbert_buffers[HECKBERT_ORDER].mapped;
    boxes = heckbert_buffers[HECKBERT_BOXES].mapped;
    if (!heckbert_result_valid(order, boxes, request->order, request->count,
            request->colors, result[0])) {
        status = SIXEL_FEATURE_ERROR;
        goto end_unlocked;
    }
    memcpy(request->order, order, lengths[HECKBERT_ORDER]);
    *request->box_count = result[0];
    for (index = 0u; index < result[0]; ++index) {
        request->box_start[index] = boxes[index].start;
        request->box_size[index] = boxes[index].size;
        request->box_sum[index] = boxes[index].sum;
        request->box_priority[index] = (double)boxes[index].priority;
    }
    status = SIXEL_OK;
end_unlocked:
    finished = sixel_vk_now_ms();
    if (runtime != NULL && runtime->debug && status == SIXEL_OK) {
        transfer_ms = busy_ms - kernel_ms;
        wait_ms = waited - prepared - busy_ms;
        fprintf(stderr, "LSXHECKPROFILE|count=%u|colors=%u|lock=%.6f"
            "|host=%.6f|kernel=%.6f|transfer=%.6f|wait=%.6f"
            "|readback=%.6f|total=%.6f\n", request->count,
            request->colors, locked - entered, prepared - locked,
            kernel_ms, transfer_ms, wait_ms, finished - waited,
            finished - entered);
    }
    sixel_vk_unlock();
    (void)pthread_mutex_unlock(&heckbert_mutex);
    return status;
end:
    sixel_vk_unlock();
    (void)pthread_mutex_unlock(&heckbert_mutex);
    return status;
}

typedef struct heckbert_v8_solver {
    sixel_heckbert_solver_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
} heckbert_v8_solver_t;

static void
heckbert_v8_ref(sixel_heckbert_solver_interface_t *self)
{
    heckbert_v8_solver_t *solver;

    solver = (heckbert_v8_solver_t *)self;
    (void)sixel_atomic_fetch_add_u32(&solver->ref, 1);
}

static void
heckbert_v8_unref(sixel_heckbert_solver_interface_t *self)
{
    heckbert_v8_solver_t *solver;
    sixel_allocator_t *allocator;

    solver = (heckbert_v8_solver_t *)self;
    if (sixel_atomic_fetch_sub_u32(&solver->ref, 1) != 1) return;
    allocator = solver->allocator;
    sixel_allocator_free(allocator, solver);
    sixel_allocator_unref(allocator);
}

/* The kernel implements the norm axis with SSE cuts and SSE box order on
 * three channels; any other configuration stays with the CPU solver. */
static SIXELSTATUS
heckbert_v8_solve(sixel_heckbert_solver_interface_t *self,
    sixel_heckbert_solve_request_t const *request)
{
    (void)self;
    if (request == NULL || request->tuples == NULL ||
            request->weights == NULL || request->axis_weights == NULL ||
            request->order == NULL || request->box_start == NULL ||
            request->box_size == NULL || request->box_sum == NULL ||
            request->box_priority == NULL || request->box_count == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (request->method_for_largest != SIXEL_LARGE_NORM ||
            !request->cut_sse || !request->order_sse ||
            request->count < 2u || request->colors < 2u ||
            request->colors > 256u) {
        return SIXEL_FEATURE_ERROR;
    }
    return heckbert_gpu_vulkan_solve(request);
}

static sixel_heckbert_solver_vtbl_t const heckbert_v8_vtbl = {
    heckbert_v8_ref, heckbert_v8_unref, heckbert_v8_solve
};

/* Ownership escapes through the returned component interface. */
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_palette_heckbert_vulkan_8bit_new(sixel_allocator_t *allocator,
    void **result)
{
    heckbert_v8_solver_t *solver;

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    solver = sixel_allocator_calloc(allocator, 1, sizeof(*solver));
    if (solver == NULL) return SIXEL_BAD_ALLOCATION;
    solver->iface.vtbl = &heckbert_v8_vtbl;
    solver->ref = 1;
    solver->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &solver->iface;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif
#else
/* Meson also compiles this file when the Vulkan solver is disabled. */
typedef int palette_heckbert_vulkan_8bit_disabled;
#endif
