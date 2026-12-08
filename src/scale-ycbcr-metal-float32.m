/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sixel.h>
#include "scale-ycbcr-metal-float32.h"
#include "loader-common.h"
#include "scale.h"
#include "gpu-runtime-metal.h"

#define YCBCR_FLOAT32_STEPS 262144u

static char const *const ycbcr_float32_source[] = {
#include "generated-metal/scale-ycbcr-metal-float32-shader.inc.h"
};

struct sixel_ycbcr_rgbf32_metal {
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLComputePipelineState> pipeline;
    id<MTLBuffer> input, filters, transfer;
    sixel_color_def_t *definition;
    int width, height;
    id<MTLLibrary> library;
    id<MTLComputePipelineState> resize_pipeline;
    id<MTLBuffer> resize_input, resize_filters, resize_transfer;
    int resize_key[7];
    sixel_ycbcr_sdr_t sdr;
};

typedef struct ycbcr_float32_axis {
    uint32_t pos[2], weight[2];
} ycbcr_float32_axis_t;

typedef struct ycbcr_float32_params {
    uint32_t width, height;
    float ys, cs, offset, rscale, bscale, gu, gv;
    uint32_t steps;
} ycbcr_float32_params_t;

SIXELAPI void
sixel_ycbcr_rgbf32_metal_free(sixel_ycbcr_rgbf32_metal_t *c)
{
    if (c == NULL) return;
    [c->resize_transfer release];
    [c->resize_filters release];
    [c->resize_input release];
    [c->resize_pipeline release];
    [c->library release];
    [c->input release];
    [c->filters release];
    [c->transfer release];
    [c->pipeline release];
    [c->queue release];
    [c->device release];
    sixel_color_def_free(c->definition);
    free(c);
}

SIXELAPI SIXELSTATUS
sixel_ycbcr_rgbf32_metal_new(sixel_ycbcr_rgbf32_metal_t **converter)
{
    sixel_ycbcr_rgbf32_metal_t *c;
    NSMutableString *text;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    float *transfer;
    size_t i;

    if (converter == NULL) return SIXEL_BAD_ARGUMENT;
    *converter = NULL;
    c = calloc(1, sizeof(*c));
    if (c == NULL) return SIXEL_BAD_ALLOCATION;
    @autoreleasepool {
        c->device = MTLCreateSystemDefaultDevice();
        c->queue = [c->device newCommandQueue];
        text = [NSMutableString string];
        for (i = 0; i < sizeof(ycbcr_float32_source) /
                sizeof(ycbcr_float32_source[0]); ++i)
            [text appendString:
                [NSString stringWithUTF8String:ycbcr_float32_source[i]]];
        options = [MTLCompileOptions new];
#if __has_include(<Metal/MTLResidencySet.h>)
        if (@available(macOS 15.0, *)) {
            options.mathMode = MTLMathModeSafe;
            options.mathFloatingPointFunctions =
                MTLMathFloatingPointFunctionsPrecise;
        } else
#endif
        {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            options.fastMathEnabled = NO;
#pragma clang diagnostic pop
        }
        library = [c->device newLibraryWithSource:text
            options:options error:NULL];
        [options release];
        function = [library newFunctionWithName:@"scale_linear_float32"];
        if (function != nil)
            c->pipeline = [c->device newComputePipelineStateWithFunction:
                function error:NULL];
        [function release];
        c->library = library;
        if (c->pipeline == nil || c->queue == nil) {
            sixel_ycbcr_rgbf32_metal_free(c);
            return SIXEL_NOT_IMPLEMENTED;
        }
        c->definition = sixel_color_def_new_named("srgb-linear");
        c->transfer = [c->device newBufferWithLength:
            (YCBCR_FLOAT32_STEPS + 1u) * sizeof(*transfer)
            options:MTLResourceStorageModeShared];
        if (c->definition == NULL || c->transfer == nil) {
            sixel_ycbcr_rgbf32_metal_free(c);
            return SIXEL_BAD_ALLOCATION;
        }
        transfer = [c->transfer contents];
        for (i = 0; i <= YCBCR_FLOAT32_STEPS; ++i)
            transfer[i] = (float)pow((double)i / YCBCR_FLOAT32_STEPS *
                4.0, 2.4);
    }
    *converter = c;
    return SIXEL_OK;
}

