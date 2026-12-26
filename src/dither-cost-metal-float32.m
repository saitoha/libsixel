/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <math.h>
#include <string.h>

#include "compat_stub.h"
#include "colorspace.h"
#include "dither-cost.h"
#include "dither-cost-metal-float32.h"
#include "dither-policy-lso2-metal-float32.h"
#include "dither-policy-private.h"
#include "filter-colors-metal-float32.h"
#include "loader-common.h"

static char const *const dither_cost_rgbf32_source[] = {
#include <generated-metal/dither-cost-metal-float32-shader.inc.h>
    NULL
};

typedef struct sixel_cost_rgbf32_params {
    uint32_t segments, weight, diffuse_kept, clamp_policy;
    float margin, deadzone_squared, perturb;
    uint32_t perturb_seed;
} sixel_cost_rgbf32_params_t;

/* The caller serializes every use of the cached pipelines. Each entry holds
 * the kernel and, for a lookup with a table, its builder. */
static NSMutableDictionary *g_cost_rgbf32_cache;

static int
sixel_cost_rgbf32_append(NSMutableString *source, char const *text)
{
    NSString *chunk;

    chunk = [NSString stringWithUTF8String:text];
    if (chunk == nil) return 0;
    [source appendString:chunk];
    return 1;
}

static NSMutableString *
sixel_cost_rgbf32_compose(
    sixel_dither_cost_metal_float32_record_t const *r, int perturb)
{
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    NSMutableString *source;
    size_t i;

    program = r->diffusion.lookup;
    source = [NSMutableString stringWithString:
        @"#include <metal_stdlib>\nusing namespace metal;\n"];
    if (program != NULL) {
        /* Ask for the point query of programs that also serve other uses. */
        [source appendString:@"#define DITHER_COST_LOOKUP 1\n"
                              "#define SIXEL_RGBF32_FEEDBACK_LOOKUP 1\n"
                              "#define SIXEL_RGBF32_FEEDBACK_RGB_ORDER 1\n"];
        if (program->source_prefix != NULL &&
                !sixel_cost_rgbf32_append(source, program->source_prefix))
            return nil;
        for (i = 0; i < program->chunk_count; ++i) {
            if (!sixel_cost_rgbf32_append(source, program->chunks[i]))
                return nil;
        }
    }
    if (r->space == SIXEL_COLORSPACE_OKLAB) {
        [source appendString:@"\n#undef SIXEL_OKLAB_WORKSPACE\n"
                              "#define SIXEL_OKLAB_WORKSPACE 1\n"];
    } else if (r->space) {
        [source appendString:@"\n#define SIXEL_NATIVE_WORKSPACE 1\n"
                              "#define LIBSIXEL_NAMED_WORKSPACE_ONLY 1\n"];
        sixel_filter_colors_metal_float32_append_shader(
            (__bridge void *)source);
    }
    /* The comparison kernel is not used here. This form needs no lookup. */
    [source appendString:@"#define RGBF32_DELTA_PREINDEXED 1\n"];
    for (i = 0; r->retained_source[i] != NULL; ++i) {
        if (!sixel_cost_rgbf32_append(source, r->retained_source[i]))
            return nil;
    }
    if (sixel_dither_cost_metal_append_taps((__bridge void *)source,
            r->method, perturb) != SIXEL_OK) return nil;
    for (i = 0; dither_cost_rgbf32_source[i] != NULL; ++i) {
        if (!sixel_cost_rgbf32_append(source, dither_cost_rgbf32_source[i]))
            return nil;
    }
    return source;
}

