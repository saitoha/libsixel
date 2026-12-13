/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <mach/mach_time.h>
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "gpu-statistics.h"

#include <sixel.h>

#include "bluenoise_64x64.h"
#include "gpu-dequant.h"
#include "gpu-palette.h"
#include "compat_stub.h"
#include "dither-policy-device.h"
#include "dither-policy-fs-metal-float32.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "dither-policy-jajuni-metal-float32.h"
#include "dither-policy-stucki-metal-float32.h"
#include "dither-policy-burkes-metal-float32.h"
#include "dither-policy-sierra1-metal-float32.h"
#include "dither-policy-sierra2-metal-float32.h"
#include "dither-policy-sierra3-metal-float32.h"
#include "dither-policy-lso2-metal-float32.h"
#include "gpu-runtime-metal.h"
#include "gpu-lookup-metal.h"
#include "loader-common.h"
#include "timer.h"
#include "dither-policy-none-metal-8bit.h"
#include "lookup-policy-fhedt-metal-float32.h"

/* Older Metal SDKs lack this declaration. Probe the selector before use. */
@protocol SixelMetalUnifiedMemory
- (BOOL)hasUnifiedMemory;
@end

typedef struct sixel_gpu_metal_params {
    uint32_t pixel_count;
    uint32_t width;
    uint32_t height;
    uint32_t ncolors;
    uint32_t lookup_parameters[4];
    uint32_t reserved;
    uint32_t has_transparent;
    uint32_t transparent_size;
    uint32_t transparent_keycolor;
    uint32_t has_6delta;
    uint32_t accumulation_pixel_count;
    uint32_t accumulation_valid_mask_size;
    uint32_t accumulation_keycolor;
    uint32_t accumulation_stride, accumulation_origin;
    uint32_t sixdelta_threshold;
    uint32_t sixdelta_metric;
    uint32_t sixdelta_compare;
    uint32_t residual_threshold;
    uint32_t residual_columns, residual_rows;
    uint32_t residual_tiled;
    uint32_t residual_cells[128];
    uint32_t residual_variable;
    uint32_t residual_levels[1024];
    uint32_t accumulation_result_mask_size;
    float positional_strength;
    float bluenoise_strength;
    float bluenoise_gradient_factor;
    int32_t bluenoise_phase_x;
    int32_t bluenoise_phase_y;
    uint32_t bluenoise_channel_rgb;
    uint32_t gradient_size;
    uint32_t gradient_width;
    uint32_t gradient_height;
    unsigned char sixdelta_palette[SIXEL_PALETTE_MAX * 3];
} sixel_gpu_metal_params_t;

typedef struct sixel_gpu_metal_dequant_params {
    uint32_t pixel_count;
    uint32_t width;
    uint32_t height;
    uint32_t ncolors;
    int32_t similarity_bias;
} sixel_gpu_metal_dequant_params_t;

typedef struct sixel_gpu_metal_cached_buffer {
    id<MTLBuffer> buffer;
    NSUInteger capacity;
} sixel_gpu_metal_cached_buffer_t;

/* A lookup supplies its code and native execution operations. The runtime
 * only compiles, binds, submits and drains commands under its device lock. */
typedef struct gpu_metal_lookup_run {
    id<MTLComputePipelineState> pipeline;
    id<MTLBuffer> buffers[6];
    id<MTLBuffer> pixel_prefix;
    sixel_gpu_dither_program_t const *dither;
    char const *kernel;
    int kernel_id, rebuild, preserves_result_mask, rectangular;
    NSUInteger thread_multiple, fixed_threads;
    NSUInteger block_width, block_height, threads_per_block;
} gpu_metal_lookup_run_t;

struct gpu_metal_lookup {
    char const *const *chunks;
    char const *entry;
    SIXELSTATUS (*prepare)(gpu_metal_lookup_run_t *,
        sixel_gpu_palette_request_t const *, sixel_gpu_metal_params_t *);
    SIXELSTATUS (*build)(gpu_metal_lookup_run_t *, id<MTLCommandBuffer>,
        id<MTLBuffer>, id<MTLBuffer>, sixel_gpu_palette_request_t const *);
    void (*finish)(gpu_metal_lookup_run_t *,
        sixel_gpu_palette_request_t const *, SIXELSTATUS);
};

typedef struct gpu_metal_lookup_pipeline {
    char const *const *chunks;
    sixel_gpu_dither_program_t const *dither;
    char const *entry;
    id<MTLComputePipelineState> pipeline;
    struct gpu_metal_lookup_pipeline *next;
} gpu_metal_lookup_pipeline_t;
static gpu_metal_lookup_pipeline_t *gpu_lookup_pipelines;

static pthread_mutex_t g_sixel_gpu_metal_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> g_sixel_gpu_metal_device = nil;
static id<MTLCommandQueue> g_sixel_gpu_metal_queue = nil;
static id<MTLComputePipelineState> g_sixel_gpu_metal_dequant_pipeline = nil;
static id<MTLBuffer> g_sixel_gpu_metal_blue_noise_buffer = nil;
static id<MTLBuffer> g_sixel_gpu_metal_dummy_buffer = nil;
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_result_buffer =
    { nil, 0U };
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_pixel_buffer =
    { nil, 0U };
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_palette_buffer =
    { nil, 0U };
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_transparent_buffer =
    { nil, 0U };
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_gradient_buffer =
    { nil, 0U };
