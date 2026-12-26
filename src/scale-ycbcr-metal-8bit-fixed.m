/* Fixed-point compatibility scaler moved from the video decoder. */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdint.h>
#include "gpu-runtime-metal.h"
#include <stdlib.h>
#include <string.h>
#include "scale-ycbcr-8bit-fixed.h"

static const char *const ycbcr_metal_shader_parts[] = {
#include "generated-metal/scale-ycbcr-metal-8bit-fixed-shader.inc.h"
};

struct ycbcr_metal_parameters {
    uint32_t sw, sh, dw, dh;
    float ys, cs, offset, rscale, bscale, gu, gv;
    uint32_t linear_steps, encode_steps;
    float linear_limit;
    int linear_dense;
};

struct ycbcr_fixed_metal {
    id<MTLDevice> device;
    id<MTLCommandQueue> queue;
    id<MTLLibrary> library;
    id<MTLComputePipelineState> small, general, selected;
    id<MTLComputePipelineState> transfer_small, transfer_general;
    id<MTLBuffer> input, output, filters, linear, encode;
    struct ycbcr_metal_parameters p;
    unsigned int transfer_revision;
    int ready, transfer_ready, use_transfer;
};

static void
ycbcr_metal_fixed_destroy(void *state);

static void *ycbcr_metal_fixed_create(void)
{
    struct ycbcr_fixed_metal *s;
    NSMutableString *source;
    MTLCompileOptions *options;
    MTLFunctionConstantValues *values;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    size_t i;
    bool small, transfer;

    s = calloc(1, sizeof(*s));
    if (s == NULL) return NULL;
    @autoreleasepool {
        s->device = MTLCreateSystemDefaultDevice();
        s->queue = [s->device newCommandQueue];
        source = [NSMutableString new];
        for (i = 0; i < sizeof(ycbcr_metal_shader_parts) /
                            sizeof(*ycbcr_metal_shader_parts);
            i++)
            [source appendString:[NSString stringWithUTF8String:
                                         ycbcr_metal_shader_parts[i]]];
        options = [MTLCompileOptions new];
        /* Avoid contracted floating-point expressions: RGB rounding must
         * follow the CPU conversion, including saturated input values. */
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
        library = [s->device newLibraryWithSource:source
                                          options:options
                                            error:NULL];
        s->library = library;
        [source release];
        [options release];
        values = [MTLFunctionConstantValues new];
        transfer = false;
        [values setConstantValue:&transfer type:MTLDataTypeBool atIndex:1];
        small = true;
        [values setConstantValue:&small type:MTLDataTypeBool atIndex:0];
        function = [library newFunctionWithName:@"scale_rgb"
                                 constantValues:values
                                          error:NULL];
        if (function == nil) {
            [values release];
            ycbcr_metal_fixed_destroy(s);
            return NULL;
        }
        s->small = [s->device newComputePipelineStateWithFunction:function
                                                            error:NULL];
        [function release];
        small = false;
        [values setConstantValue:&small type:MTLDataTypeBool atIndex:0];
        function = [library newFunctionWithName:@"scale_rgb"
                                 constantValues:values
                                          error:NULL];
        if (function == nil) {
            [values release];
            ycbcr_metal_fixed_destroy(s);
            return NULL;
        }
        s->general = [s->device newComputePipelineStateWithFunction:function
                                                              error:NULL];
        [function release];
        [values release];
        if (s->queue == nil || s->small == nil || s->general == nil) {
            ycbcr_metal_fixed_destroy(s);
            return NULL;
        }
    }
    return s;
}

/* Keep transfer configuration separate from cached geometry. A metadata
 * change at unchanged dimensions must select the new program/tables.
 * Failed revisions are cached too; the caller can fall back without
 * recompiling or allocating again on every frame. */
static int
ycbcr_metal_prepare_transfer(
    struct ycbcr_fixed_metal *s, const sixel_ycbcr_rgb8_fixed_transfer_t *t)
{
    MTLFunctionConstantValues *values;
    id<MTLFunction> function;
    bool small, transfer;

