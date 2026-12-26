/* Fixed-point compatibility scaler moved from the video decoder. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "gpu-palette-vulkan.h"
#include "gpu-ycbcr.h"
#include "loader-common.h"
#include "scale-ycbcr-8bit-fixed.h"

static char const *const ycbcr_vulkan_fixed_shader_source[] = {
#include "generated-vulkan/scale-ycbcr-vulkan-8bit-fixed-shader.inc.h"
};

static char const *const ycbcr_vulkan_fixed_shader_main[] = {
    "\nvoid main()\n{\n    ycbcr_rgb8_fixed();\n}\n"};

struct ycbcr_vulkan_parameters {
    uint32_t sw, sh, dw, dh;
    float ys, cs, offset, rscale, bscale, gu, gv;
    uint32_t linear_steps, encode_steps;
    float linear_limit;
    int32_t linear_dense, use_transfer, nv12;
    uint32_t first, end;
};

/* Row bands submitted separately: the host copies a finished band out
 * while the device still converts and copies the next ones. */
#define YCBCR_FIXED_BANDS 4
#define YCBCR_FIXED_RGB_CACHE 8

struct ycbcr_fixed_buffer {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *mapped;
    VkDeviceSize size;
    VkMemoryPropertyFlags flags;
    int coherent, exported;
};

/* UPLOAD: host writes, device reads. READBACK: device writes, host reads.
 * DEVICE: device memory the host never maps, copied to a READBACK buffer.
 * SHARED: device memory the host never maps, exported for another API on
 * the same device to write; export-capable types exclude host-visible
 * VRAM on some drivers, so it is never the host's input buffer. */
enum ycbcr_fixed_memory_use {
    YCBCR_FIXED_UPLOAD,
    YCBCR_FIXED_READBACK,
    YCBCR_FIXED_DEVICE,
    YCBCR_FIXED_SHARED
};

struct ycbcr_fixed_vulkan {
    VkInstance instance;
    VkPhysicalDevice physical;
    VkPhysicalDeviceProperties properties;
    VkDevice device;
    VkQueue queue;
    uint32_t family;
    VkDescriptorSetLayout layout;
    VkDescriptorPool descriptors;
    VkDescriptorSet set;
    VkPipelineLayout pipeline_layout;
    VkPipeline pipeline;
    VkCommandPool commands;
    VkCommandBuffer command[YCBCR_FIXED_BANDS];
    VkFence fence[YCBCR_FIXED_BANDS];
    struct ycbcr_fixed_buffer buffers[5];
    sixel_gpu_buffer_interface_t *rgb[YCBCR_FIXED_RGB_CACHE];
    int encoder_device;
    /* Discrete GPUs write the picture to device memory and copy it here:
     * shader stores across the bus run an order of magnitude slower. */
    struct ycbcr_fixed_buffer readback;
    int staged;
    /* NV12 input written by another API through the exported memory. */
    struct ycbcr_fixed_buffer shared;
    /* Opaque-fd export of the input buffer, so a decoder on the same GPU
     * can copy device to device instead of downloading through the host. */
    PFN_vkGetMemoryFdKHR memory_fd;
    VkExternalMemoryFeatureFlags export_features;
    unsigned char uuid[VK_UUID_SIZE];
    unsigned int input_generation;
    struct ycbcr_vulkan_parameters p;
    uint32_t band_quads;
    unsigned int bands;
    unsigned int revision;
    int ready, transfer_ready, failed;
};

static void
ycbcr_vulkan_free_buffer(
    struct ycbcr_fixed_vulkan *s, struct ycbcr_fixed_buffer *b)
{
    if (b->mapped != NULL) vkUnmapMemory(s->device, b->memory);
    if (b->buffer != VK_NULL_HANDLE)
        vkDestroyBuffer(s->device, b->buffer, NULL);
    if (b->memory != VK_NULL_HANDLE) vkFreeMemory(s->device, b->memory, NULL);
    memset(b, 0, sizeof(*b));
}

/* Offset zero satisfies storage-buffer alignment. Map the entire allocation
 * so whole-size flush/invalidate also covers noncoherent atom boundaries. */