static sixel_gpu_metal_cached_buffer_t g_sixel_gpu_metal_params_buffer =
    { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_accumulation_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_accumulation_valid_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_accumulation_result_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_dequant_result_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_dequant_rgba_buffer = { nil, 0U };
static sixel_gpu_metal_cached_buffer_t
    g_sixel_gpu_metal_dequant_params_buffer = { nil, 0U };
static unsigned char g_sixel_gpu_metal_palette_shadow[
    SIXEL_PALETTE_MAX * 3U];
static NSUInteger g_sixel_gpu_metal_palette_shadow_length = 0U;
static int g_sixel_gpu_metal_palette_shadow_valid = 0;

static char const * const g_sixel_gpu_metal_source_chunks[] = {
#include <generated-metal/gpu-palette-metal-8bit-legacy-types-shader.inc.h>
#include <generated-metal/gpu-palette-metal-8bit-legacy-query-shader.inc.h>
NULL
};
static char const *const gpu_legacy_suffix[] = {
#include <generated-metal/gpu-palette-metal-8bit-legacy-pixel-shader.inc.h>
NULL
};
static char const *const gpu_dequant_source[] = {
#include <generated-metal/gpu-palette-metal-8bit-legacy-types-shader.inc.h>
#include <generated-metal/dequant-fast4-metal-8bit-shader.inc.h>
NULL
};

static void
sixel_gpu_palette_metal_set_message(char const *prefix, NSError *error)
{
    char message[512];
    char const *detail;

    message[0] = '\0';
    detail = NULL;
    if (error != nil && [error localizedDescription] != nil) {
        detail = [[error localizedDescription] UTF8String];
    }
    if (detail != NULL && detail[0] != '\0') {
        (void)snprintf(message, sizeof(message), "%s: %s", prefix, detail);
    } else {
        (void)snprintf(message, sizeof(message), "%s", prefix);
    }
    sixel_helper_set_additional_message(message);
}

static int
sixel_gpu_palette_metal_append_chunks(NSMutableString *source,
                                      char const * const *chunks)
{
    NSString *chunk;
    size_t index;

    for (index = 0U; chunks[index] != NULL; ++index) {
        chunk = [[NSString alloc]
            initWithBytes:chunks[index]
                   length:strlen(chunks[index])
                 encoding:NSUTF8StringEncoding];
        if (chunk == nil) {
            return 0;
        }
        [source appendString:chunk];
        [chunk release];
    }
    return 1;
}

static id<MTLBuffer>
sixel_gpu_metal_ensure_buffer(sixel_gpu_metal_cached_buffer_t *cache,
                              NSUInteger length)
{
    NSUInteger requested_length;

    requested_length = length > 0U ? length : 1U;
    if (cache == NULL || g_sixel_gpu_metal_device == nil) {
        return nil;
    }
    if (cache->buffer != nil && cache->capacity >= requested_length) {
        return cache->buffer;
    }
    if (cache->buffer != nil) {
        [cache->buffer release];
        cache->buffer = nil;
        cache->capacity = 0U;
    }

    cache->buffer =
        [g_sixel_gpu_metal_device
            newBufferWithLength:requested_length
                        options:MTLResourceStorageModeShared];
    if (cache->buffer == nil) {
        return nil;
    }
    cache->capacity = requested_length;
    return cache->buffer;
}


static id<MTLBuffer>
sixel_gpu_metal_upload_buffer(sixel_gpu_metal_cached_buffer_t *cache,
                              void const *bytes,
                              NSUInteger length)
{
    id<MTLBuffer> buffer;

    buffer = sixel_gpu_metal_ensure_buffer(cache, length);
    if (buffer == nil) {
        return nil;
    }
    if (bytes != NULL && length > 0U) {
        memcpy([buffer contents], bytes, length);
    }
    return buffer;
}

static id<MTLBuffer>
sixel_gpu_metal_upload_retained(sixel_gpu_metal_cached_buffer_t *cache,
    unsigned char const *bytes, sixel_gpu_palette_request_t const *request,
    size_t depth)
{
    id<MTLBuffer> buffer;
    unsigned char *dest;
    size_t stride;
    size_t row_bytes;
    size_t length;
    int y;

    /* Validation has bounded the canvas and frame before this dispatch. Pack
     * directly into the reusable shared buffer: a small desktop update must
     * not upload the entire retained canvas or allocate a staging image. The
     * synchronous command owns these packed rows until completion. */
    stride = (size_t)(request->accumulation_width != 0
        ? request->accumulation_width : request->width) * depth;
    row_bytes = (size_t)request->width * depth;
    length = request->pixel_count * depth;
    bytes += (size_t)request->accumulation_origin_y * stride +
        (size_t)request->accumulation_origin_x * depth;
    if (stride == row_bytes) {
        return sixel_gpu_metal_upload_buffer(cache, bytes, length);
    }
    buffer = sixel_gpu_metal_ensure_buffer(cache, length);
    if (buffer == nil) {
        return nil;
    }
    dest = [buffer contents];
    for (y = 0; y < request->height; ++y) {
        memcpy(dest, bytes + (size_t)y * stride, row_bytes);
        dest += row_bytes;
    }
    return buffer;
}

static id<MTLBuffer>
sixel_gpu_metal_wrap_dest_buffer(void *bytes, NSUInteger length)
{
    if (bytes == NULL || g_sixel_gpu_metal_device == nil) {
        return nil;
    }
    /* Metal requires a page-aligned region for a no-copy buffer. A caller's
     * heap allocation may share a page with unrelated objects. Leave such
     * destinations to the ordinary Metal buffer and copy-back path. */
    if (length == 0U || (uintptr_t)bytes % vm_page_size != 0U ||
            length % vm_page_size != 0U) {
        return nil;
    }

    return [g_sixel_gpu_metal_device
        newBufferWithBytesNoCopy:bytes
                           length:length
                          options:MTLResourceStorageModeShared
                      deallocator:nil];
}

static id<MTLBuffer>
sixel_gpu_metal_upload_palette(void const *bytes, NSUInteger length)
{
    id<MTLBuffer> buffer;
    int force_upload;

    buffer = nil;
    force_upload =
        g_sixel_gpu_metal_palette_buffer.buffer == nil ||
        g_sixel_gpu_metal_palette_buffer.capacity < length;
    buffer = sixel_gpu_metal_ensure_buffer(
        &g_sixel_gpu_metal_palette_buffer,
        length);
    if (buffer == nil) {
        return nil;
    }
    if (bytes == NULL || length == 0U) {
        return buffer;
    }
    if (!force_upload &&
        g_sixel_gpu_metal_palette_shadow_valid != 0 &&
        g_sixel_gpu_metal_palette_shadow_length == length &&
        length <= (NSUInteger)sizeof(g_sixel_gpu_metal_palette_shadow) &&
        memcmp(g_sixel_gpu_metal_palette_shadow, bytes, length) == 0) {
        return buffer;
    }

    memcpy([buffer contents], bytes, length);
    if (length <= (NSUInteger)sizeof(g_sixel_gpu_metal_palette_shadow)) {
        memcpy(g_sixel_gpu_metal_palette_shadow, bytes, length);
        g_sixel_gpu_metal_palette_shadow_length = length;
        g_sixel_gpu_metal_palette_shadow_valid = 1;
    } else {
        g_sixel_gpu_metal_palette_shadow_valid = 0;
        g_sixel_gpu_metal_palette_shadow_length = 0U;
    }
    return buffer;
}

/* Device selection is independent of every lookup program's compilation. */
static int
sixel_gpu_palette_metal_prepare_device_locked(void)
{
    static int done;
    static int available;
    unsigned char dummy;
    double start;

    if (done) return available;
    done = 1;
    start = sixel_trace_topic_is_enabled("metal_startup")
        ? sixel_timer_monotonic() : 0;
    dummy = 0;
    g_sixel_gpu_metal_device = MTLCreateSystemDefaultDevice();
    if (g_sixel_gpu_metal_device == nil) {
        return 0;
    }
    g_sixel_gpu_metal_queue = [g_sixel_gpu_metal_device newCommandQueue];
    if (g_sixel_gpu_metal_queue == nil) {
        return 0;
    }

    g_sixel_gpu_metal_blue_noise_buffer =
        [g_sixel_gpu_metal_device
            newBufferWithBytes:sixel_bn64
                        length:sizeof(sixel_bn64)
                       options:MTLResourceStorageModeShared];
    if (g_sixel_gpu_metal_blue_noise_buffer == nil) {
        return 0;
    }
    g_sixel_gpu_metal_dummy_buffer =
        [g_sixel_gpu_metal_device
            newBufferWithBytes:&dummy
                        length:1U
                       options:MTLResourceStorageModeShared];
    if (g_sixel_gpu_metal_dummy_buffer == nil) {
        return 0;
    }

    if (start != 0)
        sixel_trace_topic_message("metal_startup", "device ms=%.3f",
            1000.0 * (sixel_timer_monotonic() - start));
    available = 1;
    return 1;
}

void
sixel_gpu_palette_metal_prepare_fhedt_feedback_async(int method,
    int resolution, int refine, int colors)
{
    static dispatch_once_t submitted[9][3][2][2];
    int index, dither, small;

    if ((resolution != 64 && resolution != 128 && resolution != 256) ||
            (refine != 0 && refine != 1)) return;
    index = resolution == 64 ? 0 : resolution == 128 ? 1 : 2;
    dither = method == SIXEL_DIFFUSE_FS ? 0 :
        method == SIXEL_DIFFUSE_ATKINSON ? 1 :
        method == SIXEL_DIFFUSE_JAJUNI ? 2 :
        method == SIXEL_DIFFUSE_STUCKI ? 3 :
        method == SIXEL_DIFFUSE_BURKES ? 4 :
        method == SIXEL_DIFFUSE_SIERRA1 ? 5 :
        method == SIXEL_DIFFUSE_SIERRA2 ? 6 :
        method == SIXEL_DIFFUSE_SIERRA3 ? 7 : 8;
    small = resolution == 256 && colors <= 32;
    dispatch_once(&submitted[dither][index][refine][small], ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                sixel_gpu_lookup_rgbf32_program_view_t view;

                if (sixel_lookup_fhedt_metal_float32_feedback(NULL, colors,
                        resolution, refine, 0, NULL, &view) != SIXEL_OK)
                    return;
                if (dither == 0) sixel_fs_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 1)
                    sixel_atkinson_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 2)
                    sixel_jajuni_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 3)
                    sixel_stucki_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 4)
                    sixel_burkes_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 5)
                    sixel_sierra1_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 6)
                    sixel_sierra2_rgbf32_prepare_cell_lookup(&view);
                else if (dither == 7)
                    sixel_sierra3_rgbf32_prepare_cell_lookup(&view);
                else sixel_lso2_rgbf32_prepare_cell_lookup(&view);
            });
    });
}

void
sixel_gpu_palette_metal_prepare_async(int method, int lut_policy)
{
    static dispatch_once_t submitted[11][SIXEL_DIFFUSE_SIERRA3 + 1];
    int program;

    if (method < SIXEL_DIFFUSE_NONE ||
            method > SIXEL_DIFFUSE_SIERRA3) return;

    /* Device discovery and first queue setup can block on the driver.
     * Overlap them with input loading. The normal acquisition path uses
     * the same lock and remains responsible for checking availability. */
    program = 0;
    if (method != SIXEL_DIFFUSE_NONE) {
        switch (lut_policy) {
        case SIXEL_LUT_POLICY_BLOCKCULL: program = 1; break;
        case SIXEL_LUT_POLICY_5BIT: program = 2; break;
        case SIXEL_LUT_POLICY_6BIT: program = 3; break;
        case SIXEL_LUT_POLICY_GRIDLUT: program = 4; break;
        case SIXEL_LUT_POLICY_CERTLUT: program = 5; break;
        case SIXEL_LUT_POLICY_EYTZINGER: program = 6; break;
        case SIXEL_LUT_POLICY_VPTREE: program = 7; break;
        case SIXEL_LUT_POLICY_RBC: program = 8; break;
        case SIXEL_LUT_POLICY_MAHALANOBIS: program = 9; break;
        case SIXEL_LUT_POLICY_DELAUNAY: program = 10; break;
        default: break;
        }
    }
    dispatch_once(&submitted[program][method], ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                @autoreleasepool {
                    int available;

                    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
                    available = sixel_gpu_palette_metal_prepare_device_locked();
                    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
                    if (available && method != SIXEL_DIFFUSE_NONE)
                        sixel_gpu_palette_prepare_rgbf32(method, lut_policy);
                }
            });
    });
}

#if __has_include(<Metal/MTLResidencySet.h>)
id<MTLResidencySet>
sixel_gpu_metal_new_residency_set(id<MTLDevice> device)
{
    MTLResidencySetDescriptor *descriptor;
    id<MTLResidencySet> residency;

    /* Paravirtual devices can report a compatible GPU family without
     * implementing residency sets. Metal API Validation aborts on creation
     * in that case. Ordinary command submission works without a set. */
    if ((![device supportsFamily:MTLGPUFamilyApple6] &&
            ![device supportsFamily:MTLGPUFamilyMetal3]) ||
            [[device name] localizedCaseInsensitiveContainsString:
                @"paravirtual"]) {
        return nil;
    }

    descriptor = [MTLResidencySetDescriptor new];
    residency = [device newResidencySetWithDescriptor:descriptor error:NULL];
    [descriptor release];
    return residency;
}
#endif

/* CPU-filled frames request residency ahead of their first GPU consumer.
 * GPU producers bind a shared output directly without that CPU-side
 * residency work. Keep one idle buffer for each producer. */
typedef struct sixel_gpu_metal_frame_storage {
    id<MTLBuffer> buffer;
    int cpu_producer;
#if __has_include(<Metal/MTLResidencySet.h>)
    id<MTLResidencySet> residency;
#endif
} sixel_gpu_metal_frame_storage_t;

static pthread_mutex_t g_sixel_gpu_metal_frame_lock = PTHREAD_MUTEX_INITIALIZER;
static sixel_gpu_metal_frame_storage_t *g_sixel_gpu_metal_idle_frames[2];
enum { SIXEL_METAL_FRAME_CACHE_LIMIT = 32 * 1024 * 1024 };

static void
sixel_gpu_metal_destroy_frame_storage(sixel_gpu_metal_frame_storage_t *frame)
{
    if (frame == NULL) return;
#if __has_include(<Metal/MTLResidencySet.h>)
    [frame->residency release];
#endif
    [frame->buffer release];
    free(frame);
}

SIXEL_INTERNAL_API void *
sixel_gpu_metal_allocate_frame_pixels(size_t bytes, void *volatile *storage,
                                     int cpu_producer)
{
    sixel_gpu_metal_frame_storage_t *frame;
    sixel_gpu_metal_frame_storage_t **idle;
    id<MTLDevice> device;

    *storage = NULL;
    frame = NULL;
    idle = &g_sixel_gpu_metal_idle_frames[!!cpu_producer];
    (void)pthread_mutex_lock(&g_sixel_gpu_metal_frame_lock);
    if (*idle != NULL && [(*idle)->buffer length] == bytes) {
        frame = *idle;
        *idle = NULL;
    }
    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_frame_lock);

    @autoreleasepool {
        if (frame == NULL) {
            frame = calloc(1, sizeof(*frame));
            if (frame == NULL) return NULL;
            frame->cpu_producer = !!cpu_producer;
            device = MTLCreateSystemDefaultDevice();
            if (bytes <= [device maxBufferLength]) {
                frame->buffer = [device newBufferWithLength:bytes
                    options:MTLResourceStorageModeShared];
            }
#if __has_include(<Metal/MTLResidencySet.h>)
            if (@available(macOS 15.0, iOS 18.0, *)) {
                if (cpu_producer && frame->buffer != nil &&
                        bytes <= SIXEL_METAL_FRAME_CACHE_LIMIT) {
                    frame->residency =
                        sixel_gpu_metal_new_residency_set(device);
                    [frame->residency addAllocation:frame->buffer];
                    [frame->residency commit];
                }
            }
#endif
            [device release];
            if (frame->buffer == nil) {
                sixel_gpu_metal_destroy_frame_storage(frame);
                return NULL;
            }
        }
#if __has_include(<Metal/MTLResidencySet.h>)
        if (@available(macOS 15.0, iOS 18.0, *)) {
            /* Request residency before the CPU fills and samples the frame. */
            [frame->residency requestResidency];
        }
#endif
        *storage = frame;
        return [frame->buffer contents];
    }
}