/* For 2:1 center-sited chroma, luma pixels alternate between quarter-
 * and three-quarter-sample phases. Clamp both taps at the source edges,
 * retaining the fixed-point normalization used by the I420 handoff. */
static void
ycbcr_float32_make_axis(ycbcr_float32_axis_t *axis, int extent,
    unsigned int unit)
{
    int i, left, right;
    unsigned int weight;

    for (i = 0; i < extent; ++i) {
        left = i / 2 - !(i & 1);
        right = left + 1;
        weight = (i & 1) ? unit / 4 : 3 * unit / 4;
        axis[i].pos[0] = (uint32_t)(left < 0 ? 0 : left);
        axis[i].pos[1] = (uint32_t)(right < extent / 2 ? right : right - 1);
        axis[i].weight[0] = unit - weight;
        axis[i].weight[1] = weight;
    }
}

static SIXELSTATUS
ycbcr_float32_prepare(sixel_ycbcr_rgbf32_metal_t *c, int width, int height)
{
    id<MTLBuffer> filters, input;
    ycbcr_float32_axis_t *axis;

    if (c->width == width && c->height == height) return SIXEL_OK;
    filters = [c->device newBufferWithLength:
        (size_t)(width + height) * sizeof(*axis)
        options:MTLResourceStorageModeShared];
    input = [c->device newBufferWithLength:(size_t)width * height * 3u / 2u
        options:MTLResourceStorageModeShared];
    if (filters == nil || input == nil) {
        [filters release];
        [input release];
        return SIXEL_BAD_ALLOCATION;
    }
    axis = [filters contents];
    ycbcr_float32_make_axis(axis, width, 16384);
    ycbcr_float32_make_axis(axis + width, height, 4096);
    [c->filters release];
    [c->input release];
    c->filters = filters;
    c->input = input;
    c->width = width;
    c->height = height;
    return SIXEL_OK;
}

static void
ycbcr_float32_upload(unsigned char *dst, sixel_ycbcr_frame_view_t const *view)
{
    sixel_frame_plane_view_t const *plane;
    unsigned char const *row;
    int i, y, width, height;

    for (i = 0; i < 3; ++i) {
        plane = &view->planes[i];
        row = (unsigned char const *)plane->base + plane->row0_offset;
        width = i == 0 ? view->width : view->width / 2;
        height = i == 0 ? view->height : view->height / 2;
        if (plane->stride_bytes == width) {
            memcpy(dst, row, (size_t)width * height);
            dst += (size_t)width * height;
        } else {
            for (y = 0; y < height; ++y) {
                memcpy(dst, row + (ptrdiff_t)y * plane->stride_bytes, width);
                dst += width;
            }
        }
    }
}

