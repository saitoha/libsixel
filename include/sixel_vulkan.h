/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_SIXEL_VULKAN_H
#define LIBSIXEL_SIXEL_VULKAN_H

#include <sixel.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sixel_vulkan_decoder sixel_vulkan_decoder_t;
typedef struct sixel_vulkan_band_frame sixel_vulkan_band_frame_t;

typedef struct sixel_vulkan_decoder_device {
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    uint32_t queue_family;
    uint32_t api_version;       /* Effective instance/device version. */
    VkBool32 storage_buffer_8bit; /* Feature enabled at device creation. */
} sixel_vulkan_decoder_device_t;

typedef struct sixel_vulkan_decode_request {
    unsigned char const *data;
    size_t size;
    sixel_decode_options_t const *options;
    sixel_palette_transform_t const *transform;
    sixel_decode_prescan_t const *prescan;
    sixel_allocator_t *allocator;
} sixel_vulkan_decode_request_t;

typedef struct sixel_vulkan_band_view {
    VkDevice device;
    VkBuffer columns;
    VkDeviceSize columns_bytes;
    unsigned char const *palette_rgba;
} sixel_vulkan_band_view_t;

/* These symbols are provided by the Vulkan decoder build. The caller owns
 * the device and queue and keeps them alive through decoder and frame release.
 * The borrowed device must support Vulkan 1.2 and storageBuffer8BitAccess.
 * All users of a shared queue take this decoder's queue lock around queue
 * operations. Waits on private fences need no queue lock. Create one decoder
 * per queue and keep a decoder reference while calling any decoder method. */
SIXELAPI SIXELSTATUS
sixel_vulkan_decoder_create(sixel_vulkan_decoder_device_t const *device,
                            sixel_vulkan_decoder_t **out);
SIXELAPI void sixel_vulkan_decoder_ref(sixel_vulkan_decoder_t *decoder);
SIXELAPI void sixel_vulkan_decoder_unref(sixel_vulkan_decoder_t *decoder);
SIXELAPI void sixel_vulkan_decoder_queue_lock(sixel_vulkan_decoder_t *decoder);
SIXELAPI void
sixel_vulkan_decoder_queue_unlock(sixel_vulkan_decoder_t *decoder);

/* On success exactly one output owns pixels. For a resident frame,
 * result->pixels is NULL and result carries dimensions, stride and flags.
 * The view borrows a 256-entry RGBA palette and a storage/transfer-source
 * buffer of two uint32 lanes per band column, ordered low then high.
 * The caller retains the frame through GPU completion and orders consumer
 * reads after the producer's compute writes on the same queue. On a decline
 * or GPU failure the result follows the CPU decoder's format and ownership.
 * A NULL decoder explicitly selects that CPU result. */
SIXELAPI SIXELSTATUS
sixel_vulkan_decoder_decode(sixel_vulkan_decoder_t *decoder,
                            sixel_vulkan_decode_request_t const *request,
                            sixel_decode_result_t *result,
                            sixel_vulkan_band_frame_t **frame);
SIXELAPI void sixel_vulkan_band_frame_view(
    sixel_vulkan_band_frame_t const *frame, sixel_vulkan_band_view_t *view);
SIXELAPI void sixel_vulkan_band_frame_ref(sixel_vulkan_band_frame_t *frame);
SIXELAPI void sixel_vulkan_band_frame_unref(sixel_vulkan_band_frame_t *frame);

#ifdef __cplusplus
}
#endif
#endif
