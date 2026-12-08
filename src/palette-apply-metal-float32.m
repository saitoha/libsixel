/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>

#include "compat_stub.h"
#include "palette-apply-metal-float32.h"

static char const *const apply_grid_source[] = {
#include <generated-metal/palette-apply-metal-float32-grid-shader.inc.h>
};
static char const *const apply_cache_source[] = {
#include <generated-metal/palette-apply-metal-float32-cache-shader.inc.h>
};

void
sixel_palette_apply_metal_float32_append_grid(NSMutableString *source)
{
    unsigned int i;

    for (i = 0;
         i < sizeof(apply_grid_source) / sizeof(apply_grid_source[0]); ++i)
        [source appendString:@(apply_grid_source[i])];
}

void
sixel_palette_apply_metal_float32_append_cache(NSMutableString *source)
{
    unsigned int i;

    for (i = 0;
         i < sizeof(apply_cache_source) / sizeof(apply_cache_source[0]); ++i)
        [source appendString:@(apply_cache_source[i])];
}

int
sixel_palette_apply_metal_float32_prepare(id<MTLLibrary> library,
    id<MTLComputePipelineState> *passes, int cached)
{
    static NSString *const grid[] = {
        @"kf_lut", @"kf_apply"
    };
    static NSString *const cache[] = {
        @"heckbert_f32_cache", @"heckbert_f32_cache_srgb",
        @"heckbert_f32_apply", @"resident_fp32_diffusion_source"
    };
    NSString *const *names;
    id<MTLFunction> function;
    unsigned int count, i;

    names = cached ? cache : grid;
    count = cached ? SIXEL_FP32_APPLY_CACHED_PIPELINES :
        SIXEL_FP32_APPLY_GRID_PASSES;
    for (i = 0; i < count; ++i) {
        function = [library newFunctionWithName:names[i]];
        if (function == nil)
            return 0;
        passes[i] = [library.device
            newComputePipelineStateWithFunction:function error:nil];
        [function release];
        if (passes[i] == nil)
            return 0;
    }
    return 1;
}