SIXEL_INTERNAL_API void *
sixel_gpu_metal_frame_input(void *storage)
{
    sixel_gpu_metal_frame_storage_t *frame;

    frame = storage;
    return frame == NULL ? NULL : frame->buffer;
}

SIXEL_INTERNAL_API void
sixel_gpu_metal_release_frame_pixels(void *storage)
{
    sixel_gpu_metal_frame_storage_t *frame, *old;
    sixel_gpu_metal_frame_storage_t **idle;

    frame = storage;
    if (frame == NULL) return;
#if __has_include(<Metal/MTLResidencySet.h>)
    if (@available(macOS 15.0, iOS 18.0, *)) {
        [frame->residency endResidency];
    }
#endif
    if ([frame->buffer length] > SIXEL_METAL_FRAME_CACHE_LIMIT) {
        sixel_gpu_metal_destroy_frame_storage(frame);
        return;
    }
    idle = &g_sixel_gpu_metal_idle_frames[frame->cpu_producer];
    (void)pthread_mutex_lock(&g_sixel_gpu_metal_frame_lock);
    old = *idle;
    *idle = frame;
    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_frame_lock);
    sixel_gpu_metal_destroy_frame_storage(old);
}

id<MTLBuffer>
sixel_gpu_metal_borrow_pages(id<MTLDevice> device, void const *pixels,
    size_t size, size_t stride, size_t *borrowed)
{
    mach_vm_address_t address, start;
    mach_vm_size_t region_size;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t info_count;
    mach_port_t object;
    kern_return_t result;
    id<MTLBuffer> buffer;
    size_t length;

    *borrowed = 0;
    if (pixels == NULL || stride == 0 || stride > vm_page_size) return nil;
    if (![device respondsToSelector:@selector(hasUnifiedMemory)] ||
            ![(id<SixelMetalUnifiedMemory>)device hasUnifiedMemory]) {
        return nil;
    }
    if ((uintptr_t)pixels % vm_page_size != 0) return nil;
    /* Map only complete pages and packed elements inside the view. */
    length = size - size % vm_page_size;
    while (length % stride != 0) length -= vm_page_size;
    if (length == 0) return nil;

    address = (mach_vm_address_t)(uintptr_t)pixels;
    start = address;
    info_count = VM_REGION_BASIC_INFO_COUNT_64;
    object = MACH_PORT_NULL;
    result = mach_vm_region(mach_task_self(), &start, &region_size,
        VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &info_count, &object);
    if (object != MACH_PORT_NULL)
        (void)mach_port_deallocate(mach_task_self(), object);
    if (result != KERN_SUCCESS || start > address ||
            address - start > region_size ||
            (info.protection & (VM_PROT_READ | VM_PROT_WRITE)) !=
                (VM_PROT_READ | VM_PROT_WRITE)) {
        return nil;
    }
    if (length > region_size - (address - start)) {
        /* A frame can span several VM regions. Keep the complete pages
         * and elements inside the first region for zero-copy access. */
        length = (size_t)(region_size - (address - start));
        length -= length % vm_page_size;
        while (length % stride != 0) length -= vm_page_size;
        if (length == 0) return nil;
    }
    buffer = [device newBufferWithBytesNoCopy:(void *)pixels length:length
        options:MTLResourceStorageModeShared deallocator:nil];
    if (buffer != nil) *borrowed = length;
    return buffer;
}

static id<MTLComputePipelineState>
gpu_metal_lookup_pipeline(char const *const *chunks,
    sixel_gpu_dither_program_t const *dither, char const *entry)
{
    gpu_metal_lookup_pipeline_t *cached;
    NSMutableString *source;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;
    size_t i;

    if (dither == NULL || dither->legacy_metal_count == 0) return nil;
    for (cached = gpu_lookup_pipelines; cached != NULL; cached = cached->next)
        if (cached->chunks == chunks && cached->dither == dither &&
                strcmp(cached->entry, entry) == 0) return cached->pipeline;
    if (!sixel_gpu_palette_metal_prepare_device_locked()) return nil;
    cached = calloc(1, sizeof(*cached));
    if (cached == NULL) return nil;
    cached->chunks = chunks;
    cached->dither = dither;
    cached->entry = entry;
    source = [[NSMutableString alloc] init];
    if (source == nil) goto fail;
    if (!sixel_gpu_palette_metal_append_chunks(source,
            g_sixel_gpu_metal_source_chunks)) {
        [source release];
        goto fail;
    }
    for (i = 0; i < dither->legacy_metal_count; ++i)
        [source appendString:@(dither->legacy_metal[i])];
    if (!sixel_gpu_palette_metal_append_chunks(source, gpu_legacy_suffix) ||
            !sixel_gpu_palette_metal_append_chunks(source, chunks)) {
        [source release];
        goto fail;
    }
    error = nil;
    library = [g_sixel_gpu_metal_device newLibraryWithSource:source
        options:nil error:&error];
    [source release];
    if (library == nil) {
        sixel_gpu_palette_metal_set_message(
            "gpu lookup: Metal compilation failed", error);
        goto fail;
    }
    function = [library newFunctionWithName:@(entry)];
    if (function != nil) {
        cached->pipeline = [g_sixel_gpu_metal_device
            newComputePipelineStateWithFunction:function error:&error];
        [function release];
    }
    [library release];
    if (cached->pipeline == nil) goto fail;
    /* A failed asynchronous prepare must leave the runtime free to retry. */
    cached->next = gpu_lookup_pipelines;
    gpu_lookup_pipelines = cached;
    return cached->pipeline;

fail:
    free(cached);
    return nil;
}

static int
sixel_gpu_dequant_metal_prepare_locked(void)
{
    NSMutableString *source;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    NSError *error;

    if (g_sixel_gpu_metal_dequant_pipeline != nil) return 1;
    if (!sixel_gpu_palette_metal_prepare_device_locked()) return 0;
    error = nil;
    source = [[NSMutableString alloc] init];
    if (source == nil) return 0;
    if (!sixel_gpu_palette_metal_append_chunks(source, gpu_dequant_source)) {
        [source release];
        return 0;
    }
    library = [g_sixel_gpu_metal_device newLibraryWithSource:source
        options:nil error:&error];
    [source release];
    if (library == nil) return 0;
    function = [library newFunctionWithName:@"sixel_gpu_dequant_fast4_rgba"];
    if (function != nil) {
        g_sixel_gpu_metal_dequant_pipeline = [g_sixel_gpu_metal_device
            newComputePipelineStateWithFunction:function error:&error];
        [function release];
    }
    [library release];
    return g_sixel_gpu_metal_dequant_pipeline != nil;
}

int
sixel_gpu_palette_metal_is_available(void)
{
    int available;

    available = 0;
    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
    available = sixel_gpu_palette_metal_prepare_device_locked();
    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
    return available;
}

static void
sixel_gpu_palette_metal_fill_params(
    sixel_gpu_metal_params_t *params,
    sixel_gpu_palette_request_t const *request)
{
    memset(params, 0, sizeof(*params));
    params->accumulation_stride = (uint32_t)(request->retained_rgb != NULL
        ? request->accumulation_width : request->width);
    params->accumulation_origin = request->retained_rgb != NULL
        ? (uint32_t)((size_t)request->accumulation_origin_y *
            request->accumulation_width + request->accumulation_origin_x) : 0;
    params->pixel_count = (uint32_t)request->pixel_count;
    params->width = (uint32_t)request->width;
    params->height = (uint32_t)request->height;
    params->ncolors = (uint32_t)request->ncolors;
    params->positional_strength = request->positional_strength;
    if (request->transparent_mask != NULL &&
            request->transparent_keycolor >= 0 &&
            request->transparent_keycolor < SIXEL_PALETTE_MAX) {
        params->has_transparent = 1U;
        params->transparent_size = (uint32_t)request->transparent_mask_size;
        params->transparent_keycolor =
            (uint32_t)request->transparent_keycolor;
    }
    if (request->has_6delta_accumulation != 0 &&
            request->accumulation_pixels != NULL &&
            request->accumulation_keycolor >= 0 &&
            request->accumulation_keycolor < SIXEL_PALETTE_MAX) {
        params->has_6delta = 1U;
        params->accumulation_pixel_count =
            (uint32_t)request->pixel_count;
        params->accumulation_valid_mask_size =
            request->accumulation_valid_mask != NULL
                ? (uint32_t)request->pixel_count : 0U;
        params->accumulation_keycolor =
            (uint32_t)request->accumulation_keycolor;
        params->sixdelta_threshold =
            (uint32_t)request->sixdelta_threshold;
        params->sixdelta_metric = (uint32_t)request->sixdelta_metric;
        params->sixdelta_compare = (uint32_t)request->sixdelta_compare;
        if (request->residual_mask != NULL) {
            params->residual_columns = request->residual_mask->columns;
            params->residual_rows = request->residual_mask->rows;
            params->residual_tiled = request->residual_mask->tiled;
            params->residual_threshold = request->residual_mask->threshold;
            params->residual_variable = request->residual_mask->variable;
            sixel_delta_pack_levels(params->residual_levels,
                request->residual_mask->variable
                    ? request->residual_mask->levels : NULL, 4096U);
            memcpy(params->residual_cells, request->residual_mask->cells,
                   sizeof(params->residual_cells));
        }
        params->accumulation_result_mask_size =
            (uint32_t)request->accumulation_result_mask_size;
        /* Lookup keeps its working palette; only keep uses emitted colors.
         * Embed this palette-sized view in the existing parameter upload. */
        memcpy(params->sixdelta_palette,
               request->sixdelta_comparison_palette != NULL
                   ? request->sixdelta_comparison_palette : request->palette,
               (size_t)request->ncolors * 3U);
    }
    params->bluenoise_strength = request->bluenoise_strength;
    params->bluenoise_gradient_factor = request->bluenoise_gradient_factor;
    params->bluenoise_phase_x = (int32_t)request->bluenoise_phase_x;
    params->bluenoise_phase_y = (int32_t)request->bluenoise_phase_y;
    params->bluenoise_channel_rgb =
        request->bluenoise_channel_rgb != 0 ? 1U : 0U;
    params->gradient_size = (uint32_t)request->bluenoise_gradient_map_size;
    params->gradient_width = (uint32_t)request->bluenoise_gradient_width;
    params->gradient_height = (uint32_t)request->bluenoise_gradient_height;
}