static int
ycbcr_vulkan_make_buffer(struct ycbcr_fixed_vulkan *s,
    struct ycbcr_fixed_buffer *b, VkDeviceSize size,
    enum ycbcr_fixed_memory_use use)
{
    VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryAllocateInfo allocation = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkExternalMemoryBufferCreateInfo external = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT};
    VkExportMemoryAllocateInfo exported = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT};
    VkMemoryDedicatedAllocateInfo dedicated = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    VkMemoryRequirements requirements;
    VkPhysicalDeviceMemoryProperties memory;
    VkMemoryPropertyFlags flags;
    uint32_t i, selected;
    int score, best_score;

    ycbcr_vulkan_free_buffer(s, b);
    if (!size || size > s->properties.limits.maxStorageBufferRange) return -1;
    info.size = size;
    info.usage =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        (use == YCBCR_FIXED_READBACK ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : 0) |
        (use == YCBCR_FIXED_DEVICE ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : 0);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    b->exported = use == YCBCR_FIXED_SHARED;
    if (b->exported) info.pNext = &external;
    if (vkCreateBuffer(s->device, &info, NULL, &b->buffer) != VK_SUCCESS)
        return -1;
    vkGetBufferMemoryRequirements(s->device, b->buffer, &requirements);
    vkGetPhysicalDeviceMemoryProperties(s->physical, &memory);
    selected = UINT32_MAX;
    best_score = -1;
    for (i = 0; i < memory.memoryTypeCount; i++) {
        flags = memory.memoryTypes[i].propertyFlags;
        if (!(requirements.memoryTypeBits & (1u << i))) continue;
        if (use == YCBCR_FIXED_DEVICE || use == YCBCR_FIXED_SHARED) {
            /* Plain VRAM first; the host-visible window is a scarce heap. */
            if (!(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
            score = !(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
        } else {
            if (!(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) continue;
            /* Prefer host-visible VRAM over system RAM on discrete GPUs.
             * Readback favors CPU caching: per-pixel uncached VRAM reads
             * are expensive. Coherency is an optimization, not a
             * requirement. */
            score = !!(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) * 4 +
                    !!(flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) * 2 +
                    !!(flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) *
                        (use == YCBCR_FIXED_READBACK ? 8 : 1);
        }
        if (score > best_score) {
            selected = i;
            best_score = score;
        }
    }
    if (selected == UINT32_MAX) goto fail;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = selected;
    if (b->exported) {
        allocation.pNext = &exported;
        if (s->export_features &
            VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) {
            dedicated.buffer = b->buffer;
            exported.pNext = &dedicated;
        }
    }
    b->flags = memory.memoryTypes[selected].propertyFlags;
    b->coherent = (b->flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    if (vkAllocateMemory(s->device, &allocation, NULL, &b->memory) !=
            VK_SUCCESS ||
        vkBindBufferMemory(s->device, b->buffer, b->memory, 0) != VK_SUCCESS ||
        (use != YCBCR_FIXED_DEVICE && use != YCBCR_FIXED_SHARED &&
            vkMapMemory(s->device, b->memory, 0, VK_WHOLE_SIZE, 0,
                &b->mapped) != VK_SUCCESS))
        goto fail;
    b->size = size;
    return 0;

fail:
    ycbcr_vulkan_free_buffer(s, b);
    return -1;
}

static int
ycbcr_vulkan_host_visibility(
    struct ycbcr_fixed_vulkan *s, struct ycbcr_fixed_buffer *b, int read)
{
    VkMappedMemoryRange range = {
        .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};

    if (b->coherent) return 0;
    range.memory = b->memory;
    range.size = VK_WHOLE_SIZE;
    return (read ? vkInvalidateMappedMemoryRanges(s->device, 1, &range)
                 : vkFlushMappedMemoryRanges(s->device, 1, &range)) ==
                   VK_SUCCESS
               ? 0
               : -1;
}

static void
ycbcr_vulkan_fixed_destroy(void *state);

static void *
ycbcr_vulkan_fixed_create_on_device(int encoder_device)
{
    struct ycbcr_fixed_vulkan *s;
    VkInstanceCreateInfo instance = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkApplicationInfo application = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .apiVersion = VK_API_VERSION_1_0};
    PFN_vkEnumerateInstanceVersion instance_version;
    VkPhysicalDeviceIDProperties identity = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 properties = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    VkPhysicalDeviceExternalBufferInfo buffer_info = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT};
    VkExternalBufferProperties buffer_properties = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
    VkExtensionProperties *extensions;
    const char *fd_extension = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
    uint32_t version;
    VkDeviceQueueCreateInfo queue = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo device = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkDescriptorSetLayoutBinding bindings[5];
    VkDescriptorSetLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkDescriptorPoolSize pool_size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5};
    VkDescriptorPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    VkDescriptorSetAllocateInfo sets = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    VkPushConstantRange push = {
        VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(struct ycbcr_vulkan_parameters)};
    VkPipelineLayoutCreateInfo pipeline_layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    sixel_vk_runtime_t module_runtime = {0};
    sixel_vk_runtime_t *runtime;
    sixel_vk_source_part_t ycbcr_vulkan_shader_parts[] = {
        {ycbcr_vulkan_fixed_shader_source,
            sizeof(ycbcr_vulkan_fixed_shader_source) /
                sizeof(*ycbcr_vulkan_fixed_shader_source)},
        {ycbcr_vulkan_fixed_shader_main, 1u}};
    VkComputePipelineCreateInfo pipeline = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    VkCommandPoolCreateInfo commands = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo command = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkPhysicalDevice *devices;
    VkQueueFamilyProperties *families;
    VkShaderModule shader;
    uint32_t count, n, i, j;
    int rank, best_rank;
    float priority;

    s = calloc(1, sizeof(*s));
    if (s == NULL) return NULL;
    devices = NULL;
    families = NULL;
    extensions = NULL;
    shader = VK_NULL_HANDLE;
    if (encoder_device) {
        sixel_vk_lock();
        runtime = sixel_vk_runtime_get_locked();
        if (runtime != NULL && runtime->external_memory_fd &&
            runtime->properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) {
            s->encoder_device = 1;
            s->physical = runtime->physical;
            s->properties = runtime->properties;
            s->device = runtime->device;
            s->queue = runtime->queue;
            s->family = runtime->queue_family;
        }
        sixel_vk_unlock();
        if (!s->encoder_device)
            goto fail;
        goto external_buffer;
    }
    /* Memory export needs Vulkan 1.1. A 1.0 loader rejects a newer API
     * version, so ask only one that reports 1.1. */
    instance_version = (PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(
        NULL, "vkEnumerateInstanceVersion");
    if (instance_version != NULL && instance_version(&version) == VK_SUCCESS &&
        version >= VK_API_VERSION_1_1)
        application.apiVersion = VK_API_VERSION_1_1;
    instance.pApplicationInfo = &application;
    if (vkCreateInstance(&instance, NULL, &s->instance) != VK_SUCCESS)
        goto fail;
    count = 0;
    if (vkEnumeratePhysicalDevices(s->instance, &count, NULL) != VK_SUCCESS ||
        !count)
        goto fail;
    devices = calloc(count, sizeof(*devices));
    if (devices == NULL ||
        vkEnumeratePhysicalDevices(s->instance, &count, devices) != VK_SUCCESS)
        goto fail;
    /* Prefer a discrete GPU, then an integrated one, in enumeration order:
     * a hybrid machine may list the integrated GPU first, where the scale
     * pass runs several times slower and competes with the encoder. */
    best_rank = 0;
    for (i = 0; i < count; i++) {
        /* Software Vulkan is not an accelerator for automatic video scale. */
        vkGetPhysicalDeviceProperties(devices[i], &s->properties);
        rank =
            s->properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
            : s->properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU
                ? 2
                : 1;
        if (rank <= best_rank ||
            s->properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ||
            s->properties.limits.maxComputeWorkGroupInvocations < 64 ||
            s->properties.limits.maxComputeWorkGroupSize[0] < 64 ||
            s->properties.limits.maxPushConstantsSize < sizeof(s->p) ||
            s->properties.limits.maxPerStageDescriptorStorageBuffers < 5 ||
            s->properties.limits.maxDescriptorSetStorageBuffers < 5)
            continue;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &n, NULL);
        families = calloc(n, sizeof(*families));
        if (families == NULL) goto fail;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &n, families);
        for (j = 0; j < n; j++) {
            if (families[j].queueCount &&
                (families[j].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
                s->physical = devices[i];
                s->family = j;
                best_rank = rank;
                break;
            }
        }
        free(families);
        families = NULL;
    }
    if (s->physical == VK_NULL_HANDLE) goto fail;
    vkGetPhysicalDeviceProperties(s->physical, &s->properties);
    priority = 1;
    queue.queueFamilyIndex = s->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    device.queueCreateInfoCount = 1;
    device.pQueueCreateInfos = &queue;
external_buffer:
    n = 0;
    if ((s->encoder_device ||
         application.apiVersion >= VK_API_VERSION_1_1) &&
        s->properties.apiVersion >= VK_API_VERSION_1_1 &&
        vkEnumerateDeviceExtensionProperties(s->physical, NULL, &n, NULL) ==
            VK_SUCCESS &&
        n && (extensions = calloc(n, sizeof(*extensions))) != NULL &&
        vkEnumerateDeviceExtensionProperties(
            s->physical, NULL, &n, extensions) == VK_SUCCESS) {
        for (i = 0; i < n; i++)
            if (!strcmp(extensions[i].extensionName, fd_extension)) break;
        if (i < n) {
            vkGetPhysicalDeviceExternalBufferProperties(
                s->physical, &buffer_info, &buffer_properties);
            s->export_features = buffer_properties.externalMemoryProperties
                                     .externalMemoryFeatures;
            if (s->export_features &
                VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) {
                properties.pNext = &identity;
                vkGetPhysicalDeviceProperties2(s->physical, &properties);
                memcpy(s->uuid, identity.deviceUUID, sizeof(s->uuid));
                device.enabledExtensionCount = 1;
                device.ppEnabledExtensionNames = &fd_extension;
            }
        }
    }
    free(extensions);
    extensions = NULL;
    if (!s->encoder_device) {
        if (vkCreateDevice(s->physical, &device, NULL, &s->device) !=
                VK_SUCCESS)
            goto fail;
        vkGetDeviceQueue(s->device, s->family, 0, &s->queue);
    }
    if (device.enabledExtensionCount)
        s->memory_fd = (PFN_vkGetMemoryFdKHR)vkGetDeviceProcAddr(
            s->device, "vkGetMemoryFdKHR");
    if (s->encoder_device && s->memory_fd == NULL)
        goto fail;
    memset(bindings, 0, sizeof(bindings));
    for (i = 0; i < 5; i++) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    layout.bindingCount = 5;
    layout.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(s->device, &layout, NULL, &s->layout) !=
        VK_SUCCESS)
        goto fail;
    pool.maxSets = 1;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &pool_size;
    if (vkCreateDescriptorPool(s->device, &pool, NULL, &s->descriptors) !=
        VK_SUCCESS)
        goto fail;
    sets.descriptorPool = s->descriptors;
    sets.descriptorSetCount = 1;
    sets.pSetLayouts = &s->layout;
    if (vkAllocateDescriptorSets(s->device, &sets, &s->set) != VK_SUCCESS)
        goto fail;
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts = &s->layout;
    pipeline_layout.pushConstantRangeCount = 1;
    pipeline_layout.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(s->device, &pipeline_layout, NULL,
            &s->pipeline_layout) != VK_SUCCESS)
        goto fail;
    /* This compatibility path keeps the decoder's queue and opaque-FD
     * allocation contract, but uses the common GLSL/SPIR-V cache. */
    module_runtime.device = s->device;
    if (SIXEL_FAILED(sixel_vk_shader_module_compose(&module_runtime,
            "ycbcr_rgb8_fixed", ycbcr_vulkan_shader_parts, 2, &shader)))
        goto fail;
    pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.module = shader;
    pipeline.stage.pName = "main";
    pipeline.layout = s->pipeline_layout;
    if (vkCreateComputePipelines(s->device, VK_NULL_HANDLE, 1, &pipeline, NULL,
            &s->pipeline) != VK_SUCCESS)
        goto fail;
    vkDestroyShaderModule(s->device, shader, NULL);
    shader = VK_NULL_HANDLE;
    commands.queueFamilyIndex = s->family;
    commands.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(s->device, &commands, NULL, &s->commands) !=
        VK_SUCCESS)
        goto fail;
    command.commandPool = s->commands;
    command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command.commandBufferCount = YCBCR_FIXED_BANDS;
    if (vkAllocateCommandBuffers(s->device, &command, s->command) != VK_SUCCESS)
        goto fail;
    for (i = 0; i < YCBCR_FIXED_BANDS; i++)
        if (vkCreateFence(s->device, &fence, NULL, &s->fence[i]) != VK_SUCCESS)
            goto fail;
    free(devices);
    return s;
