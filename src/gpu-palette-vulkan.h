/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_GPU_PALETTE_VULKAN_H
#define LIBSIXEL_GPU_PALETTE_VULKAN_H
#if defined(HAVE_VULKAN)
#include "gpu-palette.h"
#include "gpu-runtime-vulkan.h"

/*
 * Vulkan program runtime of the "vulkan.lookup-rgb8.v1" ABI and the
 * palette-apply consumer. sixel_gpu_device_acquire() returns its device;
 * sixel_gpu_program_prepare() composes a lookup plan's program view with
 * the fused apply kernel. The helpers below let other consumers of the ABI
 * (the GPU dither components) resolve workspaces and run a plan's builders
 * without knowing any lookup policy.
 */

#define SIXEL_GPU_VULKAN_MAX_BUILD_PASSES 16

/* One compiled pipeline per builder pass of a program view. */
typedef struct sixel_gpu_vulkan_builders {
    size_t count;
    VkPipeline pipelines[SIXEL_GPU_VULKAN_MAX_BUILD_PASSES];
} sixel_gpu_vulkan_builders_t;

/* Borrowed until the synchronous palette request completes. The mapping
 * gate protects the keep descriptors and scratch through completion. */
typedef struct sixel_vk_keep_plan {
    sixel_palette_apply_run_request_t const *run;
    sixel_wire_palette_view_t const *wire;
    sixel_vk_buffer_t const *params, *lookup, *diffusion;
    int space, compare_query, recorded, cost, history;
} sixel_vk_keep_plan_t;

SIXEL_INTERNAL_API SIXELSTATUS
sixel_vk_record_keep(sixel_vk_runtime_t *runtime, VkCommandBuffer cmd,
    sixel_vk_keep_plan_t *plan, sixel_vk_buffer_t const *pixels,
    sixel_vk_buffer_t const *palette, sixel_vk_buffer_t const *result,
    uint32_t colors, uint32_t luma, float scale);

/* Probes the runtime and prepares the apply state on first use. */
SIXEL_INTERNAL_API int sixel_gpu_palette_vulkan_is_available(void);
/* Runs request->program, a program prepared on the Vulkan device. */
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_palette_vulkan_apply(
    sixel_gpu_palette_request_t const *request);

SIXEL_INTERNAL_API void sixel_gpu_vulkan_lookup_pack(
    uint32_t *out, int policy, float const *palette, unsigned int colors);
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_vulkan_map_rgbf32(
    sixel_gpu_palette_request_t const *request,
    sixel_gpu_bluenoise_rgbf32_request_t const *blue);

/* Nonzero for the Vulkan runtime device. */
SIXEL_INTERNAL_API int sixel_gpu_vulkan_is_device(
    sixel_gpu_device_interface_t const *device);
/* The native storage of a buffer the Vulkan device created, or NULL. */
SIXEL_INTERNAL_API sixel_vk_buffer_t const *sixel_gpu_vulkan_buffer(
    sixel_gpu_device_interface_t *device,
    sixel_gpu_buffer_interface_t *buffer);
/* The host storage of a shared frame plane whose mapping is memory and
 * holds at least bytes, or NULL; device work copies to and from it. */
SIXEL_INTERNAL_API sixel_vk_buffer_t const *sixel_gpu_vulkan_frame_buffer(
    sixel_gpu_buffer_interface_t *buffer, void const *memory, size_t bytes);
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_vulkan_create_rgb_buffer(
    size_t bytes, sixel_gpu_buffer_interface_t **out);
SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_vulkan_create_linear_buffer(size_t bytes,
    sixel_gpu_buffer_interface_t **out);
SIXEL_INTERNAL_API int sixel_gpu_vulkan_buffer_idle(
    sixel_gpu_buffer_interface_t *buffer);
/* Verify a view against the ABI and the consumer's query kind. */
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_vulkan_view_check(
    sixel_gpu_lookup_program_view_t const *view,
    sixel_gpu_lookup_query_kind_t query_kind);

/* The builder pipeline layout: storage buffers 0 palette, 1 color count,
 * 2 constants and 3 workspace in set 0. The caller holds sixel_vk_lock()
 * for these four. */
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_vulkan_builder_layout_create(
    sixel_vk_runtime_t *runtime, VkDescriptorSetLayout *set_layout,
    VkPipelineLayout *layout);
SIXEL_INTERNAL_API SIXELSTATUS sixel_gpu_vulkan_builders_create(
    sixel_vk_runtime_t *runtime, VkPipelineLayout layout,
    sixel_gpu_lookup_program_view_t const *view,
    sixel_gpu_vulkan_builders_t *builders);
SIXEL_INTERNAL_API void sixel_gpu_vulkan_builders_destroy(
    sixel_vk_runtime_t *runtime, sixel_gpu_vulkan_builders_t *builders);
SIXEL_INTERNAL_API void sixel_gpu_vulkan_builders_record(
    VkCommandBuffer command, VkPipelineLayout layout, VkDescriptorSet set,
    sixel_gpu_vulkan_builders_t const *builders,
    sixel_gpu_lookup_program_view_t const *view);
#endif
#endif