#include "lookup-policy-none-metal-8bit-host.inc.h"

SIXEL_INTERNAL_API void
sixel_gpu_palette_metal_prepare_none_8bit_async(void)
{
    static dispatch_once_t submitted;

    dispatch_once(&submitted, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
            ^{
                gpu_metal_lookup_t const *lookup;
                double start;

                @autoreleasepool {
                    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
                    if (sixel_gpu_palette_metal_prepare_device_locked()) {
                        start = sixel_trace_topic_is_enabled("metal_startup")
                            ? sixel_timer_monotonic() : 0;
                        lookup = sixel_lookup_none_gpu_metal();
                        (void)gpu_metal_lookup_pipeline(lookup->chunks,
                            sixel_gpu_dither_byte_program(SIXEL_DIFFUSE_NONE),
                            lookup->entry);
                        if (start != 0)
                            sixel_trace_topic_message("metal_startup",
                                "8bit_delta_preparation ms=%.3f",
                                1000.0 * (sixel_timer_monotonic() - start));
                    }
                    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
                }
            });
    });
}

#include "lookup-policy-5bit-metal-8bit-host.inc.h"
#include "lookup-policy-6bit-metal-8bit-host.inc.h"
#include "lookup-policy-gridlut-metal-8bit-host.inc.h"
#include "lookup-policy-delaunay-metal-8bit-host.inc.h"