void
sixel_palette_apply_metal_float32_record_grid(
    id<MTLComputeCommandEncoder> encoder, id<MTLComputePipelineState> *passes,
    sixel_palette_apply_metal_float32_grid_t const *input, int build_masks)
{
    struct {
        uint32_t count, byte_input, linear, first, entries;
        uint32_t width, diffuse, phase_x, phase_y, channel_rgb, recheck_limit;
        uint32_t dynamic_strength;
        float strength;
    } params = {
        input->count, input->byte_input, input->linear,
        input->transfer_first, input->transfer_entries,
        input->width, input->diffuse, input->phase_x, input->phase_y,
        input->channel_rgb, input->recheck_limit, input->dynamic_strength,
        input->strength
    };

    [encoder setBuffer:input->status offset:input->status_offset atIndex:7];
    [encoder setBuffer:input->pixels offset:0 atIndex:10];
    [encoder setBuffer:input->transfer offset:0 atIndex:19];
    [encoder setBytes:input->exact length:256u * 2u * sizeof(uint32_t)
              atIndex:20];
    [encoder setBytes:&params length:sizeof(params) atIndex:22];
    [encoder setBuffer:input->decode offset:0 atIndex:23];
    [encoder setBuffer:input->repair offset:0 atIndex:25];
    [encoder setBuffer:input->palette offset:0 atIndex:2];
    [encoder setBuffer:input->palette_state offset:input->count_offset
                atIndex:9];
    [encoder setBuffer:input->masks offset:0 atIndex:18];
    [encoder setBuffer:input->indexes offset:0 atIndex:21];
    [encoder setBuffer:input->shifts offset:0 atIndex:26];
    [encoder setBuffer:input->rechecks offset:0 atIndex:27];

    if (build_masks) {
        [encoder setComputePipelineState:passes[0]];
        [encoder dispatchThreadgroups:MTLSizeMake(4096u / 128u, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }
    [encoder setComputePipelineState:passes[1]];
    [encoder dispatchThreadgroups:
        MTLSizeMake((input->count + 127u) / 128u, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
}

static void
sixel_palette_apply_metal_float32_cache_params(uint32_t params[9],
    sixel_palette_apply_metal_float32_cached_t const *input)
{
    params[0] = input->width;
    params[1] = input->stride;
    params[2] = input->columns;
    params[3] = input->count;
    params[4] = input->byte_input;
    params[5] = input->linear;
    params[6] = input->transfer_first;
    params[7] = input->transfer_entries;
    params[8] = input->exact_limit;
}

SIXELSTATUS
sixel_palette_apply_metal_float32_record_cache(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> *passes,
    sixel_palette_apply_metal_float32_cached_t const *input,
    id<MTLCounterSampleBuffer> counters, unsigned int counter_offset)
{
    id<MTLComputeCommandEncoder> encoder;
    MTLComputePassDescriptor *pass;
    MTLComputePassSampleBufferAttachmentDescriptor *attachment;
    uint32_t params[9];
    unsigned int i, count;
    NSUInteger lanes;

    sixel_palette_apply_metal_float32_cache_params(params, input);

    for (i = 0; i < SIXEL_FP32_APPLY_CACHE_PASSES; ++i) {
        if (i == 1 && !input->linear)
            continue;
        encoder = nil;
        if (@available(macOS 11.0, *)) {
            if (counters != nil) {
                pass = [MTLComputePassDescriptor computePassDescriptor];
                attachment = pass.sampleBufferAttachments[0];
                attachment.sampleBuffer = counters;
                attachment.startOfEncoderSampleIndex = counter_offset + 2u * i;
                attachment.endOfEncoderSampleIndex =
                    counter_offset + 2u * i + 1u;
                encoder = [command computeCommandEncoderWithDescriptor:pass];
            }
        }
        if (encoder == nil)
            encoder = [command computeCommandEncoder];
        if (encoder == nil)
            return SIXEL_RUNTIME_ERROR;
        [encoder setComputePipelineState:passes[i]];
        [encoder setBuffer:i == 0 && input->linear ?
            input->samples : input->pixels offset:0 atIndex:0];
        [encoder setBuffer:input->decode offset:0 atIndex:1];
        [encoder setBuffer:input->slots offset:0 atIndex:2];
        [encoder setBuffer:input->occupied offset:0 atIndex:3];
        [encoder setBuffer:input->palette_state offset:0 atIndex:4];
        [encoder setBuffer:input->palette offset:0 atIndex:5];
        [encoder setBuffer:input->registers offset:0 atIndex:6];
        [encoder setBytes:params length:sizeof(params) atIndex:7];
        [encoder setBuffer:input->indexes offset:0 atIndex:8];
        if (input->linear) {
            [encoder setBuffer:input->samples offset:0 atIndex:10];
            [encoder setBuffer:input->raw_slots offset:0 atIndex:11];
            [encoder setBuffer:input->raw_registers offset:0 atIndex:12];
        }
        if (i == 2) {
            // Bind placeholders for branches the gamma and byte paths skip.
            [encoder setBuffer:input->linear ?
                input->transfer : input->decode offset:0 atIndex:13];
            [encoder setBytes:input->exact length:256u * 2u * sizeof(uint32_t)
                      atIndex:14];
            [encoder setBuffer:input->linear ?
                input->repair : input->palette_state offset:0 atIndex:15];
            if (!input->linear)
                [encoder setBuffer:input->registers offset:0 atIndex:12];
        }
        count = i == 0 ? 256u : i == 1 ? 1024u : (input->count + 3u) / 4u;
        lanes = passes[i].threadExecutionWidth * 4u;
        [encoder dispatchThreads:MTLSizeMake(count, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
        [encoder endEncoding];
    }
    return SIXEL_OK;
}


SIXELSTATUS
sixel_palette_apply_metal_float32_record_diffusion_source(
    id<MTLCommandBuffer> command, id<MTLComputePipelineState> pipeline,
    sixel_palette_apply_metal_float32_cached_t const *input,
    id<MTLBuffer> gamma)
{
    id<MTLComputeCommandEncoder> encoder;
    uint32_t params[9];
    NSUInteger lanes;

    sixel_palette_apply_metal_float32_cache_params(params, input);
    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return SIXEL_RUNTIME_ERROR;
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:input->pixels offset:0 atIndex:0];
    [encoder setBuffer:input->decode offset:0 atIndex:1];
    [encoder setBuffer:input->palette_state offset:0 atIndex:4];
    [encoder setBytes:params length:sizeof(params) atIndex:7];
    [encoder setBuffer:gamma offset:0 atIndex:8];
    [encoder setBuffer:input->linear ? input->transfer : input->decode
                offset:0 atIndex:13];
    [encoder setBytes:input->exact length:256U * 2U * sizeof(uint32_t)
              atIndex:14];
    [encoder setBuffer:input->linear ? input->repair : input->palette_state
                offset:0 atIndex:15];
    lanes = pipeline.threadExecutionWidth * 4U;
    [encoder dispatchThreads:MTLSizeMake(input->count, 1, 1)
             threadsPerThreadgroup:MTLSizeMake(lanes, 1, 1)];
    [encoder endEncoding];
    return SIXEL_OK;
}
#endif