SIXELSTATUS
sixel_scale_ycbcr_metal_float32(sixel_ycbcr_rgbf32_metal_t *c,
    sixel_ycbcr_frame_view_t const *view, int full, sixel_frame_t **out)
{
    ycbcr_float32_params_t p;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    sixel_frame_t *result;
    SIXELSTATUS status;
    void *native;
    float kr, kb;
    int trace;
    uint64_t uploaded, upload_start, submitted, returned;

    trace = sixel_trace_topic_is_enabled("gpu_wait");
    @autoreleasepool {
        status = ycbcr_float32_prepare(c, view->width, view->height);
        if (status != SIXEL_OK) return status;
        status = sixel_frame_new(&result, NULL);
        if (status != SIXEL_OK) return status;
        status = sixel_frame_alloc_rgbf32_metal(result, view->width,
            view->height, c->definition, &native);
        if (status != SIXEL_OK) goto fail;
        upload_start = trace ? sixel_gpu_metal_host_tick() : 0;
        ycbcr_float32_upload([c->input contents], view);
        uploaded = trace ? sixel_gpu_metal_host_tick() : 0;
        kr = 0.2126f;
        kb = 0.0722f;
        p.width = (uint32_t)view->width;
        p.height = (uint32_t)view->height;
        p.steps = YCBCR_FLOAT32_STEPS;
        p.ys = full ? 1.0f / 65535 : 1.0f / 56064;
        p.cs = full ? 1.0f / 65535 : 1.0f / 57344;
        p.offset = full ? 0 : 4096;
        p.rscale = 2 * (1 - kr);
        p.bscale = 2 * (1 - kb);
        p.gu = 2 * kb * (1 - kb) / (1 - kr - kb);
        p.gv = 2 * kr * (1 - kr) / (1 - kr - kb);
        command = [c->queue commandBuffer];
        compute = [command computeCommandEncoder];
        status = SIXEL_RUNTIME_ERROR;
        if (compute == nil) goto fail;
        [compute setComputePipelineState:c->pipeline];
        [compute setBuffer:c->input offset:0 atIndex:0];
        [compute setBuffer:(__bridge id<MTLBuffer>)native offset:0 atIndex:1];
        [compute setBuffer:c->filters offset:0 atIndex:2];
        [compute setBytes:&p length:sizeof(p) atIndex:3];
        [compute setBuffer:c->transfer offset:0 atIndex:4];
        [compute dispatchThreads:MTLSizeMake(view->width, view->height, 1)
            threadsPerThreadgroup:MTLSizeMake(32, 4, 1)];
        [compute endEncoding];
        submitted = trace ? sixel_gpu_metal_host_tick() : 0;
        [command commit];
        [command waitUntilCompleted];
        if (trace) {
            returned = sixel_gpu_metal_host_tick();
            sixel_gpu_metal_trace_wait(command, "ycbcr.float32", submitted,
                                      returned);
            sixel_trace_topic_message("gpu_wait",
                "ycbcr.float32 upload_ms=%.4f",
                1000.0 * sixel_gpu_metal_host_seconds(uploaded - upload_start));
        }
        sixel_gpu_statistics_record_metal(command);
        if (command.status != MTLCommandBufferStatusCompleted) goto fail;
        *out = result;
        return SIXEL_OK;
    }
fail:
    sixel_frame_unref(result);
    return status;
}
static SIXELSTATUS
ycbcr_float32_prepare_resize(sixel_ycbcr_rgbf32_metal_t *c,
    sixel_ycbcr_frame_view_t const *view, sixel_ycbcr_gpu_params_t const *p,
    sixel_ycbcr_def_config_t const *d, int nearest)
{
    id<MTLFunction> function;
    id<MTLBuffer> filters, input;
    sixel_ycbcr_gpu_taps_t *taps;
    int key[7] = {view->width, view->height, (int)p->width, (int)p->height,
                  d->chroma_x_half, d->chroma_y_half, nearest};

    if (c->resize_pipeline == nil) {
        function = [c->library newFunctionWithName:@"resize_linear_float32"];
        if (function != nil)
            c->resize_pipeline = [c->device
                newComputePipelineStateWithFunction:function error:NULL];
        [function release];
        if (c->resize_pipeline == nil) return SIXEL_RUNTIME_ERROR;
    }
    if (memcmp(c->resize_key, key, sizeof(key)) == 0) return SIXEL_OK;

    filters = [c->device newBufferWithLength:
        2u * (p->width + p->height) * sizeof(*taps)
        options:MTLResourceStorageModeShared];
    input = [c->device newBufferWithLength:p->cb_offset +
        2u * p->cw * (((uint32_t)view->height + 1u) / 2u)
        options:MTLResourceStorageModeShared];
    if (filters == nil || input == nil) {
        [filters release];
        [input release];
        return SIXEL_BAD_ALLOCATION;
    }
    taps = [filters contents];
    sixel_scale_ycbcr_gpu_axis(taps, view->width, p->width, -1, 0);
    sixel_scale_ycbcr_gpu_axis(taps + p->width, view->width, p->width,
                              d->chroma_x_half, nearest);
    sixel_scale_ycbcr_gpu_axis(taps + 2u * p->width,
                              view->height, p->height, -1, 0);
    sixel_scale_ycbcr_gpu_axis(taps + 2u * p->width + p->height,
                              view->height, p->height, d->chroma_y_half,
                              nearest);
    [c->resize_filters release];
    [c->resize_input release];
    c->resize_filters = filters;
    c->resize_input = input;
    memcpy(c->resize_key, key, sizeof(key));
    return SIXEL_OK;
}