SIXELSTATUS
sixel_gpu_metal_record_rgb8_point(id<MTLCommandBuffer> command,
    id<MTLBuffer> pixels, id<MTLBuffer> palette, id<MTLBuffer> count,
    NSUInteger count_offset, id<MTLBuffer> indexes,
    unsigned int width, unsigned int height, int lookup_policy,
    int color_limit, sixel_gpu_palette_request_t const *position)
{
    sixel_gpu_metal_params_t params;
    sixel_gpu_palette_request_t request, effective;
    sixel_gpu_dither_program_t const *dither;
    id<MTLComputePipelineState> pipeline, builder;
    id<MTLComputeCommandEncoder> encoder;
    id<MTLBlitCommandEncoder> blit;
    id<MTLBuffer> uniform, noise;
    NSUInteger lanes, noise_bytes;
    unsigned int slot, size, table_slot;
    char const *entry;
    char const *const *chunks;
    id<MTLComputePipelineState> delaunay_builders[3];
    char const *name;
    gpu_metal_lookup_t const *lookup;
    id<MTLBuffer> table;
    SIXELSTATUS status;
    int five, six, grid, delaunay;

    five = lookup_policy == SIXEL_LUT_POLICY_5BIT;
    six = lookup_policy == SIXEL_LUT_POLICY_6BIT;
    grid = lookup_policy == SIXEL_LUT_POLICY_GRIDLUT;
    delaunay = lookup_policy == SIXEL_LUT_POLICY_DELAUNAY;
    lookup = five ? &lookup5_metal : six ? &lookup6_metal :
        grid ? &gridlut_metal : delaunay ? &delaunay_metal : &none_metal;
    dither = position != NULL ? position->dither_program :
        &sixel_dither_none_metal_8bit_program;
    if (dither == NULL)
        return SIXEL_FALSE;
    if (position != NULL)
        request = *position;
    else
        memset(&request, 0, sizeof(request));
    request.width = (int)width;
    request.height = (int)height;
    request.pixel_count = (size_t)width * height;
    status = dither->resolve(&effective, &request);
    if (status != SIXEL_OK || effective.bluenoise_gradient_factor != 0.0f)
        return SIXEL_FALSE;
    entry = grid && position == NULL ? gridlut_metal_plain_entry :
        lookup->entry;
    name = five ? "5bit" : six ? "6bit" : grid ? "gridlut" :
        delaunay ? "delaunay" : "none";
    chunks = delaunay && position != NULL ? delaunay_metal_voxel_chunks :
        lookup->chunks;
    builder = nil;
    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
    pipeline = gpu_metal_lookup_pipeline(chunks, dither, entry);
    if (five && pipeline != nil && !sixel_gpu_lookup5_prepare())
        pipeline = nil;
    if (six && pipeline != nil && !sixel_gpu_lookup6_prepare())
        pipeline = nil;
    if (grid && pipeline != nil)
        builder = gpu_metal_lookup_pipeline(lookup->chunks,
            dither, gridlut_metal_builder_entry);
    if (delaunay && pipeline != nil &&
            !delaunay_metal_prepare_builders(chunks, dither,
                delaunay_builders, color_limit, position != NULL))
        pipeline = nil;
    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
    if (pipeline == nil || (grid && builder == nil) ||
            command.device != pipeline.device)
        return SIXEL_FALSE;

    sixel_gpu_palette_metal_fill_params(&params, &effective);
    noise = nil;
    if (effective.bluenoise_tile != NULL) {
        noise_bytes = (NSUInteger)effective.bluenoise_size *
            effective.bluenoise_size;
        noise = [[command.device newBufferWithBytes:effective.bluenoise_tile
            length:noise_bytes
            options:MTLResourceStorageModeShared] autorelease];
        if (noise == nil)
            return SIXEL_BAD_ALLOCATION;
    }
    uniform = [[command.device newBufferWithBytes:&params
        length:sizeof(params)
        options:MTLResourceStorageModeShared] autorelease];
    if (uniform == nil)
        return SIXEL_BAD_ALLOCATION;
    blit = [command blitCommandEncoder];
    if (blit == nil)
        return SIXEL_RUNTIME_ERROR;
    [blit copyFromBuffer:count sourceOffset:count_offset toBuffer:uniform
        destinationOffset:offsetof(sixel_gpu_metal_params_t, ncolors)
        size:sizeof(params.ncolors)];
    [blit endEncoding];

    table = nil;
    if (five || six || grid || delaunay) {
        if (delaunay)
            size = (position != NULL ?
                delaunay_metal_cell_count(color_limit) * 12U :
                137472U) * sizeof(uint32_t);
        else
            size = five ? 32768U : six ? 262144U : 4096U * 65U;
        table = [[command.device newBufferWithLength:size
            options:MTLResourceStorageModePrivate] autorelease];
        if (table == nil)
            return SIXEL_BAD_ALLOCATION;
        if (five)
            status = sixel_gpu_lookup5_encode(command, palette, table,
                                               0, count, count_offset);
        else if (six)
            status = sixel_gpu_lookup6_encode(command, palette, table,
                                               0, count, count_offset);
        else if (delaunay)
            status = delaunay_metal_record_build(command, palette, uniform,
                table, delaunay_builders, color_limit, position != NULL);
        else
            status = gridlut_metal_record_build(command, builder, palette,
                                                uniform, table);
        if (status != SIXEL_OK)
            return status;
    }

    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return SIXEL_RUNTIME_ERROR;
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:indexes offset:0 atIndex:0];
    [encoder setBuffer:pixels offset:0 atIndex:1];
    [encoder setBuffer:palette offset:0 atIndex:2];
    // Opaque full-frame application leaves mask and delta disabled.
    for (slot = 3; slot <= 9; ++slot)
        [encoder setBuffer:uniform offset:0 atIndex:slot];
    if (noise != nil)
        [encoder setBuffer:noise offset:0 atIndex:4];
    if (grid && position == NULL) {
        [encoder setBuffer:pixels offset:0 atIndex:10];
        [encoder setBytes:&params.pixel_count length:sizeof(params.pixel_count)
                  atIndex:11];
    }
    if (table != nil) {
        table_slot = grid ? 14U : 15U;
        [encoder setBuffer:table offset:0 atIndex:table_slot];
    }
    lanes = pipeline.threadExecutionWidth * 4U;
    [encoder dispatchThreadgroups:
        MTLSizeMake((params.pixel_count + lanes - 1U) / lanes, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
    [encoder endEncoding];
    sixel_trace_topic_message("palette_resident",
        "LSXMETALRECORD1|precision=8bit|dither=%s|lookup=%s",
        dither->name, name);
    return SIXEL_OK;
}

#include "lookup-policy-fhedt-metal-8bit-host.inc.h"
#include "lookup-policy-eytzinger-metal-8bit-host.inc.h"
#include "lookup-policy-blockcull-metal-8bit-host.inc.h"

#include "gpu-palette-metal-program.inc.h"

/* An indexed frame in this device's shared storage is its own result
 * buffer: the kernel writes the frame in place, with no wrap or copy. */
static id<MTLBuffer>
sixel_gpu_metal_frame_buffer(sixel_gpu_buffer_interface_t *buffer,
                             void const *memory,
                             NSUInteger length)
{
    id<MTLBuffer> native;

    native = sixel_gpu_metal_buffer(&gpu_device, buffer);
    if (native == nil || [native contents] != memory ||
            [native length] < length) {
        return nil;
    }
    return native;
}

/* Commands own their encoded resources. Keep a bounded window alive until
 * completion, including after producer cancellation or consumer failure.
 * Per-slot validation flags prevent a later failed range from poisoning an
 * earlier completed range. Slots occupy separate CPU cache lines. */
#define SIXEL_GPU_RANGE_WINDOW 3
#define SIXEL_GPU_RANGE_FLAG_STRIDE 256U

typedef struct sixel_gpu_metal_dispatch {
    id<MTLComputePipelineState> pipeline;
    id<MTLBuffer> buffers[18];
    int generic;
    int opaque;
    int rectangular;
    NSUInteger thread_multiple, fixed_threads;
    NSUInteger block_width, block_height, threads_per_block;
    int result_direct;
    int accumulation_direct;
} sixel_gpu_metal_dispatch_t;

typedef struct sixel_gpu_metal_range {
    id<MTLCommandBuffer> command;
    uint64_t submitted;
    int first;
    int rows;
    int completed;
    unsigned int sequence;
} sixel_gpu_metal_range_t;

static SIXELSTATUS
sixel_gpu_metal_apply_ranges(sixel_gpu_palette_request_t const *request,
    sixel_gpu_metal_dispatch_t const *dispatch,
    id<MTLCommandBuffer> initial_command,
    id<MTLComputeCommandEncoder> initial_encoder)
{
    sixel_gpu_metal_range_t ranges[SIXEL_GPU_RANGE_WINDOW];
    sixel_gpu_metal_range_t *range;
    sixel_gpu_palette_test_hooks_t *hooks;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger threads;
    NSUInteger count;
    NSUInteger groups;
    NSUInteger flag_offset;
    NSUInteger tile_width, tile_height;
    uint32_t limits[2];
    uint32_t *invalid;
    size_t offset;
    size_t length;
    int trace_wait;
    int streamed;
    int chunk;
    int next;
    int head;
    int pending;
    int slot;
    int i;
    unsigned int submitted;
    SIXELSTATUS status;

    memset(ranges, 0, sizeof(ranges));
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    hooks = request->test_hooks;
    streamed = dispatch->generic && request->rows_ready != NULL &&
        request->rows_per_chunk > 0 &&
        request->rows_per_chunk < request->height;
    chunk = streamed ? request->rows_per_chunk : request->height;
    next = head = pending = 0;
    submitted = 0;
    encoder = initial_encoder;
    command = initial_command;
    status = SIXEL_OK;
    invalid = dispatch->generic ? [dispatch->buffers[17] contents] : NULL;
    threads = [dispatch->pipeline maxTotalThreadsPerThreadgroup];
    if (threads > 256U) threads = 256U;
    if (dispatch->thread_multiple != 0)
        threads -= threads % dispatch->thread_multiple;
    if (dispatch->fixed_threads != 0) threads = dispatch->fixed_threads;
    if (threads == 0U) threads = 1U;
    tile_width = tile_height = 1U;
    if (dispatch->rectangular) {
        tile_width = [dispatch->pipeline threadExecutionWidth];
        if (threads >= 4U * tile_width) tile_height = 4U;
    }

    while (next < request->height || pending != 0) {
        while (next < request->height && pending < SIXEL_GPU_RANGE_WINDOW) {
            if (request->cancel != NULL &&
                    request->cancel(request->cancel_context)) {
                status = SIXEL_INTERRUPTED;
                goto end;
            }
            slot = (head + pending) % SIXEL_GPU_RANGE_WINDOW;
            range = &ranges[slot];
            range->first = next;
            range->rows = request->height - next;
            if (range->rows > chunk) range->rows = chunk;
            range->completed = 0;
            range->sequence = submitted;
            if (submitted != 0) {
                command = [g_sixel_gpu_metal_queue commandBuffer];
                encoder = [command computeCommandEncoder];
            }
            if (command == nil || encoder == nil ||
                    (hooks != NULL && hooks->fault == 2 &&
                     hooks->fault_after_chunks == submitted)) {
                status = SIXEL_RUNTIME_ERROR;
                goto end;
            }
            [encoder setComputePipelineState:dispatch->pipeline];
            for (i = 0; i < (dispatch->generic ? 18 : 16); ++i) {
                flag_offset = i == 17
                    ? (NSUInteger)slot * SIXEL_GPU_RANGE_FLAG_STRIDE : 0U;
                [encoder setBuffer:dispatch->buffers[i]
                    offset:flag_offset atIndex:(NSUInteger)i];
            }
            limits[0] = (uint32_t)((size_t)next * request->width);
            limits[1] = (uint32_t)((size_t)range->rows * request->width);
            count = limits[1];
            if (dispatch->generic) {
                /* The previous use of this slot has completed and released
                 * its command before the CPU clears the validation flag. */
                invalid[slot * (SIXEL_GPU_RANGE_FLAG_STRIDE / 4U)] = 0;
                if (dispatch->opaque) {
                    limits[0] = (uint32_t)range->first;
                    limits[1] = (uint32_t)range->rows;
                }
                [encoder setBytes:limits length:sizeof(limits) atIndex:18];
            }
            if (dispatch->threads_per_block != 0) {
                count = ((request->width + dispatch->block_width - 1U) /
                    dispatch->block_width) *
                    ((request->height + dispatch->block_height - 1U) /
                    dispatch->block_height) * dispatch->threads_per_block;
            }
            groups = (count + threads - 1U) / threads;
            if (dispatch->rectangular) {
                [encoder dispatchThreadgroups:MTLSizeMake(
                    ((NSUInteger)request->width + tile_width - 1U) /
                        tile_width,
                    ((NSUInteger)range->rows + tile_height - 1U) /
                        tile_height, 1U)
                    threadsPerThreadgroup:MTLSizeMake(tile_width, tile_height,
                        1U)];
            } else {
                [encoder dispatchThreadgroups:MTLSizeMake(groups, 1U, 1U)
                    threadsPerThreadgroup:MTLSizeMake(threads, 1U, 1U)];
            }
            [encoder endEncoding];
            encoder = nil;
            range->command = [command retain];
            if (trace_wait) range->submitted = sixel_gpu_metal_host_tick();
            [command commit];
            ++submitted;
            ++pending;
            next += range->rows;
            if (hooks != NULL) {
                hooks->submitted_chunks = submitted;
                if ((unsigned int)pending > hooks->peak_inflight) {
                    hooks->peak_inflight = (unsigned int)pending;
                }
            }
        }
        range = &ranges[head];
        [range->command waitUntilCompleted];
        if (trace_wait) {
            sixel_gpu_metal_trace_wait(range->command, "8bit", range->submitted,
                                      sixel_gpu_metal_host_tick());
        }
        sixel_gpu_statistics_record_metal(range->command);
        range->completed = 1;
        if (hooks != NULL) ++hooks->completed_chunks;
        if ([range->command status] != MTLCommandBufferStatusCompleted ||
                (hooks != NULL && hooks->fault == 3 &&
                 hooks->fault_after_chunks == range->sequence)) {
            sixel_gpu_palette_metal_set_message(
                "gpu palette apply: Metal command failed",
                [range->command error]);
            status = SIXEL_RUNTIME_ERROR;
            goto end;
        }
        if (invalid != NULL &&
                invalid[head * (SIXEL_GPU_RANGE_FLAG_STRIDE / 4U)] != 0) {
            status = SIXEL_LOGIC_ERROR;
            goto end;
        }
        if (request->cancel != NULL &&
                request->cancel(request->cancel_context)) {
            status = SIXEL_INTERRUPTED;
            goto end;
        }
        offset = (size_t)range->first * request->width;
        length = (size_t)range->rows * request->width;
        if (!dispatch->result_direct) {
            memcpy(request->dest + offset,
                (unsigned char *)[dispatch->buffers[0] contents] + offset,
                length);
        }
        if (request->accumulation_result_mask != NULL &&
                !dispatch->accumulation_direct) {
            memcpy(request->accumulation_result_mask + offset,
                (unsigned char *)[dispatch->buffers[9] contents] + offset,
                length);
        }
        if (streamed) {
            /* The callback runs on the caller, never a Metal completion
             * thread. It may block on CPU band backpressure; at most two
             * later commands continue while this completed prefix is used. */
            status = request->rows_ready(request->rows_context,
                range->first + range->rows);
            if (status != SIXEL_OK) goto end;
            if (hooks != NULL) {
                hooks->notified_rows =
                    (unsigned int)(range->first + range->rows);
            }
        }
        [range->command release];
        range->command = nil;
        head = (head + 1) % SIXEL_GPU_RANGE_WINDOW;
        --pending;
    }
end:
    /* Never return a borrowed buffer, finish a lookup lease, or recycle the
     * shared backend scratch while any submitted command can still write. */
    if (encoder != nil) [encoder endEncoding];
    for (i = 0; i < SIXEL_GPU_RANGE_WINDOW; ++i) {
        if (ranges[i].command == nil) continue;
        [ranges[i].command waitUntilCompleted];
        if (!ranges[i].completed) {
            sixel_gpu_statistics_record_metal(ranges[i].command);
        }
        if (!ranges[i].completed && hooks != NULL) {
            ++hooks->completed_chunks;
        }
        [ranges[i].command release];
    }
    return status;
}

/* The lookup plan has already leased a table. Plain kernels bind only
 * that workspace and the input and output planes. */
static SIXELSTATUS
sixel_gpu_metal_apply_plain(sixel_gpu_palette_request_t const *r,
    sixel_gpu_program_t const *program,
    sixel_gpu_lookup_binding_view_t const *binding)
{
    struct {
        uint32_t count, input_tail, index_tail;
    } params;
    sixel_gpu_lookup_program_view_t const *view;
    sixel_gpu_lookup_build_pass_t const *pass;
    id<MTLBuffer> source, dest, tail, index_tail, table;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    id<MTLComputePipelineState> pipeline;
    size_t bytes, borrowed, uploaded, direct, i;
    NSUInteger threads;
    uint32_t zero;
    uint64_t submitted;
    uintptr_t input_address, output_address;
    int trace;
    SIXELSTATUS status;

    view = &program->view;
    table = ((gpu_native_buffer_t *)binding->workspace)->native;
    status = SIXEL_BAD_ALLOCATION;
    bytes = r->pixel_count * 3U;
    zero = 0U;
    trace = sixel_trace_topic_is_enabled("gpu_wait");
    source = r->metal_input;
    if (source != nil && [source device] == g_sixel_gpu_metal_device &&
            [source contents] == r->pixels && [source length] >= bytes) {
        [source retain];
        borrowed = bytes;
    } else {
        source = sixel_gpu_metal_borrow_pages(g_sixel_gpu_metal_device,
            r->pixels, bytes, 3U, &borrowed);
    }
    dest = [sixel_gpu_metal_frame_buffer(r->dest_buffer, r->dest,
                                       r->pixel_count) retain];
    direct = dest == nil ? 0U : r->pixel_count;
    if (dest == nil && r->dest_scratch)
        dest = sixel_gpu_metal_borrow_pages(g_sixel_gpu_metal_device, r->dest,
            r->pixel_count, 1U, &direct);
    input_address = (uintptr_t)r->pixels;
    output_address = (uintptr_t)r->dest;
    /* Public destinations may alias the input. Stage their indexes until
     * reads from the borrowed RGB pages have completed. */
    if (source != nil && (output_address >= input_address
            ? output_address - input_address < bytes
            : input_address - output_address < r->pixel_count)) {
        [dest release];
        dest = nil;
        direct = 0U;
    }
    uploaded = bytes - borrowed;
    tail = uploaded == 0U ? source : sixel_gpu_metal_upload_buffer(
        &g_sixel_gpu_metal_pixel_buffer, r->pixels + borrowed, uploaded);
    index_tail = direct == r->pixel_count ? dest :
        sixel_gpu_metal_ensure_buffer(&g_sixel_gpu_metal_result_buffer,
                                      r->pixel_count - direct);
    if (tail == nil || index_tail == nil) goto end;

    command = [g_sixel_gpu_metal_queue commandBuffer];
    encoder = [command computeCommandEncoder];
    if (encoder == nil) goto end;
    [encoder setBytes:&view->ncolors length:sizeof(uint32_t) atIndex:1];
    [encoder setBuffer:table offset:0 atIndex:3];
    if (binding->needs_build) {
        [encoder setBytes:view->palette length:view->ncolors * 3U atIndex:0];
        [encoder setBytes:view->constants_size == 0 ? &zero : view->constants
            length:view->constants_size == 0 ? sizeof(zero)
                : view->constants_size atIndex:2];
        for (i = 0; i < view->build_pass_count; ++i) {
            pass = &view->build_passes[i];
            [encoder setComputePipelineState:program->compiled->pipelines[i]];
            [encoder dispatchThreadgroups:
                MTLSizeMake(pass->groups[0], pass->groups[1], pass->groups[2])
                threadsPerThreadgroup:MTLSizeMake(pass->threads[0],
                    pass->threads[1], pass->threads[2])];
        }
    }
    params.count = (uint32_t)r->pixel_count;
    params.input_tail = source == nil ? params.count :
        (uint32_t)(borrowed / 3U);
    params.index_tail = dest == nil ? params.count : (uint32_t)direct;
    pipeline = [program->compiled->pipelines lastObject];
    [encoder setComputePipelineState:pipeline];
    [encoder setBytes:&params length:sizeof(params) atIndex:4];
    [encoder setBuffer:source == nil ? tail : source offset:0 atIndex:5];
    [encoder setBuffer:tail offset:0 atIndex:6];
    [encoder setBuffer:dest == nil ? index_tail : dest offset:0 atIndex:7];
    [encoder setBuffer:index_tail offset:0 atIndex:8];
    threads = [pipeline threadExecutionWidth] * 8U;
    if (threads > [pipeline maxTotalThreadsPerThreadgroup])
        threads = [pipeline threadExecutionWidth];
    [encoder dispatchThreadgroups:
        MTLSizeMake((r->pixel_count - 1U) / threads + 1U, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
    [encoder endEncoding];
    submitted = trace ? sixel_gpu_metal_host_tick() : 0U;
    [command commit];
    [command waitUntilCompleted];
    if (trace)
        sixel_gpu_metal_trace_wait(command, "8bit.plain", submitted,
                                   sixel_gpu_metal_host_tick());
    sixel_gpu_statistics_record_metal(command);
    status = SIXEL_RUNTIME_ERROR;
    if ([command status] != MTLCommandBufferStatusCompleted) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal plain lookup command failed.");
        goto end;
    }
    if (direct < r->pixel_count)
        memcpy(r->dest + direct, [index_tail contents],
               r->pixel_count - direct);
    if (r->accumulation_result_mask != NULL)
        memset(r->accumulation_result_mask, 0, r->pixel_count);
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|kernel=%s\n"
            "LSXGPU3|lookup=%s|table=%s\n"
            "LSXGPU3|lookup=%s|plain=1|input_copy_bytes=%" SIXEL_PRI_SIZE
            "|index_copy_bytes=%" SIXEL_PRI_SIZE "\n",
            view->logical_name, view->logical_name,
            binding->needs_build ? "rebuild" : "reuse", view->logical_name,
            SIXEL_PRINTF_SIZE(uploaded),
            SIXEL_PRINTF_SIZE(r->pixel_count - direct));
    }
    status = SIXEL_OK;
end:
    [source release];
    [dest release];
    return status;
}