fail:
    if (shader != VK_NULL_HANDLE)
        vkDestroyShaderModule(s->device, shader, NULL);
    free(extensions);
    free(families);
    free(devices);
    ycbcr_vulkan_fixed_destroy(s);
    return NULL;
}

static void *
ycbcr_vulkan_fixed_create(void)
{
    return ycbcr_vulkan_fixed_create_on_device(0);
}

static void *
ycbcr_vulkan_fixed_create_frame(void)
{
    return ycbcr_vulkan_fixed_create_on_device(1);
}

static int
ycbcr_vulkan_prepare_transfer(
    struct ycbcr_fixed_vulkan *s, const sixel_ycbcr_rgb8_fixed_transfer_t *t)
{
    s->p.use_transfer = t != NULL;
    if (t == NULL) {
        if (!s->buffers[3].mapped &&
            ycbcr_vulkan_make_buffer(s, &s->buffers[3], 4, YCBCR_FIXED_UPLOAD))
            return -1;
        if (!s->buffers[4].mapped &&
            ycbcr_vulkan_make_buffer(s, &s->buffers[4], 4, YCBCR_FIXED_UPLOAD))
            return -1;
        return 0;
    }
    if (!t->revision || !t->linear || !t->encode || !t->linear_steps ||
        !t->encode_steps || t->linear_steps > 1048576 ||
        t->encode_steps > 1048576 || !isfinite(t->linear_limit) ||
        t->linear_limit < 0)
        return -1;
    if (s->revision == t->revision) return s->transfer_ready ? 0 : -1;
    s->revision = t->revision;
    s->transfer_ready = 0;
    if (ycbcr_vulkan_make_buffer(s, &s->buffers[3],
            ((size_t)t->linear_steps + 1) * 4, YCBCR_FIXED_UPLOAD) ||
        ycbcr_vulkan_make_buffer(s, &s->buffers[4],
            ((size_t)t->encode_steps + 1) * 4, YCBCR_FIXED_UPLOAD))
        return -1;
    memcpy(s->buffers[3].mapped, t->linear, ((size_t)t->linear_steps + 1) * 4);
    memcpy(s->buffers[4].mapped, t->encode, ((size_t)t->encode_steps + 1) * 4);
    if (ycbcr_vulkan_host_visibility(s, &s->buffers[3], 0) ||
        ycbcr_vulkan_host_visibility(s, &s->buffers[4], 0))
        return -1;
    s->p.linear_steps = t->linear_steps;
    s->p.encode_steps = t->encode_steps;
    s->p.linear_limit = t->linear_limit > 0 ? t->linear_limit : 1;
    s->p.linear_dense = t->linear_dense != 0;
    s->transfer_ready = 1;
    return 0;
}