static id<MTLBuffer>
ycbcr_float32_resize_transfer(sixel_ycbcr_rgbf32_metal_t *c,
    sixel_ycbcr_sdr_t const *sdr)
{
    float *values;
    size_t i;
    double position;
    int dense;

    if (sdr->eotf == SIXEL_YCBCR_SDR_BT1886 &&
            sdr->tone_gamma == 1.0 && sdr->exposure == 0.0) return c->transfer;
    if (c->resize_transfer == nil) {
        c->resize_transfer = [c->device newBufferWithLength:
            (YCBCR_FLOAT32_STEPS + 1u) * sizeof(*values)
            options:MTLResourceStorageModeShared];
        if (c->resize_transfer == nil) return nil;
    }
    if (c->sdr.eotf != sdr->eotf || c->sdr.exponent != sdr->exponent ||
            c->sdr.tone_gamma != sdr->tone_gamma ||
            c->sdr.exposure != sdr->exposure) {
        values = [c->resize_transfer contents];
        dense = (sdr->eotf == SIXEL_YCBCR_SDR_POWER &&
                 sdr->exponent < 1.0) || sdr->tone_gamma > 1.0;
        for (i = 0; i <= YCBCR_FLOAT32_STEPS; ++i) {
            position = (double)i / YCBCR_FLOAT32_STEPS;
            if (dense) {
                position *= position;
                position *= position;
            }
            values[i] = (float)fmin(FLT_MAX,
                sixel_scale_sdr_linear(sdr, position * 4.0));
        }
        c->sdr = *sdr;
    }
    return c->resize_transfer;
}

SIXELSTATUS
sixel_scale_ycbcr_metal_float32_resize(sixel_ycbcr_rgbf32_metal_t *c,
    sixel_ycbcr_frame_view_t const *view, sixel_ycbcr_gpu_params_t const *p,
    int nearest, sixel_ycbcr_sdr_t const *sdr, sixel_frame_t **out)
{
    sixel_ycbcr_def_config_t d = {0};
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    id<MTLBuffer> transfer;
    sixel_frame_t *result;
    SIXELSTATUS status;
    void *native;

    d.struct_size = sizeof(d);
    status = sixel_ycbcr_def_get(view->definition, &d);
    if (status != SIXEL_OK) return status;
    @autoreleasepool {
        status = ycbcr_float32_prepare_resize(c, view, p, &d, nearest);
        if (status != SIXEL_OK) return status;
        transfer = ycbcr_float32_resize_transfer(c, sdr);
        if (transfer == nil) return SIXEL_BAD_ALLOCATION;
        status = sixel_frame_new(&result, NULL);
        if (status != SIXEL_OK) return status;
        status = sixel_frame_alloc_rgbf32_metal(result, p->width,
            p->height, c->definition, &native);
        if (status != SIXEL_OK) goto fail;
        sixel_ycbcr_gpu_upload([c->resize_input contents], p, view);
        command = [c->queue commandBuffer];
        compute = [command computeCommandEncoder];
        status = SIXEL_RUNTIME_ERROR;
        if (compute == nil) goto fail;
        [compute setComputePipelineState:c->resize_pipeline];
        [compute setBuffer:c->resize_input offset:0 atIndex:0];
        [compute setBuffer:(__bridge id<MTLBuffer>)native offset:0 atIndex:1];
        [compute setBuffer:c->resize_filters offset:0 atIndex:2];
        [compute setBytes:p length:sizeof(*p) atIndex:3];
        [compute setBuffer:transfer offset:0 atIndex:4];
        [compute dispatchThreads:MTLSizeMake(p->width, p->height, 1)
            threadsPerThreadgroup:MTLSizeMake(32, 4, 1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if (command.status != MTLCommandBufferStatusCompleted) goto fail;
        *out = result;
        return SIXEL_OK;
    }
fail:
    sixel_frame_unref(result);
    return status;
}
#endif