static NSArray *
sixel_cost_rgbf32_prepare(
    sixel_dither_cost_metal_float32_record_t const *r, int perturb)
{
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    id<MTLDevice> device;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    id<MTLComputePipelineState> pipeline;
    MTLCompileOptions *options;
    NSMutableArray *pipelines;
    NSMutableString *source;
    NSString *key, *entry;
    NSError *error;
    char const *detail;
    NSUInteger i, count;

    program = r->diffusion.lookup;
    device = r->diffusion.command.device;
    /* Immutable strings identify a lookup program. */
    key = [NSString stringWithFormat:@"%p:%p:%p:%p:%d:%d:%d",
        (void *)device, program != NULL ? (void const *)program->chunks : NULL,
        program != NULL ? (void const *)program->source_prefix : NULL,
        program != NULL ? (void const *)program->build_entry : NULL,
        r->space, r->method, perturb];
    pipelines = g_cost_rgbf32_cache[key];
    if (pipelines != nil) return pipelines;
    error = nil;
    source = sixel_cost_rgbf32_compose(r, perturb);
    if (source == nil) return nil;
    options = [[[MTLCompileOptions alloc] init] autorelease];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* Keep the nonfinite checks. SDKs before mathMode have this property. */
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [device newLibraryWithSource:source options:options
                                     error:&error];
    pipelines = [NSMutableArray array];
    count = program != NULL && program->build_entry != NULL ? 2u : 1u;
    for (i = 0; library != nil && i < count; ++i) {
        entry = i == 0 ? @"dither_gpu_cost_rgbf32"
            : [NSString stringWithUTF8String:program->build_entry];
        function = [library newFunctionWithName:entry];
        pipeline = function != nil ? [device
            newComputePipelineStateWithFunction:function error:&error] : nil;
        [function release];
        if (pipeline == nil) break;
        [pipelines addObject:pipeline];
        [pipeline release];
    }
    [library release];
    if ([pipelines count] != count) {
        detail = [[error localizedDescription] UTF8String];
        sixel_helper_set_additional_message(detail != NULL ? detail :
            "gpu retain: Metal FP32 byte cost is unavailable.");
        return nil;
    }
    if (g_cost_rgbf32_cache == nil)
        g_cost_rgbf32_cache = [[NSMutableDictionary alloc] init];
    /* A program keeps a few lookups at most. Drop them all past a bound. */
    if ([g_cost_rgbf32_cache count] >= 16u)
        [g_cost_rgbf32_cache removeAllObjects];
    g_cost_rgbf32_cache[key] = pipelines;
    return pipelines;
}