    s->use_transfer = t != NULL;
    if (t == NULL) return 0;
    if (t->revision == 0 || t->linear == NULL || t->encode == NULL ||
        t->linear_steps == 0 || t->encode_steps == 0 ||
        t->linear_steps > 1048576 || t->encode_steps > 1048576 ||
        !isfinite(t->linear_limit) || t->linear_limit < 0)
        return -1;
    if (s->transfer_revision == t->revision) return s->transfer_ready ? 0 : -1;
    s->transfer_revision = t->revision;
    s->transfer_ready = 0;
    [s->linear release];
    s->linear = nil;
    [s->encode release];
    s->encode = nil;
    @autoreleasepool {
        if (s->transfer_small == nil || s->transfer_general == nil) {
            /* A previous compilation may have stopped between pipelines. */
            [s->transfer_small release];
            s->transfer_small = nil;
            [s->transfer_general release];
            s->transfer_general = nil;
            values = [MTLFunctionConstantValues new];
            transfer = true;
            [values setConstantValue:&transfer type:MTLDataTypeBool atIndex:1];
            small = true;
            [values setConstantValue:&small type:MTLDataTypeBool atIndex:0];
            function = [s->library newFunctionWithName:@"scale_rgb"
                                        constantValues:values
                                                 error:NULL];
            if (function == nil) {
                [values release];
                return -1;
            }
            s->transfer_small =
                [s->device newComputePipelineStateWithFunction:function
                                                         error:NULL];
            [function release];
            small = false;
            [values setConstantValue:&small type:MTLDataTypeBool atIndex:0];
            function = [s->library newFunctionWithName:@"scale_rgb"
                                        constantValues:values
                                                 error:NULL];
            if (function == nil) {
                [values release];
                return -1;
            }
            s->transfer_general =
                [s->device newComputePipelineStateWithFunction:function
                                                         error:NULL];
            [function release];
            [values release];
        }
        if (s->transfer_small == nil || s->transfer_general == nil) return -1;
        s->linear = [s->device
            newBufferWithBytes:t->linear
                        length:((size_t)t->linear_steps + 1) * sizeof(float)
                       options:MTLResourceStorageModeShared];
        s->encode = [s->device
            newBufferWithBytes:t->encode
                        length:((size_t)t->encode_steps + 1) * sizeof(float)
                       options:MTLResourceStorageModeShared];
        s->p.linear_steps = t->linear_steps;
        s->p.encode_steps = t->encode_steps;
        s->p.linear_limit = t->linear_limit > 0 ? t->linear_limit : 1;
        s->p.linear_dense = t->linear_dense != 0;
        s->transfer_ready = s->linear != nil && s->encode != nil;
    }
    return s->transfer_ready ? 0 : -1;
}

static int
ycbcr_metal_fixed_prepare(void *state, int sw, int sh, int dw,
    int dh, const sixel_ycbcr_rgb8_fixed_transfer_t *transfer)
{
    struct ycbcr_fixed_metal *s = state;
    sixel_ycbcr_fixed_axis_t *f;
    size_t count, i;
    int small;

    if (s == NULL || ycbcr_metal_prepare_transfer(s, transfer) != 0) return -1;
    if (s->p.sw == (unsigned int)sw && s->p.sh == (unsigned int)sh &&
        s->p.dw == (unsigned int)dw && s->p.dh == (unsigned int)dh)
        return s->ready ? 0 : -1;
    s->p.sw = sw;
    s->p.sh = sh;
    s->p.dw = dw;
    s->p.dh = dh;
    s->ready = 0;
    [s->input release];
    s->input = nil;
    [s->output release];
    s->output = nil;
    [s->filters release];
    s->filters = nil;
    /* Bound both host allocations and 32-bit shader addressing. Very small
     * inputs and extreme downscales retain libswscale's full filter range. */
    if ((sw | sh) & 1 || sw < 32 || sh < 32 || dw < 16 || dh < 16 ||
        sw > 16384 || sh > 16384 || dw > 16384 || dh > 16384)
        return -1;
    @autoreleasepool {
        count = ((size_t)dw + dh) * 2;
        s->filters =
            [s->device newBufferWithLength:count * sizeof(*f)
                                   options:MTLResourceStorageModeShared];
        if (s->filters == nil) return -1;
        f = s->filters.contents;
        if (sixel_ycbcr_fixed_axis(f, sw, dw, 4, 16384) ||
            sixel_ycbcr_fixed_axis(f + dw, sw / 2, dw, 4, 16384) ||
            sixel_ycbcr_fixed_axis(f + 2 * dw, sh, dh, 2, 4096) ||
            sixel_ycbcr_fixed_axis(f + 2 * dw + dh, sh / 2, dh, 2, 4096))
            return -1;
        small = 1;
        for (i = 0; i < count; i++) {
            if (f[i].count > 4 || (i < (size_t)dw * 2 && f[i].count != 4))
                small = 0;
        }
        s->selected = small ? s->small : s->general;
        s->input = [s->device newBufferWithLength:(size_t)sw * sh * 3 / 2
                                          options:MTLResourceStorageModeShared];
        s->output =
            [s->device newBufferWithLength:(size_t)dw * dh * 3
                                   options:MTLResourceStorageModeShared];
        s->ready = s->input != nil && s->output != nil;
    }
    return s->ready ? 0 : -1;
}