static int
ycbcr_vulkan_prepare_host_output(struct ycbcr_fixed_vulkan *s, size_t bytes)
{
    if (s->buffers[1].buffer != VK_NULL_HANDLE)
        return 0;
    if (ycbcr_vulkan_make_buffer(s, &s->readback, bytes, YCBCR_FIXED_READBACK))
        return -1;
    /* Readback memory outside the device heap needs a device-local target. */
    s->staged = !(s->readback.flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (s->staged)
        return ycbcr_vulkan_make_buffer(s, &s->buffers[1], bytes,
                                       YCBCR_FIXED_DEVICE);
    s->buffers[1] = s->readback;
    memset(&s->readback, 0, sizeof(s->readback));
    return 0;
}

static int
ycbcr_vulkan_fixed_prepare(void *state, int sw, int sh, int dw,
    int dh, const sixel_ycbcr_rgb8_fixed_transfer_t *transfer)
{
    struct ycbcr_fixed_vulkan *s = state;
    sixel_ycbcr_fixed_axis_t *f;
    size_t count, quads, groups;

    if (s == NULL || s->failed || ycbcr_vulkan_prepare_transfer(s, transfer))
        return -1;
    if (s->p.sw == (unsigned int)sw && s->p.sh == (unsigned int)sh &&
        s->p.dw == (unsigned int)dw && s->p.dh == (unsigned int)dh)
        return s->ready ? 0 : -1;
    s->p.sw = sw;
    s->p.sh = sh;
    s->p.dw = dw;
    s->p.dh = dh;
    s->ready = 0;
    /* Keep shared filter/address bounds; reject before any large allocation. */
    if ((sw | sh) & 1 || sw < 32 || sh < 32 || dw < 16 || dh < 16 ||
        sw > 16384 || sh > 16384 || dw > 16384 || dh > 16384)
        return -1;
    /* One invocation per four pixels, 64 to a group. Bands are whole
     * groups; a band's grid wraps into the second dimension when the first
     * is too short. */
    quads = ((size_t)dw * dh + 3) / 4;
    groups = ((quads + 63) / 64 + YCBCR_FIXED_BANDS - 1) / YCBCR_FIXED_BANDS;
    s->band_quads = (uint32_t)(groups * 64);
    s->bands = (unsigned int)((quads + s->band_quads - 1) / s->band_quads);
    if (groups > s->properties.limits.maxComputeWorkGroupCount[0] &&
        (groups + s->properties.limits.maxComputeWorkGroupCount[0] - 1) /
                s->properties.limits.maxComputeWorkGroupCount[0] >
            s->properties.limits.maxComputeWorkGroupCount[1])
        return -1;
    count = ((size_t)dw + dh) * 2;
    /* A new input invalidates the exported one; export makes it anew. */
    ycbcr_vulkan_free_buffer(s, &s->shared);
    s->input_generation++;
    ycbcr_vulkan_free_buffer(s, &s->buffers[1]);
    ycbcr_vulkan_free_buffer(s, &s->readback);
    if (ycbcr_vulkan_make_buffer(s, &s->buffers[0],
            ((size_t)sw * sh * 3 / 2 + 3) & ~(size_t)3, YCBCR_FIXED_UPLOAD) ||
        ycbcr_vulkan_make_buffer(
            s, &s->buffers[2], count * sizeof(*f), YCBCR_FIXED_UPLOAD) ||
        (!s->encoder_device &&
         ycbcr_vulkan_prepare_host_output(s, quads * 12) != 0))
        return -1;
    f = s->buffers[2].mapped;
    if (sixel_ycbcr_fixed_axis(f, sw, dw, 4, 16384) ||
        sixel_ycbcr_fixed_axis(f + dw, sw / 2, dw, 4, 16384) ||
        sixel_ycbcr_fixed_axis(f + 2 * dw, sh, dh, 2, 4096) ||
        sixel_ycbcr_fixed_axis(f + 2 * dw + dh, sh / 2, dh, 2, 4096) ||
        ycbcr_vulkan_host_visibility(s, &s->buffers[2], 0))
        return -1;
    s->ready = 1;
    return 0;
}

static unsigned char *ycbcr_vulkan_fixed_input(
    void *state, int sw, int sh, int dw, int dh, unsigned int *generation)
{
    struct ycbcr_fixed_vulkan *s = state;
    if (!s || s->failed || !s->ready || s->p.sw != (unsigned int)sw ||
        s->p.sh != (unsigned int)sh || s->p.dw != (unsigned int)dw ||
        s->p.dh != (unsigned int)dh)
        return NULL;
    if (generation) *generation = s->input_generation;
    return s->buffers[0].mapped;
}

static int
ycbcr_vulkan_fixed_input_export(void *state, int sw, int sh, int dw,
    int dh, sixel_ycbcr_rgb8_fixed_export_t *out)
{
    struct ycbcr_fixed_vulkan *s = state;
    VkMemoryGetFdInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT};
    VkMemoryRequirements requirements;

    if (out == NULL || s == NULL || s->memory_fd == NULL ||
        ycbcr_vulkan_fixed_input(s, sw, sh, dw, dh, NULL) == NULL ||
        (s->shared.buffer == VK_NULL_HANDLE &&
            ycbcr_vulkan_make_buffer(
                s, &s->shared, s->buffers[0].size, YCBCR_FIXED_SHARED)))
        return -1;
    info.memory = s->shared.memory;
    if (s->memory_fd(s->device, &info, &out->fd) != VK_SUCCESS) return -1;
    vkGetBufferMemoryRequirements(s->device, s->shared.buffer, &requirements);
    out->size = (size_t)requirements.size;
    out->dedicated = (s->export_features &
                         VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT) != 0;
    memcpy(out->uuid, s->uuid, sizeof(out->uuid));
    return 0;
}