SIXELSTATUS
sixel_gpu_palette_metal_apply(sixel_gpu_palette_request_t const *input)
{
    SIXELSTATUS status;
    sixel_gpu_palette_request_t local;
    sixel_gpu_palette_request_t const *request;
    sixel_gpu_program_t *program;
    sixel_gpu_lookup_binding_interface_t *binding;
    sixel_gpu_lookup_binding_view_t binding_view;
    sixel_gpu_lookup_program_view_t const *program_view;
    sixel_gpu_lookup_build_pass_t const *pass;
    gpu_metal_lookup_program_t const *native;
    gpu_metal_lookup_t const *lookup;
    gpu_metal_lookup_run_t lookup_run;
    unsigned int slot;
    gpu_native_buffer_t *workspace;
    id<MTLBuffer> configuration_buffer;
    id<MTLBuffer> invalid_buffer;
    size_t pass_index;
    uint32_t zero;
    int generic;

    sixel_gpu_metal_params_t params;
    id<MTLBuffer> result_buffer;
    id<MTLBuffer> pixel_buffer;
    id<MTLBuffer> palette_buffer;
    id<MTLBuffer> transparent_buffer;
    id<MTLBuffer> blue_noise_buffer;
    id<MTLBuffer> gradient_buffer;
    id<MTLBuffer> params_buffer;
    id<MTLBuffer> accumulation_buffer;
    id<MTLBuffer> accumulation_valid_buffer;
    id<MTLBuffer> accumulation_result_buffer;
    id<MTLCommandBuffer> command_buffer;
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger result_length;
    NSUInteger pixel_length;
    NSUInteger palette_length;
    NSUInteger transparent_length;
    NSUInteger gradient_length;
    NSUInteger accumulation_length;
    NSUInteger accumulation_valid_length;
    NSUInteger accumulation_result_length;
    uintptr_t input_address, output_address;
    id<MTLComputePipelineState> pipeline;
    id<MTLBuffer> lookup_buffer;
    int result_buffer_direct;
    int accumulation_direct;
    int locked;
    sixel_gpu_metal_dispatch_t dispatch;

    if (input == NULL) return SIXEL_BAD_ARGUMENT;
    if (input->program == NULL) return SIXEL_BAD_ARGUMENT;
    local = *input;
    request = &local;
    program = request->program;
    if (program != NULL && request->dither_program != program->dither)
        return SIXEL_BAD_ARGUMENT;
    binding = NULL;
    memset(&binding_view, 0, sizeof(binding_view));
    program_view = program == NULL ? NULL : &program->view;
    generic = !program->native_lookup;
    lookup = NULL;
    memset(&lookup_run, 0, sizeof(lookup_run));
    lookup_run.dither = request->dither_program;
    configuration_buffer = nil;
    invalid_buffer = nil;
    zero = 0;
    if (program != NULL) {
        request = &local;
        local.palette = program_view->palette;
        local.palette_size = program_view->palette_size;
        local.ncolors = (int)program_view->ncolors;
        local.lut_policy = -1;
        if (program->native_lookup) {
            native = program_view->constants;
            lookup = native->implementation;
            sixel_gpu_palette_set_lookup_configuration(&local,
                native->configuration);
        }
    }
    status = SIXEL_FALSE;
    memset(&params, 0, sizeof(params));
    result_buffer = nil;
    pixel_buffer = nil;
    palette_buffer = nil;
    transparent_buffer = nil;
    blue_noise_buffer = nil;
    gradient_buffer = nil;
    params_buffer = nil;
    accumulation_buffer = nil;
    accumulation_valid_buffer = nil;
    accumulation_result_buffer = nil;
    command_buffer = nil;
    encoder = nil;
    result_length = 0U;
    pixel_length = 0U;
    palette_length = 0U;
    transparent_length = 0U;
    gradient_length = 0U;
    accumulation_length = 0U;
    accumulation_valid_length = 0U;
    accumulation_result_length = 0U;
    result_buffer_direct = 0;
    accumulation_direct = 0;
    locked = 0;

    if (request == NULL) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal request is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    @autoreleasepool {
        (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
        locked = 1;
        if (!sixel_gpu_palette_metal_prepare_device_locked()) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal is not available.");
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }

        if (request->test_hooks != NULL) {
            request->test_hooks->entered = 1;
            request->test_hooks->matrix_supported =
                [g_sixel_gpu_metal_device supportsFamily:MTLGPUFamilyApple7]
                && !request->test_hooks->disable_matrix;
            request->test_hooks->kernel = 0;
            request->test_hooks->rebuild = 0;
            request->test_hooks->published = 0;
            request->test_hooks->submitted_chunks = 0;
            request->test_hooks->completed_chunks = 0;
            request->test_hooks->peak_inflight = 0;
            request->test_hooks->notified_rows = 0;
            request->test_hooks->retained_rgb_upload_bytes = 0U;
            request->test_hooks->retained_valid_upload_bytes = 0U;
        }

        if (program != NULL) {
            status = program->plan->vtbl->begin(program->plan, &binding);
            if (status != SIXEL_OK) goto end;
            status = binding->vtbl->get_view(binding, &binding_view);
            if (status != SIXEL_OK) goto end;
        }
        if (generic) {
            if (binding_view.workspace == NULL ||
                    binding_view.workspace->vtbl != &gpu_buffer_vtbl ||
                    binding_view.workspace->vtbl->size(binding_view.workspace)
                        < program_view->workspace_size) {
                status = SIXEL_BAD_ARGUMENT;
                goto end;
            }
            if ([program->compiled->pipelines count] ==
                    program_view->build_pass_count + 2U &&
                    program_view->constants_size <= 4096U &&
                    request->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
                    request->transparent_mask == NULL &&
                    !request->sixdelta_enabled &&
                    !request->has_6delta_accumulation &&
                    request->cancel == NULL && request->rows_ready == NULL &&
                    request->test_hooks == NULL &&
                    (request->accumulation_result_mask == NULL ||
                     request->accumulation_result_mask_size >=
                        request->pixel_count)) {
                status = sixel_gpu_metal_apply_plain(request, program,
                                                    &binding_view);
                goto end;
            }
            configuration_buffer = [g_sixel_gpu_metal_device
                newBufferWithBytes:program_view->constants_size == 0
                    ? &zero : program_view->constants
                length:program_view->constants_size == 0
                    ? sizeof(zero) : program_view->constants_size
                options:MTLResourceStorageModeShared];
            invalid_buffer = [g_sixel_gpu_metal_device newBufferWithLength:
                SIXEL_GPU_RANGE_WINDOW * SIXEL_GPU_RANGE_FLAG_STRIDE
                options:MTLResourceStorageModeShared];
            if (configuration_buffer == nil || invalid_buffer == nil) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
        }
        result_length = (NSUInteger)request->pixel_count *
            (NSUInteger)sizeof(sixel_index_t);
        pixel_length = (NSUInteger)request->pixel_count * 3U;
        palette_length = (NSUInteger)request->ncolors * 3U;
        transparent_length = request->transparent_mask != NULL ?
            (NSUInteger)request->transparent_mask_size : 1U;
        gradient_length = request->bluenoise_gradient_map != NULL ?
            (NSUInteger)request->bluenoise_gradient_map_size : 1U;
        accumulation_length =
            request->has_6delta_accumulation != 0 ?
            (NSUInteger)request->pixel_count * 3U : 0U;
        accumulation_valid_length =
            request->has_6delta_accumulation != 0 &&
            request->accumulation_valid_mask != NULL ?
            (NSUInteger)request->pixel_count : 0U;
        accumulation_result_length =
            request->accumulation_result_mask != NULL ?
            (NSUInteger)request->accumulation_result_mask_size : 1U;

        /* Retained so that the direct release below balances. */
        result_buffer = [sixel_gpu_metal_frame_buffer(request->dest_buffer,
            request->dest, result_length) retain];
        if (result_buffer == nil) {
            result_buffer = sixel_gpu_metal_wrap_dest_buffer(request->dest,
                result_length);
        }
        if (result_buffer != nil) {
            result_buffer_direct = 1;
        } else {
            result_buffer = sixel_gpu_metal_ensure_buffer(
                &g_sixel_gpu_metal_result_buffer,
                result_length);
        }
        palette_buffer =
            sixel_gpu_metal_upload_palette(request->palette, palette_length);
        if (request->transparent_mask != NULL) {
            transparent_buffer = sixel_gpu_metal_upload_buffer(
                &g_sixel_gpu_metal_transparent_buffer,
                request->transparent_mask,
                transparent_length);
        } else {
            transparent_buffer = g_sixel_gpu_metal_dummy_buffer;
        }
        blue_noise_buffer = g_sixel_gpu_metal_blue_noise_buffer;
        if (request->bluenoise_gradient_map != NULL) {
            gradient_buffer = sixel_gpu_metal_upload_buffer(
                &g_sixel_gpu_metal_gradient_buffer,
                request->bluenoise_gradient_map,
                gradient_length);
        } else {
            gradient_buffer = g_sixel_gpu_metal_dummy_buffer;
        }
        sixel_gpu_palette_metal_fill_params(&params, request);
        for (slot = 0; slot < 6; ++slot)
            lookup_run.buffers[slot] = g_sixel_gpu_metal_dummy_buffer;
        if (lookup != NULL) {
            status = lookup->prepare(&lookup_run, request, &params);
            if (status != SIXEL_OK) goto end;
            if (lookup_run.pipeline == nil) {
                lookup_run.pipeline = gpu_metal_lookup_pipeline(lookup->chunks,
                    request->dither_program, lookup->entry);
                if (lookup_run.pipeline == nil) {
                    status = SIXEL_FEATURE_ERROR;
                    goto end;
                }
            }
        }
        /* The opaque source is read-only. Keep staging when a raw caller
         * supplies an overlapping destination or coverage updates. */
        input_address = (uintptr_t)request->pixels;
        output_address = (uintptr_t)request->dest;
        pixel_buffer = request->metal_input;
        if (pixel_buffer == nil ||
                [pixel_buffer device] != g_sixel_gpu_metal_device ||
                [pixel_buffer contents] != request->pixels ||
                [pixel_buffer length] < pixel_length ||
                request->transparent_mask != NULL ||
                request->sixdelta_enabled || request->has_6delta_accumulation ||
                (result_buffer_direct && (output_address >= input_address
                    ? output_address - input_address < pixel_length
                    : input_address - output_address < result_length))) {
            pixel_buffer = lookup_run.pixel_prefix;
        }
        if (pixel_buffer == nil) {
            pixel_buffer = sixel_gpu_metal_upload_buffer(
                &g_sixel_gpu_metal_pixel_buffer,
                request->pixels,
                pixel_length);
        }
        if (generic && sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr, "LSXGPU3|lookup=%s|input_copy_bytes=%"
                SIXEL_PRI_SIZE "\n", program_view->logical_name,
                SIXEL_PRINTF_SIZE(request->metal_input != NULL &&
                    pixel_buffer == request->metal_input ? 0U : pixel_length));
        }
        params_buffer = sixel_gpu_metal_upload_buffer(
            &g_sixel_gpu_metal_params_buffer,
            &params,
            sizeof(params));
        if (request->has_6delta_accumulation != 0 &&
                request->retained_rgb != NULL) {
            accumulation_buffer = sixel_gpu_metal_buffer(
                request->retained_device, request->retained_rgb);
            accumulation_valid_buffer = sixel_gpu_metal_buffer(
                request->retained_device, request->retained_valid);
            if (accumulation_buffer == nil ||
                    accumulation_valid_buffer == nil ||
                    [accumulation_buffer length] <
                        request->accumulation_pixels_size ||
                    [accumulation_valid_buffer length] <
                        request->accumulation_valid_mask_size) {
                status = SIXEL_BAD_ARGUMENT;
                goto end;
            }
            /* Leases pin these allocations until every range command drains.
             * Canvas stride/origin address the rectangle without packing. */
            accumulation_length = accumulation_valid_length = 0;
        } else if (request->has_6delta_accumulation != 0) {
            accumulation_buffer = sixel_gpu_metal_upload_retained(
                &g_sixel_gpu_metal_accumulation_buffer,
                request->accumulation_pixels, request, 3U);
        } else {
            accumulation_buffer = g_sixel_gpu_metal_dummy_buffer;
        }
        if (accumulation_valid_length != 0U) {
            accumulation_valid_buffer = sixel_gpu_metal_upload_retained(
                &g_sixel_gpu_metal_accumulation_valid_buffer,
                request->accumulation_valid_mask, request, 1U);
        } else if (accumulation_valid_buffer == nil) {
            accumulation_valid_buffer = g_sixel_gpu_metal_dummy_buffer;
        }
        if (lookup_run.preserves_result_mask) {
            /* A kernel that cannot write the mask needs no staging copy. */
            local.accumulation_result_mask = NULL;
        }
        if (request->accumulation_result_mask != NULL) {
            accumulation_result_buffer = sixel_gpu_metal_frame_buffer(
                request->accumulation_result_buffer,
                request->accumulation_result_mask,
                accumulation_result_length);
            accumulation_direct = accumulation_result_buffer != nil;
            if (!accumulation_direct) {
                accumulation_result_buffer = sixel_gpu_metal_upload_buffer(
                    &g_sixel_gpu_metal_accumulation_result_buffer,
                    request->accumulation_result_mask,
                    accumulation_result_length);
            }
        } else {
            accumulation_result_buffer = g_sixel_gpu_metal_dummy_buffer;
        }
        if (request->test_hooks != NULL) {
            request->test_hooks->rebuild =
                (generic && binding_view.needs_build) ||
                lookup_run.rebuild;
            request->test_hooks->retained_rgb_upload_bytes =
                accumulation_buffer != nil ? accumulation_length : 0U;
            request->test_hooks->retained_valid_upload_bytes =
                accumulation_valid_buffer != nil
                    ? accumulation_valid_length : 0U;
            if (request->test_hooks->fault == 1) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
        }
        if (result_buffer == nil || pixel_buffer == nil ||
                palette_buffer == nil || transparent_buffer == nil ||
                blue_noise_buffer == nil || gradient_buffer == nil ||
                params_buffer == nil || accumulation_buffer == nil ||
                accumulation_valid_buffer == nil ||
                accumulation_result_buffer == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal buffer allocation failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }

        pipeline = lookup_run.pipeline;
        lookup_buffer = lookup_run.buffers[5];
        if (generic) {
            pipeline =
                program->compiled->pipelines[program_view->build_pass_count];
            workspace = (gpu_native_buffer_t *)binding_view.workspace;
            lookup_buffer = workspace->native;
        }
        if (request->test_hooks != NULL)
            request->test_hooks->kernel = generic ? 9 : lookup_run.kernel_id;
        if (sixel_trace_topic_is_enabled("gpu_contract"))
            fprintf(stderr, "LSXGPU2|consumer=palette-apply|kernel=%s\n",
                generic ? program_view->logical_name : lookup_run.kernel);

        if (generic && sixel_trace_topic_is_enabled("gpu_contract")) {
            fprintf(stderr, "LSXGPU3|lookup=%s|table=%s\n",
                program_view->logical_name,
                binding_view.needs_build ? "rebuild" : "reuse");
        }

        command_buffer = [g_sixel_gpu_metal_queue commandBuffer];
        if (command_buffer == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal command buffer creation failed.");
            status = SIXEL_RUNTIME_ERROR;
            goto end;
        }
        if (lookup != NULL && lookup_run.rebuild && lookup->build != NULL) {
            status = lookup->build(&lookup_run, command_buffer,
                palette_buffer, params_buffer, request);
            if (status != SIXEL_OK) goto end;
        }
        encoder = [command_buffer computeCommandEncoder];
        if (encoder == nil) {
            sixel_helper_set_additional_message(
                "gpu palette apply: Metal command encoder creation failed.");
            status = SIXEL_RUNTIME_ERROR;
            goto end;
        }

        if (generic && binding_view.needs_build) {
            if (request->test_hooks != NULL) request->test_hooks->rebuild = 1;
            for (pass_index = 0; pass_index < program_view->build_pass_count;
                    ++pass_index) {
                pass = &program_view->build_passes[pass_index];
                [encoder setComputePipelineState:
                    program->compiled->pipelines[pass_index]];
                [encoder setBuffer:palette_buffer offset:0 atIndex:0];
                [encoder setBytes:&program_view->ncolors
                    length:sizeof(uint32_t) atIndex:1];
                [encoder setBuffer:configuration_buffer offset:0 atIndex:2];
                [encoder setBuffer:lookup_buffer offset:0 atIndex:3];
                [encoder dispatchThreadgroups:
                    MTLSizeMake(pass->groups[0], pass->groups[1],
                        pass->groups[2]) threadsPerThreadgroup:
                    MTLSizeMake(pass->threads[0], pass->threads[1],
                        pass->threads[2])];
                /* Encoder boundaries order builder writes before consumers. */
                [encoder endEncoding];
                encoder = [command_buffer computeCommandEncoder];
                if (encoder == nil) {
                    status = SIXEL_RUNTIME_ERROR;
                    goto end;
                }
            }
        }
        memset(&dispatch, 0, sizeof(dispatch));
        /* The opaque variant leaves the initialized skip plane intact. */
        dispatch.opaque = generic && program->compiled->opaque != nil &&
            result_buffer_direct && request->metal_input != NULL &&
            pixel_buffer == request->metal_input &&
            request->transparent_mask == NULL && !request->sixdelta_enabled &&
            !request->has_6delta_accumulation;
        dispatch.pipeline = dispatch.opaque ? program->compiled->opaque
                                           : pipeline;
        dispatch.generic = generic;
        dispatch.rectangular = dispatch.opaque || lookup_run.rectangular;
        if (dispatch.opaque && sixel_trace_topic_is_enabled("gpu_contract"))
            fprintf(stderr, "LSXGPU3|lookup=%s|opaque_tile=1\n",
                program_view->logical_name);
        dispatch.thread_multiple = lookup_run.thread_multiple;
        dispatch.fixed_threads = lookup_run.fixed_threads;
        dispatch.block_width = lookup_run.block_width;
        dispatch.block_height = lookup_run.block_height;
        dispatch.threads_per_block = lookup_run.threads_per_block;
        dispatch.result_direct = result_buffer_direct;
        dispatch.accumulation_direct = accumulation_direct;
        dispatch.buffers[0] = result_buffer;
        dispatch.buffers[1] = pixel_buffer;
        dispatch.buffers[2] = palette_buffer;
        dispatch.buffers[3] = transparent_buffer;
        dispatch.buffers[4] = blue_noise_buffer;
        dispatch.buffers[5] = gradient_buffer;
        dispatch.buffers[6] = params_buffer;
        dispatch.buffers[7] = accumulation_buffer;
        dispatch.buffers[8] = accumulation_valid_buffer;
        dispatch.buffers[9] = accumulation_result_buffer;
        for (slot = 0; slot < 5; ++slot)
            dispatch.buffers[10 + slot] = lookup_run.buffers[slot];
        dispatch.buffers[15] = lookup_buffer;
        dispatch.buffers[16] = configuration_buffer;
        dispatch.buffers[17] = invalid_buffer;
        status = sixel_gpu_metal_apply_ranges(request, &dispatch,
            command_buffer, encoder);
        encoder = nil;
        if (status != SIXEL_OK) goto end;

        if (request->test_hooks != NULL) {
            request->test_hooks->published = 1;
        }
        status = SIXEL_OK;

    end:
        if (encoder != nil) [encoder endEncoding];
        if (binding != NULL) {
            (void)binding->vtbl->finish(binding, status);
            binding->vtbl->unref(binding);
        }
        [lookup_run.pixel_prefix release];
        [configuration_buffer release];
        [invalid_buffer release];
        if (lookup != NULL && lookup->finish != NULL)
            lookup->finish(&lookup_run, request, status);
        if (result_buffer_direct != 0 && result_buffer != nil) {
            [result_buffer release];
            result_buffer = nil;
        }
        if (locked != 0) {
            (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
        }
    }

    return status;
}

