/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>

#include "compat_stub.h"
#include "lookup-policy-6bit-metal-8bit-resident.h"

enum { LUT_BUILD, LUT_MASK, LUT_MASKED, LUT_APPLY, LUT_STAGES };

static char const *const lut_source[] = {
#include <generated-metal/lookup-policy-6bit-metal-8bit-shader.inc.h>
#include <generated-metal/lookup-policy-6bit-metal-8bit-query-shader.inc.h>
#include <generated-metal/lookup-policy-6bit-metal-8bit-resident-shader.inc.h>
};

void
sixel_lookup_6bit_metal_8bit_append(NSMutableString *source)
{
    unsigned int i;

    for (i = 0; i < sizeof(lut_source) / sizeof(lut_source[0]); ++i)
        [source appendString:@(lut_source[i])];
}

int
sixel_lookup_6bit_metal_8bit_prepare(id<MTLLibrary> library,
    id<MTLComputePipelineState> *pipelines)
{
    static NSString *const names[] = {
        @"lookup_6bit_build", @"lookup_6bit_resident_mask",
        @"lookup_6bit_resident_build", @"lookup_6bit_resident_apply"
    };
    id<MTLFunction> function;
    unsigned int i;

    if (pipelines[LUT_APPLY] != nil)
        return 1;
    for (i = 0; i < LUT_STAGES; ++i) {
        function = [library newFunctionWithName:names[i]];
        if (function == nil)
            break;
        pipelines[i] = [library.device
            newComputePipelineStateWithFunction:function error:nil];
        [function release];
        if (pipelines[i] == nil)
            break;
    }
    if (i == LUT_STAGES)
        return 1;
    for (i = 0; i < LUT_STAGES; ++i) {
        [pipelines[i] release];
        pipelines[i] = nil;
    }
    return 0;
}

SIXELSTATUS
sixel_lookup_6bit_metal_8bit_record(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> const *pipelines,
    sixel_lookup_6bit_metal_8bit_resident_t const *input)
{
    id<MTLComputeCommandEncoder> encoder;
    static unsigned int const full[] = { LUT_BUILD, LUT_APPLY };
    static unsigned int const masked[] = { LUT_MASK, LUT_MASKED, LUT_APPLY };
    unsigned int const *passes;
    unsigned int i, pass_count, stage;
    NSUInteger count;

    passes = input->use_masks ? masked : full;
    pass_count = input->use_masks ? 3u : 2u;
    for (i = 0; i < pass_count; ++i) {
        stage = passes[i];
        encoder = [command computeCommandEncoder];
        if (encoder == nil)
            return SIXEL_RUNTIME_ERROR;
        [encoder setComputePipelineState:pipelines[stage]];
        [encoder setBuffer:stage == LUT_BUILD ? input->table : input->masks
                    offset:0 atIndex:0];
        [encoder setBuffer:input->palette offset:0 atIndex:1];
        [encoder setBuffer:input->count offset:input->count_offset atIndex:2];
        [encoder setBuffer:input->table offset:0 atIndex:3];
        [encoder setBuffer:input->pixels offset:0 atIndex:4];
        [encoder setBuffer:input->indexes offset:0 atIndex:5];
        [encoder setBytes:&input->pixel_count length:sizeof(input->pixel_count)
                  atIndex:6];
        count = stage == LUT_MASK ? 4096u :
            stage == LUT_APPLY ? input->pixel_count : 262144u;
        [encoder dispatchThreadgroups:MTLSizeMake((count + 127u) / 128u, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        [encoder endEncoding];
    }
    return SIXEL_OK;
}
#endif
