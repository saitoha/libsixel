/* SPDX-License-Identifier: MIT */
#ifndef LIBSIXEL_GPU_RUNTIME_METAL_H
#define LIBSIXEL_GPU_RUNTIME_METAL_H
#if defined(HAVE_METAL)
#import <Metal/Metal.h>
#include <stdint.h>
#include <6cells.h>

/* Backend-only resource adaptation. These accessors reject foreign device
 * or buffer implementations; component clients never cast opaque storage. */
SIXEL_INTERNAL_API id<MTLDevice>
sixel_gpu_metal_device(sixel_gpu_device_interface_t *device);
SIXEL_INTERNAL_API id<MTLBuffer>
sixel_gpu_metal_buffer(sixel_gpu_device_interface_t *device,
    sixel_gpu_buffer_interface_t *buffer);

#if __has_include(<Metal/MTLResidencySet.h>)
/* Return an owned residency set when the device supports this optimization. */
id<MTLResidencySet>
sixel_gpu_metal_new_residency_set(id<MTLDevice> device)
    API_AVAILABLE(macos(15.0), ios(18.0));
#endif

/* Borrow the largest whole-element prefix that is backed by complete
 * pages in one VM region. The caller keeps the storage alive through
 * command completion and releases the returned Metal buffer. */
id<MTLBuffer>
sixel_gpu_metal_borrow_pages(id<MTLDevice> device, void const *pixels,
    size_t size, size_t stride, size_t *borrowed);

struct sixel_gpu_palette_request;

/* Record a byte point lookup against a produced palette.
 * Its count is copied on device into the existing application parameters. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_gpu_metal_record_rgb8_point(id<MTLCommandBuffer> command,
    id<MTLBuffer> pixels, id<MTLBuffer> palette, id<MTLBuffer> count,
    NSUInteger count_offset, id<MTLBuffer> indexes,
    unsigned int width, unsigned int height, int lookup_policy,
    int color_limit, struct sixel_gpu_palette_request const *position);

/* Host ticks and Metal's GPU timestamps use the same uptime clock. */
uint64_t
sixel_gpu_metal_host_tick(void);

SIXEL_INTERNAL_API double
sixel_gpu_metal_host_seconds(uint64_t ticks);

void
sixel_gpu_metal_trace_wait(id<MTLCommandBuffer> command, char const *path,
    uint64_t submitted, uint64_t returned);

/* Record one completed command buffer in the process GPU statistics. Call
 * after waitUntilCompleted; a command that never ran adds no busy time. */
SIXEL_INTERNAL_API void
sixel_gpu_statistics_record_metal(id<MTLCommandBuffer> command);
#endif
#endif