int
sixel_gpu_dequant_metal_is_available(void)
{
    int available;

    available = 0;
    (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
    available = sixel_gpu_dequant_metal_prepare_locked();
    (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);

    return available;
}

static void
sixel_gpu_dequant_metal_fill_params(
    sixel_gpu_metal_dequant_params_t *params,
    sixel_gpu_dequant_request_t const *request)
{
    int bias;

    bias = request->similarity_bias;
    if (bias < 1) {
        bias = 1;
    }
    params->pixel_count = (uint32_t)request->pixel_count;
    params->width = (uint32_t)request->width;
    params->height = (uint32_t)request->height;
    params->ncolors = (uint32_t)request->ncolors;
    params->similarity_bias = (int32_t)bias;
}

SIXELSTATUS
sixel_gpu_dequant_metal_fast4_rgba(
    sixel_gpu_dequant_request_t const *request)
{
    SIXELSTATUS status;
    sixel_gpu_metal_dequant_params_t params;
    id<MTLBuffer> result_buffer;
    id<MTLBuffer> rgba_buffer;
    id<MTLBuffer> palette_buffer;
    id<MTLBuffer> params_buffer;
    id<MTLCommandBuffer> command_buffer;
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger threads_per_group;
    NSUInteger groups;
    NSUInteger result_length;
    NSUInteger rgba_length;
    NSUInteger palette_length;
    int result_buffer_direct;
    int locked;

    status = SIXEL_FALSE;
    memset(&params, 0, sizeof(params));
    result_buffer = nil;
    rgba_buffer = nil;
    palette_buffer = nil;
    params_buffer = nil;
    command_buffer = nil;
    encoder = nil;
    threads_per_group = 0U;
    groups = 0U;
    result_length = 0U;
    rgba_length = 0U;
    palette_length = 0U;
    result_buffer_direct = 0;
    locked = 0;

    if (request == NULL) {
        sixel_helper_set_additional_message(
            "gpu dequant: Metal request is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    @autoreleasepool {
        (void)pthread_mutex_lock(&g_sixel_gpu_metal_lock);
        locked = 1;
        if (!sixel_gpu_dequant_metal_prepare_locked()) {
            sixel_helper_set_additional_message(
                "gpu dequant: Metal is not available.");
            status = SIXEL_FEATURE_ERROR;
            goto end;
        }

        result_length = (NSUInteger)request->pixel_count * 4U;
        rgba_length = (NSUInteger)request->pixel_count * 4U;
        palette_length = (NSUInteger)request->ncolors * 3U;

        result_buffer =
            sixel_gpu_metal_wrap_dest_buffer(request->dest, result_length);
        if (result_buffer != nil) {
            result_buffer_direct = 1;
        } else {
            result_buffer = sixel_gpu_metal_ensure_buffer(
                &g_sixel_gpu_metal_dequant_result_buffer,
                result_length);
        }
        rgba_buffer = sixel_gpu_metal_upload_buffer(
            &g_sixel_gpu_metal_dequant_rgba_buffer,
            request->rgba,
            rgba_length);
        palette_buffer =
            sixel_gpu_metal_upload_palette(request->palette, palette_length);
        sixel_gpu_dequant_metal_fill_params(&params, request);
        params_buffer = sixel_gpu_metal_upload_buffer(
            &g_sixel_gpu_metal_dequant_params_buffer,
            &params,
            sizeof(params));

        if (result_buffer == nil || rgba_buffer == nil ||
                palette_buffer == nil || params_buffer == nil) {
            sixel_helper_set_additional_message(
                "gpu dequant: Metal buffer allocation failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }

        command_buffer = [g_sixel_gpu_metal_queue commandBuffer];
        encoder = [command_buffer computeCommandEncoder];
        if (command_buffer == nil || encoder == nil) {
            sixel_helper_set_additional_message(
                "gpu dequant: Metal command encoder creation failed.");
            status = SIXEL_RUNTIME_ERROR;
            goto end;
        }

        [encoder setComputePipelineState:g_sixel_gpu_metal_dequant_pipeline];
        [encoder setBuffer:result_buffer offset:0 atIndex:0];
        [encoder setBuffer:rgba_buffer offset:0 atIndex:1];
        [encoder setBuffer:palette_buffer offset:0 atIndex:2];
        [encoder setBuffer:params_buffer offset:0 atIndex:3];

        threads_per_group =
            [g_sixel_gpu_metal_dequant_pipeline
                maxTotalThreadsPerThreadgroup];
        if (threads_per_group > 256U) {
            threads_per_group = 256U;
        }
        if (threads_per_group == 0U) {
            threads_per_group = 1U;
        }
        groups = ((NSUInteger)request->pixel_count + threads_per_group - 1U) /
            threads_per_group;
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1U, 1U)
                threadsPerThreadgroup:MTLSizeMake(threads_per_group,
                                                  1U,
                                                  1U)];
        [encoder endEncoding];
        [command_buffer commit];
        [command_buffer waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command_buffer);
        if ([command_buffer status] != MTLCommandBufferStatusCompleted) {
            sixel_gpu_palette_metal_set_message(
                "gpu dequant: Metal command failed",
                [command_buffer error]);
            status = SIXEL_RUNTIME_ERROR;
            goto end;
        }

        if (result_buffer_direct == 0) {
            memcpy(request->dest, [result_buffer contents], result_length);
        }
        status = SIXEL_OK;

    end:
        if (result_buffer_direct != 0 && result_buffer != nil) {
            [result_buffer release];
            result_buffer = nil;
        }
        if (locked != 0) {
            (void)pthread_mutex_unlock(&g_sixel_gpu_metal_lock);
        }
    }

    return status;
}

SIXEL_INTERNAL_API uint64_t
sixel_gpu_metal_host_tick(void)
{
    return mach_absolute_time();
}

double
sixel_gpu_metal_host_seconds(uint64_t ticks)
{
    mach_timebase_info_data_t timebase;

    if (mach_timebase_info(&timebase) != KERN_SUCCESS)
        return 0.0;
    return (double)ticks * (1.0e-9 * (double)timebase.numer / timebase.denom);
}

void
sixel_gpu_metal_trace_wait(id<MTLCommandBuffer> command, char const *path,
    uint64_t submitted, uint64_t returned)
{
    double seconds_per_tick, gpu_start, gpu_end, host_submit, host_return;

    gpu_start = [command GPUStartTime];
    gpu_end = [command GPUEndTime];
    seconds_per_tick = sixel_gpu_metal_host_seconds(1U);
    if (!(gpu_start > 0.0 && gpu_end >= gpu_start) ||
            seconds_per_tick <= 0.0) {
        return;
    }
    host_submit = (double)submitted * seconds_per_tick;
    host_return = (double)returned * seconds_per_tick;
    if (gpu_start < host_submit || gpu_end > host_return) return;
    fprintf(stderr, "LSXGPUWAIT|path=%s|submit_to_start_ms=%.4f|"
        "gpu_ms=%.4f|end_to_return_ms=%.4f\n", path,
        (gpu_start - host_submit) * 1000.0, (gpu_end - gpu_start) * 1000.0,
        (host_return - gpu_end) * 1000.0);
}

void
sixel_gpu_statistics_record_metal(id<MTLCommandBuffer> command)
{
    static dispatch_once_t published;
    CFTimeInterval busy;

    if (command == nil) {
        return;
    }
    /* Every Metal stage shares the default device, so the first completed
     * command names the backend for the whole process. */
    dispatch_once(&published, ^{
        @autoreleasepool {
            sixel_gpu_statistics_set_device("metal",
                [[[command device] name] UTF8String]);
        }
    });
    busy = [command GPUEndTime] - [command GPUStartTime];
    sixel_gpu_statistics_record(busy > 0.0
        ? (unsigned long long)(busy * 1e9) : 0U);
}

#endif /* defined(HAVE_METAL) */

/* emacs Local Variables:      */
/* emacs mode: objc            */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