/* NV12 rows go to the input buffer unchanged; the shader reads CbCr pairs
 * in place. Planes already written into the input buffer need no copy. */
static int
ycbcr_vulkan_copy_nv12(struct ycbcr_fixed_vulkan *s,
    const unsigned char *const planes[3], const int strides[3])
{
    unsigned char *destination = s->buffers[0].mapped;
    size_t width = s->p.sw, luma = (size_t)s->p.sw * s->p.sh;
    unsigned int y;

    if (!planes[0] || !planes[1] || llabs((long long)strides[0]) < s->p.sw ||
        llabs((long long)strides[1]) < s->p.sw)
        return -1;
    if (planes[0] == destination && planes[1] == destination + luma &&
        strides[0] == (int)width && strides[1] == (int)width)
        return 0;
    for (y = 0; y < s->p.sh; y++)
        memcpy(destination + y * width, planes[0] + (ptrdiff_t)y * strides[0],
            width);
    for (y = 0; y < s->p.sh / 2; y++)
        memcpy(destination + luma + y * width,
            planes[1] + (ptrdiff_t)y * strides[1], width);
    return 0;
}

/* Record one band: convert quads [first, end), then make them readable by
 * the host, through device memory and a copy on a discrete GPU. */
static int
ycbcr_vulkan_record_band(struct ycbcr_fixed_vulkan *s,
    VkCommandBuffer command, uint32_t first, uint32_t end, int gpu_frame)
{
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VkMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    VkBufferCopy copy;
    uint32_t groups, limit;

    groups = (end - first + 63) / 64;
    limit = s->properties.limits.maxComputeWorkGroupCount[0];
    s->p.first = first;
    s->p.end = end;
    if (vkResetCommandBuffer(command, 0) != VK_SUCCESS ||
        vkBeginCommandBuffer(command, &begin) != VK_SUCCESS)
        return -1;
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, s->pipeline);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE,
        s->pipeline_layout, 0, 1, &s->set, 0, NULL);
    vkCmdPushConstants(command, s->pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT,
        0, sizeof(s->p), &s->p);
    vkCmdDispatch(command, groups < limit ? groups : limit,
        (groups + limit - 1) / limit, 1);
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    if (gpu_frame) {
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
                                VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
            VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
    } else if (s->staged) {
        copy.srcOffset = copy.dstOffset = (VkDeviceSize)first * 12;
        copy.size = (VkDeviceSize)(end - first) * 12;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
        vkCmdCopyBuffer(
            command, s->buffers[1].buffer, s->readback.buffer, 1, &copy);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
    } else {
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
    }
    return vkEndCommandBuffer(command) == VK_SUCCESS ? 0 : -1;
}

