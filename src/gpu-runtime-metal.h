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

/* FP32 Blockcull stores a candidate list per SIMD group. Widths from
 * eight to 32 lanes divide the palette stripes and the eight-column tiles. */
static inline int
sixel_gpu_metal_blockcull_width(NSUInteger lanes)
{
    return lanes == 8U || lanes == 16U || lanes == 32U;
}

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

/* Fixed-palette diffusion records into caller-owned shared output planes. */
typedef struct sixel_metal_float32_diffusion_record {
    id<MTLCommandBuffer> command;
    id<MTLBuffer> pixels, palette, indexes, failure, queries;
    unsigned int width, height, colors;
    int scan;
    sixel_dither_policy_options_t options;
    sixel_gpu_lookup_rgbf32_program_view_t const *lookup;
    /* A lookup component may record its table before the diffusion phases. */
    id<MTLBuffer> lookup_workspace;
} sixel_metal_float32_diffusion_record_t;

typedef struct sixel_metal_float32_diffusion_scratch {
    id<MTLBuffer> a, b, workspace;
} sixel_metal_float32_diffusion_scratch_t;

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