static int
ycbcr_metal_fixed_run_native(void *state,
    const unsigned char *const planes[3], const int strides[3], float kr,
    float kb, int full_range, void *native)
{
    struct ycbcr_fixed_metal *s = state;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    id<MTLComputePipelineState> program;
    id<MTLBuffer> output = native;
    size_t group;

    if (s == NULL || !s->ready || (s->use_transfer && !s->transfer_ready))
        return -1;
    if ([output device] != s->device ||
            [output length] < (size_t)s->p.dw * s->p.dh * 3)
        return 1;
    @autoreleasepool {
        if (sixel_ycbcr_fixed_pack_planes(s->input.contents, planes, strides,
                (int)s->p.sw, (int)s->p.sh) != 0)
            return -1;
        s->p.ys = full_range ? 1.0f / 65535 : 1.0f / 56064;
        s->p.cs = full_range ? 1.0f / 65535 : 1.0f / 57344;
        s->p.offset = full_range ? 0 : 4096;
        s->p.rscale = 2 * (1 - kr);
        s->p.bscale = 2 * (1 - kb);
        s->p.gu = 2 * kb * (1 - kb) / (1 - kr - kb);
        s->p.gv = 2 * kr * (1 - kr) / (1 - kr - kb);
        command = [s->queue commandBuffer];
        compute = [command computeCommandEncoder];
        if (compute == nil) return -1;
        program = s->use_transfer
                      ? (s->selected == s->small ? s->transfer_small
                                                 : s->transfer_general)
                      : s->selected;
        [compute setComputePipelineState:program];
        [compute setBuffer:s->input offset:0 atIndex:0];
        [compute setBuffer:output offset:0 atIndex:1];
        [compute setBuffer:s->filters offset:0 atIndex:2];
        [compute setBytes:&s->p length:sizeof(s->p) atIndex:3];
        if (s->use_transfer) {
            [compute setBuffer:s->linear offset:0 atIndex:4];
            [compute setBuffer:s->encode offset:0 atIndex:5];
        }
        group = MIN((NSUInteger)256, program.maxTotalThreadsPerThreadgroup);
        [compute dispatchThreads:MTLSizeMake(s->p.dw * s->p.dh, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if (command.status != MTLCommandBufferStatusCompleted) return -1;
    }
    return 0;
}

static int
ycbcr_metal_fixed_run(void *state,
    const unsigned char *const planes[3], const int strides[3], float kr,
    float kb, int full_range, unsigned char *rgb)
{
    struct ycbcr_fixed_metal *s = state;

    if (s == NULL || ycbcr_metal_fixed_run_native(state, planes, strides, kr,
            kb, full_range, s->output) != 0)
        return -1;
    memcpy(rgb, s->output.contents, (size_t)s->p.dw * s->p.dh * 3);
    return 0;
}

static void
ycbcr_metal_fixed_destroy(void *state)
{
    struct ycbcr_fixed_metal *s = state;
    if (s == NULL) return;
    [s->device release];
    [s->queue release];
    [s->library release];
    [s->small release];
    [s->general release];
    [s->transfer_small release];
    [s->transfer_general release];
    [s->input release];
    [s->output release];
    [s->filters release];
    [s->linear release];
    [s->encode release];
    free(s);
}

sixel_ycbcr_fixed_ops_t const sixel_ycbcr_fixed_metal_ops = {
    ycbcr_metal_fixed_create, ycbcr_metal_fixed_destroy,
    ycbcr_metal_fixed_prepare, ycbcr_metal_fixed_run, NULL, NULL, NULL,
    ycbcr_metal_fixed_run_native};
#endif