static void
ycbcr_vulkan_bind(struct ycbcr_fixed_vulkan *s,
    const struct ycbcr_fixed_buffer *input, VkBuffer output,
    VkDeviceSize output_size, float kr, float kb, int full_range)
{
    VkDescriptorBufferInfo infos[5];
    VkWriteDescriptorSet writes[5];
    size_t i;

    s->p.ys = full_range ? 1.0f / 65535 : 1.0f / 56064;
    s->p.cs = full_range ? 1.0f / 65535 : 1.0f / 57344;
    s->p.offset = full_range ? 0 : 4096;
    s->p.rscale = 2 * (1 - kr);
    s->p.bscale = 2 * (1 - kb);
    s->p.gu = 2 * kb * (1 - kb) / (1 - kr - kb);
    s->p.gv = 2 * kr * (1 - kr) / (1 - kr - kb);
    memset(writes, 0, sizeof(writes));
    for (i = 0; i < 5; i++) {
        infos[i].buffer = i == 0 ? input->buffer :
                          i == 1 ? output : s->buffers[i].buffer;
        infos[i].offset = 0;
        infos[i].range = i == 0 ? input->size :
                         i == 1 ? output_size : s->buffers[i].size;
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = s->set;
        writes[i].dstBinding = (uint32_t)i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &infos[i];
    }
    vkUpdateDescriptorSets(s->device, 5, writes, 0, NULL);
}

static VkResult
ycbcr_vulkan_submit(struct ycbcr_fixed_vulkan *s, const VkSubmitInfo *submit,
                    VkFence fence)
{
    VkResult result;

    if (s->encoder_device)
        sixel_vk_lock();
    result = vkQueueSubmit(s->queue, 1, submit, fence);
    if (s->encoder_device)
        sixel_vk_unlock();
    return result;
}