/* Record the table of the current palette before the dither reads it. */
static SIXELSTATUS
sixel_cost_rgbf32_build(sixel_metal_float32_diffusion_record_t const *r,
    id<MTLComputePipelineState> builder, id<MTLBuffer> workspace)
{
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    sixel_gpu_lookup_rgbf32_build_pass_t single;
    sixel_gpu_lookup_rgbf32_build_pass_t const *passes;
    id<MTLComputeCommandEncoder> compute;
    uint32_t counts[2], stage, count;

    program = r->lookup;
    memset(&single, 0, sizeof(single));
    single.groups = program->build_groups;
    single.threads = program->build_threads;
    passes = program->build_passes != NULL ? program->build_passes : &single;
    count = program->build_passes != NULL
        ? (uint32_t)program->build_pass_count : 1u;
    for (stage = 0; stage < count; ++stage) {
        if (passes[stage].groups != 0 && (passes[stage].threads == 0 ||
                passes[stage].threads > builder.maxTotalThreadsPerThreadgroup))
            return SIXEL_FEATURE_ERROR;
    }
    compute = [r->command computeCommandEncoder];
    if (compute == nil) return SIXEL_BAD_ALLOCATION;
    counts[0] = r->width * r->height;
    counts[1] = r->colors;
    [compute setComputePipelineState:builder];
    [compute setBuffer:r->palette offset:0 atIndex:0];
    [compute setBytes:counts length:sizeof(counts) atIndex:1];
    [compute setBuffer:workspace offset:0 atIndex:2];
    if (program->build_passes != NULL)
        [compute setBytes:program->configuration
                   length:program->configuration_size atIndex:3];
    for (stage = 0; stage < count; ++stage) {
        if (passes[stage].groups == 0) continue;
        if (program->build_passes != NULL)
            [compute setBytes:&stage length:sizeof(stage) atIndex:4];
        [compute dispatchThreadgroups:MTLSizeMake(passes[stage].groups, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(passes[stage].threads, 1, 1)];
    }
    [compute endEncoding];
    return SIXEL_OK;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_cost_metal_float32_encode(
    sixel_dither_cost_metal_float32_record_t const *r,
    sixel_metal_float32_diffusion_scratch_t *scratch)
{
    sixel_metal_float32_diffusion_record_t const *d;
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    sixel_cost_rgbf32_params_t params;
    id<MTLComputePipelineState> pipeline;
    id<MTLComputeCommandEncoder> compute;
    id<MTLBuffer> workspace, weights;
    NSArray *pipelines;
    SIXELSTATUS status;
    float deadzone;
    int perturb;

    d = &r->diffusion;
    program = d->lookup;
    if (program != NULL && program->tile_edge != 0) return SIXEL_FEATURE_ERROR;
    perturb = r->method == SIXEL_DIFFUSE_FS &&
        d->options.diffusion_perturb > 0.0f;
    pipelines = sixel_cost_rgbf32_prepare(r, perturb);
    if (pipelines == nil) return SIXEL_FEATURE_ERROR;
    pipeline = pipelines[0];
    workspace = d->lookup_workspace;
    if (program != NULL && workspace == nil) {
        if ([scratch->workspace device] != d->command.device ||
                [scratch->workspace length] < program->workspace_size) {
            [scratch->workspace release];
            scratch->workspace = [d->command.device
                newBufferWithLength:program->workspace_size
                options:MTLResourceStorageModePrivate];
        }
        workspace = scratch->workspace;
        if (workspace == nil) return SIXEL_BAD_ALLOCATION;
        if ([pipelines count] > 1u) {
            status = sixel_cost_rgbf32_build(d, pipelines[1], workspace);
            if (status != SIXEL_OK) return status;
        }
    }
    weights = nil;
    if (r->method == SIXEL_DIFFUSE_LSO2) {
        weights = [(id<MTLBuffer>)sixel_lso2_rgbf32_cost_weights(
            (int)d->options.lso2_gain) autorelease];
        if (weights == nil) return SIXEL_BAD_ALLOCATION;
        if ([weights device] != d->command.device) return SIXEL_FEATURE_ERROR;
    }
    deadzone = (float)(d->options.diffusion_deadzone / 255.0);
    params = (sixel_cost_rgbf32_params_t){
        /* Staggered bands need one more segment on the right. */
        (d->width - 1u) / SIXEL_COST_METAL_SEGMENT + 2u, r->byte_weight,
        r->diffuse_kept != 0, (uint32_t)d->options.clamp_policy,
        (float)(d->options.clamp_threshold - 1.0), deadzone * deadzone,
        d->options.diffusion_perturb,
        (uint32_t)d->options.diffusion_perturb_seed
    };
    compute = [d->command computeCommandEncoder];
    if (compute == nil) return SIXEL_BAD_ALLOCATION;
    [compute setComputePipelineState:pipeline];
    [compute setBuffer:d->pixels offset:0 atIndex:0];
    [compute setBuffer:d->palette offset:0 atIndex:1];
    [compute setBuffer:d->indexes offset:0 atIndex:2];
    [compute setBytes:r->delta length:r->delta_size atIndex:3];
    [compute setBuffer:r->skip offset:0 atIndex:4];
    /* Without a plane the kernel never reads these two. */
    [compute setBuffer:r->history != nil ? r->history : d->palette
                offset:0 atIndex:5];
    [compute setBuffer:r->valid != nil ? r->valid : d->palette
                offset:0 atIndex:6];
    [compute setBytes:r->wire length:(size_t)d->colors * 3u atIndex:7];
    [compute setBytes:r->levels length:256u * sizeof(float) atIndex:8];
    [compute setBuffer:d->failure offset:0 atIndex:9];
    [compute setBytes:r->thresholds length:r->thresholds_size atIndex:10];
    if (workspace != nil) [compute setBuffer:workspace offset:0 atIndex:11];
    [compute setBytes:r->activity length:r->activity_size atIndex:12];
    if (program != NULL && program->build_passes != NULL)
        [compute setBytes:program->configuration
                   length:program->configuration_size atIndex:13];
    [compute setBytes:&params length:sizeof(params) atIndex:14];
    if (weights != nil) [compute setBuffer:weights offset:0 atIndex:15];
    [compute setBytes:r->linear length:512u * sizeof(float) atIndex:19];
    /* These threads run long. Small groups reach every core. */
    [compute dispatchThreads:MTLSizeMake((size_t)params.segments *
            ((d->height - 1u) / 6u + 1u), 1, 1)
        threadsPerThreadgroup:MTLSizeMake(pipeline.threadExecutionWidth,
            1, 1)];
    [compute endEncoding];
    sixel_trace_topic_message("palette_resident",
        "LSXMETALRECORD1|precision=float32|dither=cost|lookup=%s"
        "|byte_weight=%u", program != NULL ? program->logical_name : "none",
        r->byte_weight);
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