static int
ycbcr_vulkan_fixed_run(void *state,
    const unsigned char *const planes[3], const int strides[3], float kr,
    float kb, int full_range, unsigned char *rgb)
{
    struct ycbcr_fixed_vulkan *s = state;
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    struct ycbcr_fixed_buffer *picture, *input;
    size_t bytes, offset, length;
    uint32_t quads, first, end;
    unsigned int band, submitted;

    if (!s || s->failed || !s->ready || (planes && !strides) || !rgb ||
        (!planes && s->shared.buffer == VK_NULL_HANDLE) ||
        (s->p.use_transfer && !s->transfer_ready) || !isfinite(kr) ||
        !isfinite(kb) || kr < 0 || kb < 0 || kr + kb >= 1)
        return -1;
    quads = (uint32_t)(((size_t)s->p.dw * s->p.dh + 3) / 4);
    if (ycbcr_vulkan_prepare_host_output(s, (size_t)quads * 12) != 0)
        return -1;
    picture = s->staged ? &s->readback : &s->buffers[1];
    input = planes ? &s->buffers[0] : &s->shared;
    s->p.nv12 = !planes || planes[2] == NULL;
    if (!planes) {
        /* The exporting API completed its writes before this call. */
    } else if (s->p.nv12) {
        if (ycbcr_vulkan_copy_nv12(s, planes, strides) != 0) return -1;
    } else if (sixel_ycbcr_fixed_pack_planes(s->buffers[0].mapped, planes,
                   strides, (int)s->p.sw, (int)s->p.sh) != 0)
        return -1;
    if (planes && ycbcr_vulkan_host_visibility(s, &s->buffers[0], 0)) return -1;
    ycbcr_vulkan_bind(s, input, s->buffers[1].buffer, s->buffers[1].size,
                    kr, kb, full_range);
    bytes = (size_t)s->p.dw * s->p.dh * 3;
    if (vkResetFences(s->device, s->bands, s->fence) != VK_SUCCESS) return -1;
    submit.commandBufferCount = 1;
    for (submitted = 0; submitted < s->bands; submitted++) {
        first = submitted * s->band_quads;
        end = first + s->band_quads < quads ? first + s->band_quads : quads;
        submit.pCommandBuffers = &s->command[submitted];
        if (ycbcr_vulkan_record_band(s, s->command[submitted],
                                     first, end, 0) !=
                0 ||
            ycbcr_vulkan_submit(s, &submit, s->fence[submitted]) !=
                VK_SUCCESS)
            break;
    }
    /* Copy each band once its own fence completes. A failure may leave the
     * picture partly written; the caller rewrites it on CPU. Never recycle
     * resources after an uncertain device completion. */
    for (band = 0; band < s->bands; band++) {
        if (band >= submitted ||
            vkWaitForFences(s->device, 1, &s->fence[band], VK_TRUE,
                UINT64_C(10000000000)) != VK_SUCCESS ||
            ycbcr_vulkan_host_visibility(s, picture, 1)) {
            s->failed = 1;
            return -1;
        }
        /* The shader already packed the pixels as RGB. */
        offset = (size_t)band * s->band_quads * 12;
        length = (size_t)s->band_quads * 12;
        if (offset + length > bytes) length = bytes - offset;
        memcpy(rgb + offset, (unsigned char *)picture->mapped + offset, length);
    }
    return 0;
}

/* Every queued frame owns its RGB buffer. Reuse it only after the
 * encoder and sampler have released their references. */
static SIXELSTATUS
ycbcr_vulkan_frame_buffer(struct ycbcr_fixed_vulkan *s, size_t bytes,
    sixel_gpu_buffer_interface_t **out)
{
    sixel_gpu_buffer_interface_t *buffer;
    SIXELSTATUS status;
    unsigned int i;

    for (i = 0; i < YCBCR_FIXED_RGB_CACHE; ++i) {
        buffer = s->rgb[i];
        if (buffer == NULL)
            break;
        if (!sixel_gpu_vulkan_buffer_idle(buffer))
            continue;
        if (buffer->vtbl->size(buffer) >= bytes) {
            buffer->vtbl->ref(buffer);
            *out = buffer;
            return SIXEL_OK;
        }
        buffer->vtbl->unref(buffer);
        s->rgb[i] = NULL;
        break;
    }
    status = sixel_gpu_vulkan_create_rgb_buffer(bytes, out);
    if (status == SIXEL_OK && i < YCBCR_FIXED_RGB_CACHE) {
        s->rgb[i] = *out;
        (*out)->vtbl->ref(*out);
    }
    return status;
}

static SIXELSTATUS
ycbcr_vulkan_fixed_run_frame(void *state, float kr, float kb, int full,
                            sixel_frame_t **out)
{
    struct ycbcr_fixed_vulkan *s = state;
    sixel_gpu_buffer_interface_t *buffer;
    sixel_vk_buffer_t const *storage;
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    void *mapping;
    uint32_t quads;
    SIXELSTATUS status;

    if (!s->ready || s->failed || s->shared.buffer == VK_NULL_HANDLE ||
        (s->p.use_transfer && !s->transfer_ready))
        return SIXEL_NOT_IMPLEMENTED;
    quads = (uint32_t)(((size_t)s->p.dw * s->p.dh + 3) / 4);
    status = ycbcr_vulkan_frame_buffer(s, (size_t)quads * 12, &buffer);
    if (SIXEL_FAILED(status))
        return status;
    status = buffer->vtbl->shared_memory(buffer, &mapping);
    if (SIXEL_FAILED(status))
        goto end;
    storage = sixel_gpu_vulkan_frame_buffer(buffer, mapping,
                                            (size_t)quads * 12);
    if (storage == NULL) {
        status = SIXEL_NOT_IMPLEMENTED;
        goto end;
    }
    s->p.nv12 = 1;
    ycbcr_vulkan_bind(s, &s->shared, storage->buffer, (size_t)quads * 12,
                    kr, kb, full);
    status = SIXEL_RUNTIME_ERROR;
    if (vkResetFences(s->device, 1, s->fence) != VK_SUCCESS ||
        ycbcr_vulkan_record_band(s, s->command[0], 0, quads, 1) != 0)
        goto end;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = s->command;
    if (ycbcr_vulkan_submit(s, &submit, s->fence[0]) != VK_SUCCESS ||
        vkWaitForFences(s->device, 1, s->fence, VK_TRUE,
                        UINT64_C(10000000000)) != VK_SUCCESS) {
        /* Do not release output storage while the queue might access it. */
        s->failed = 1;
        sixel_vk_lock();
        vkQueueWaitIdle(s->queue);
        sixel_vk_unlock();
        goto end;
    }
    status = sixel_ycbcr_gpu_rgb8_frame_new(out, (int)s->p.dw, (int)s->p.dh,
                                      mapping, buffer, NULL);
    if (status == SIXEL_OK &&
        sixel_trace_topic_is_enabled("gpu_contract"))
        fprintf(stderr, "LSXRGB|stage=convert|readback=0|input=opaque-fd\n");
end:
    if (SIXEL_FAILED(status))
        buffer->vtbl->unref(buffer);
    return status;
}

static void
ycbcr_vulkan_fixed_destroy(void *state)
{
    struct ycbcr_fixed_vulkan *s = state;
    size_t i;

    if (s == NULL) return;
    if (s->device != VK_NULL_HANDLE) {
        if (!s->encoder_device)
            vkDeviceWaitIdle(s->device);
        else if (s->failed) {
            sixel_vk_lock();
            vkQueueWaitIdle(s->queue);
            sixel_vk_unlock();
        }
        for (i = 0; i < YCBCR_FIXED_RGB_CACHE; ++i)
            if (s->rgb[i] != NULL)
                s->rgb[i]->vtbl->unref(s->rgb[i]);
        for (i = 0; i < 5; i++) ycbcr_vulkan_free_buffer(s, &s->buffers[i]);
        ycbcr_vulkan_free_buffer(s, &s->readback);
        ycbcr_vulkan_free_buffer(s, &s->shared);
        for (i = 0; i < YCBCR_FIXED_BANDS; i++)
            if (s->fence[i]) vkDestroyFence(s->device, s->fence[i], NULL);
        if (s->commands) vkDestroyCommandPool(s->device, s->commands, NULL);
        if (s->pipeline) vkDestroyPipeline(s->device, s->pipeline, NULL);
        if (s->pipeline_layout)
            vkDestroyPipelineLayout(s->device, s->pipeline_layout, NULL);
        if (s->descriptors)
            vkDestroyDescriptorPool(s->device, s->descriptors, NULL);
        if (s->layout) vkDestroyDescriptorSetLayout(s->device, s->layout, NULL);
        if (!s->encoder_device)
            vkDestroyDevice(s->device, NULL);
    }
    if (s->instance) vkDestroyInstance(s->instance, NULL);
    free(s);
}

sixel_ycbcr_fixed_ops_t const sixel_ycbcr_fixed_vulkan_ops = {
    ycbcr_vulkan_fixed_create, ycbcr_vulkan_fixed_destroy,
    ycbcr_vulkan_fixed_prepare, ycbcr_vulkan_fixed_run,
    ycbcr_vulkan_fixed_input, ycbcr_vulkan_fixed_input_export, NULL,
    NULL};

sixel_ycbcr_fixed_ops_t const sixel_ycbcr_fixed_vulkan_frame_ops = {
    ycbcr_vulkan_fixed_create_frame, ycbcr_vulkan_fixed_destroy,
    ycbcr_vulkan_fixed_prepare, ycbcr_vulkan_fixed_run,
    ycbcr_vulkan_fixed_input, ycbcr_vulkan_fixed_input_export,
    ycbcr_vulkan_fixed_run_frame, NULL};
#endif
