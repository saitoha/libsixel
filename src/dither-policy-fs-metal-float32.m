/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "compat_stub.h"
#include "dither-policy-fs-metal-float32.h"
#include "palette-apply-metal-float32.h"
#include "gpu-runtime-metal.h"
#include "loader-common.h"
#include "bluenoise_64x64.h"

typedef struct sixel_fs_rgbf32_params {
    uint32_t width, height, colors, serpentine;
    uint32_t step, tiles_x, clamp_policy, source_tail;
    float margin, deadzone_squared;
    uint32_t index_tail, original_count, exact_limit, capture_query;
    float perturb;
    uint32_t perturb_seed;
} sixel_fs_rgbf32_params_t;

enum { FS_RGBF32_PARAMETER_STRIDE = 256 };

static pthread_mutex_t g_fs_rgbf32_lock = PTHREAD_MUTEX_INITIALIZER;
/* Cell executions serialize the workspace and reusable scratch buffers.
 * Pipeline compilation uses its own lock and never acquires this one. */
static pthread_mutex_t g_fs_rgbf32_cells_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLBuffer> g_fs_rgbf32_cells_workspace, g_fs_rgbf32_cells_residuals;
static id<MTLBuffer> g_fs_rgbf32_cells_result;
#if __has_include(<Metal/MTLResidencySet.h>)
static id<MTLResidencySet> g_fs_rgbf32_residency;
#endif
static char const *const *g_fs_rgbf32_cells_key_chunks;
static char const *g_fs_rgbf32_cells_key_entry;
static char const *g_fs_rgbf32_cells_key_prefix;
static size_t g_fs_rgbf32_cells_key_shape[3];
static uint32_t g_fs_rgbf32_cells_key_counts[2];
static float g_fs_rgbf32_cells_key_palette[3 * SIXEL_PALETTE_MAX];
static id<MTLDevice> g_fs_rgbf32_device;
static id<MTLCommandQueue> g_fs_rgbf32_queue;
static id<MTLComputePipelineState> g_fs_rgbf32_pipeline;
static id<MTLComputePipelineState> g_fs_rgbf32_packed_pipeline;
static id<MTLComputePipelineState> g_fs_rgbf32_lookup_pipeline;
static id<MTLComputePipelineState> g_fs_rgbf32_lookup_builder;
static id<MTLComputePipelineState> g_fs_oklab_seeds;
static id<MTLComputePipelineState> g_fs_rgbf32_tile_pipeline;
static char const *const *g_fs_rgbf32_tile_chunks;
static char const *const *g_fs_rgbf32_lookup_chunks;
static char const *g_fs_rgbf32_lookup_entry;
static int g_fs_rgbf32_lookup_is_cell;
static char const *g_fs_rgbf32_lookup_prefix;
static id<MTLBuffer> g_fs_rgbf32_phase;
static id<MTLBuffer> g_fs_rgbf32_positions;
static id<MTLBuffer> g_fs_rgbf32_tile_positions;
static char const *const fs_rgbf32_source[] = {
#include <generated-metal/dither-policy-fs-metal-float32-shader.inc.h>
    NULL
};

/* Match the translated rank tile used by the byte solver. Each phase needs
 * exactly one quarter of its positions to cover every pixel once per cycle. */
static int
sixel_fs_rgbf32_make_phases(unsigned char *phase, uint32_t *positions)
{
    uint32_t counts[4] = { 0 };
    size_t x, y;
    unsigned int bucket;

    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            bucket = sixel_bn64[((y + 7) & 63u) * 64u +
                                ((x + 43) & 63u)] / 64u;
            if (counts[bucket] >= 1024u) {
                return 0;
            }
            phase[y * 64u + x] = (unsigned char)bucket;
            positions[bucket * 1024u + counts[bucket]++] =
                (uint32_t)(y * 64u + x);
        }
    }
    return 1;
}

static int
sixel_fs_rgbf32_prepare_device(void)
{
    unsigned char phase[4096];
    uint32_t positions[4096];

    if (g_fs_rgbf32_queue != nil) return 1;
    if (!sixel_fs_rgbf32_make_phases(phase, positions)) return 0;
    if (g_fs_rgbf32_device == nil) {
        g_fs_rgbf32_device = MTLCreateSystemDefaultDevice();
    }
    g_fs_rgbf32_queue = [g_fs_rgbf32_device newCommandQueue];
    g_fs_rgbf32_phase = [g_fs_rgbf32_device newBufferWithBytes:phase
        length:sizeof(phase) options:MTLResourceStorageModeShared];
    g_fs_rgbf32_positions = [g_fs_rgbf32_device newBufferWithBytes:positions
        length:sizeof(positions) options:MTLResourceStorageModeShared];
    if (g_fs_rgbf32_queue == nil || g_fs_rgbf32_phase == nil ||
            g_fs_rgbf32_positions == nil) {
        [g_fs_rgbf32_positions release];
        [g_fs_rgbf32_phase release];
        [g_fs_rgbf32_queue release];
        g_fs_rgbf32_queue = nil;
        return 0;
    }
    return 1;
}

static int
sixel_fs_rgbf32_prepare_tile_positions(void)
{
    /* Keep these sender offsets in the shader's accumulation order. */
    static int const offsets[][2] = {
        { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }
    };
    unsigned char const *phase;
    uint32_t tile_positions[4096][2];
    uint32_t counts[4] = { 0 };
    uint32_t tile, x, y, position, bucket, tile_x, tile_y, tap;
    uint32_t entry, packed, scan;
    int sx, sy, direction;

    if (g_fs_rgbf32_tile_positions != nil) return 1;
    phase = [g_fs_rgbf32_phase contents];
    /* Morton order keeps the collective's samples close. The 64-pixel
     * rank tile also repeats the sender phases and serpentine row parity. */
    for (tile = 0; tile < 64u; ++tile) {
        tile_x = (tile & 1u) | ((tile >> 1u) & 2u) | ((tile >> 2u) & 4u);
        tile_y = ((tile >> 1u) & 1u) | ((tile >> 2u) & 2u) |
                 ((tile >> 3u) & 4u);
        for (y = 0; y < 8u; ++y) {
            for (x = 0; x < 8u; ++x) {
                position = (tile_y * 8u + y) * 64u + tile_x * 8u + x;
                bucket = phase[position];
                entry = bucket * 1024u + counts[bucket]++;
                for (scan = 0; scan < 2u; ++scan) {
                    packed = position;
                    for (tap = 0;
                            tap < sizeof(offsets) / sizeof(*offsets); ++tap) {
                        sy = (int)(position / 64u) - offsets[tap][1];
                        direction = scan && (sy & 1) ? -1 : 1;
                        sx = (int)(position % 64u) -
                            direction * offsets[tap][0];
                        if (phase[((unsigned int)sy & 63u) * 64u +
                                  ((unsigned int)sx & 63u)] < bucket) {
                            packed |= 1u << (12u + tap);
                        }
                    }
                    tile_positions[entry][scan] = packed;
                }
            }
        }
    }
    g_fs_rgbf32_tile_positions = [g_fs_rgbf32_device
        newBufferWithBytes:tile_positions length:sizeof(tile_positions)
        options:MTLResourceStorageModeShared];
    return g_fs_rgbf32_tile_positions != nil;
}

/* Source chunks identify an immutable lookup program. Retain the selected
 * pipelines for this call before permitting replacement of the cached pair. */
static int
sixel_fs_rgbf32_prepare(
    sixel_gpu_lookup_rgbf32_program_view_t const *program, int cell,
    id<MTLComputePipelineState> *pipeline, id<MTLComputePipelineState> *builder,
    id<MTLComputePipelineState> *seeds)
{
    NSMutableString *source;
    NSString *chunk;
    MTLCompileOptions *options;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    id<MTLComputePipelineState> compiled, build, seed_pipeline, *exhaustive;
    NSError *error;
    char const *detail;
    size_t i;
    int oklab;

    oklab = program != NULL && program->build_entry != NULL &&
        strcmp(program->build_entry, "fhedt_oklab_build") == 0;
    error = nil;
    *pipeline = nil;
    *builder = nil;
    if (seeds != NULL) *seeds = nil;
    (void)pthread_mutex_lock(&g_fs_rgbf32_lock);
    if (!sixel_fs_rgbf32_prepare_device()) goto end;
    if ((cell || (program != NULL && program->tile_edge != 0)) &&
            !sixel_fs_rgbf32_prepare_tile_positions()) goto end;
    exhaustive = cell ? &g_fs_rgbf32_packed_pipeline : &g_fs_rgbf32_pipeline;
    if (program == NULL && *exhaustive != nil) {
        *pipeline = [*exhaustive retain];
        goto end;
    }
    if (program != NULL && program->tile_edge != 0 &&
            program->chunks == g_fs_rgbf32_tile_chunks) {
        *pipeline = [g_fs_rgbf32_tile_pipeline retain];
        goto end;
    }
    if (program != NULL && program->chunks == g_fs_rgbf32_lookup_chunks &&
            program->build_entry == g_fs_rgbf32_lookup_entry &&
            program->source_prefix == g_fs_rgbf32_lookup_prefix &&
            cell == g_fs_rgbf32_lookup_is_cell) {
        *pipeline = [g_fs_rgbf32_lookup_pipeline retain];
        *builder = [g_fs_rgbf32_lookup_builder retain];
        if (seeds != NULL) *seeds = [g_fs_oklab_seeds retain];
        goto end;
    }

    source = [NSMutableString string];
    if (cell) {
        [source appendString:@"#define FS_FP32_CELL_LOOKUP 1\n"
                              "#define SIXEL_RGBF32_FEEDBACK_LOOKUP 1\n"];
    }
    if (program != NULL) {
        [source appendString:@"#define FS_FP32_LOOKUP_PROGRAM 1\n"];
        if (program->source_prefix != NULL) {
            [source appendString:
                [NSString stringWithUTF8String:program->source_prefix]];
        }
        for (i = 0; i < program->chunk_count; ++i) {
            if (program->chunks[i] == NULL) goto end;
            chunk = [NSString stringWithUTF8String:program->chunks[i]];
            if (chunk == nil) goto end;
            [source appendString:chunk];
        }
    }
    for (i = 0; fs_rgbf32_source[i] != NULL; ++i) {
        [source appendString:
            [NSString stringWithUTF8String:fs_rgbf32_source[i]]];
    }
    options = [[[MTLCompileOptions alloc] init] autorelease];
    /* Keep separate FP32 operations and retain nonfinite checks.
     * The legacy property also works on SDKs before mathMode. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [g_fs_rgbf32_device newLibraryWithSource:source
        options:options error:&error];
    function = [library
        newFunctionWithName:@"sixel_gpu_palette_rgbf32_fs"];
    compiled = function != nil ? [g_fs_rgbf32_device
        newComputePipelineStateWithFunction:function error:&error] : nil;
    [function release];
    build = nil;
    if (compiled != nil && program != NULL && program->build_entry != NULL) {
        function = [library newFunctionWithName:
            [NSString stringWithUTF8String:program->build_entry]];
        if (function != nil) {
            build = [g_fs_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        }
        [function release];
    }
    seed_pipeline = nil;
    if (build != nil && oklab) {
        function = [library newFunctionWithName:@"fhedt_oklab_seeds"];
        if (function != nil)
            seed_pipeline = [g_fs_rgbf32_device
                newComputePipelineStateWithFunction:function error:&error];
        [function release];
    }
    [library release];
    if (compiled == nil || (program != NULL &&
            program->build_entry != NULL && build == nil) ||
            (oklab && seed_pipeline == nil)) {
        [seed_pipeline release];
        [build release];
        [compiled release];
        goto end;
    }
    if (program == NULL) {
        *exhaustive = compiled;
    } else if (program->tile_edge != 0) {
        [g_fs_rgbf32_tile_pipeline release];
        g_fs_rgbf32_tile_chunks = program->chunks;
        g_fs_rgbf32_tile_pipeline = compiled;
    } else {
        [g_fs_oklab_seeds release];
        g_fs_oklab_seeds = seed_pipeline;
        [g_fs_rgbf32_lookup_builder release];
        [g_fs_rgbf32_lookup_pipeline release];
        g_fs_rgbf32_lookup_chunks = program->chunks;
        g_fs_rgbf32_lookup_entry = program->build_entry;
        g_fs_rgbf32_lookup_is_cell = cell;
        g_fs_rgbf32_lookup_prefix = program->source_prefix;
        g_fs_rgbf32_lookup_pipeline = compiled;
        g_fs_rgbf32_lookup_builder = build;
    }
    *pipeline = [compiled retain];
    *builder = [build retain];
    if (seeds != NULL) *seeds = [seed_pipeline retain];

end:
    (void)pthread_mutex_unlock(&g_fs_rgbf32_lock);
    if (*pipeline == nil) {
        detail = [[error localizedDescription] UTF8String];
        sixel_helper_set_additional_message(detail != NULL ? detail :
            "gpu palette apply: Metal FP32 FS is unavailable.");
    }
    return *pipeline != nil;
}

static void
sixel_fs_rgbf32_precompile(
    sixel_gpu_lookup_rgbf32_program_view_t const *program, int cell)
{
    id<MTLComputePipelineState> pipeline, builder;

    @autoreleasepool {
        (void)sixel_fs_rgbf32_prepare(program, cell, &pipeline, &builder, NULL);
        [builder release];
        [pipeline release];
    }
}

void
sixel_fs_rgbf32_prepare_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    sixel_fs_rgbf32_precompile(program, 0);
}

void
sixel_fs_rgbf32_prepare_cell_lookup(
    sixel_gpu_lookup_rgbf32_program_view_t const *program)
{
    sixel_fs_rgbf32_precompile(program, 1);
}

static id<MTLBuffer>
sixel_fs_rgbf32_reserve(id<MTLBuffer> *slot, size_t bytes,
    MTLResourceOptions options)
{
    id<MTLBuffer> replacement;

    if ([*slot length] >= bytes &&
            [*slot storageMode] == (options >> MTLResourceStorageModeShift))
        return [*slot retain];
    replacement = [g_fs_rgbf32_device newBufferWithLength:bytes
        options:options];
    if (replacement == nil) return nil;
    [*slot release];
    *slot = replacement;
    return [replacement retain];
}

/* Bring the first bounded residual allocation onto the device while the
 * palette is constructed. The owning frame releases the lease on all exits. */
int
sixel_fs_rgbf32_prepare_residuals(int width, int height)
{
#if __has_include(<Metal/MTLResidencySet.h>)
    size_t count, bytes;
    int ready;
    id<MTLDevice> device;
    id<MTLBuffer> buffer;

    if (@available(macOS 15.0, iOS 18.0, *)) {
        if (width < 1 || height < 1 || (size_t)width >
                (64u * 1024u * 1024u - 15u) / (24u * (size_t)height))
            return 0;
        count = (size_t)width * (size_t)height;
        bytes = count * 12u + ((count * 12u + 15u) & ~(size_t)15u);
        ready = 0;
        (void)pthread_mutex_lock(&g_fs_rgbf32_cells_lock);
        if (g_fs_rgbf32_residency == nil &&
                [g_fs_rgbf32_cells_residuals length] < bytes) {
            device = MTLCreateSystemDefaultDevice();
            buffer = [device newBufferWithLength:bytes
                options:MTLResourceStorageModePrivate];
            if (buffer != nil) {
                g_fs_rgbf32_residency =
                    sixel_gpu_metal_new_residency_set(device);
                if (g_fs_rgbf32_residency != nil) {
                    [g_fs_rgbf32_residency addAllocation:buffer];
                    [g_fs_rgbf32_residency commit];
                    [g_fs_rgbf32_residency requestResidency];
                    [g_fs_rgbf32_cells_residuals release];
                    g_fs_rgbf32_cells_residuals = [buffer retain];
                    ready = 1;
                }
                [buffer release];
            }
            [device release];
        }
        (void)pthread_mutex_unlock(&g_fs_rgbf32_cells_lock);
        return ready;
    }
#else
    (void)width;
    (void)height;
#endif
    return 0;
}

void
sixel_fs_rgbf32_release_residuals(void)
{
#if __has_include(<Metal/MTLResidencySet.h>)
    if (@available(macOS 15.0, iOS 18.0, *)) {
        (void)pthread_mutex_lock(&g_fs_rgbf32_cells_lock);
        [g_fs_rgbf32_residency endResidency];
        [g_fs_rgbf32_residency release];
        g_fs_rgbf32_residency = nil;
        (void)pthread_mutex_unlock(&g_fs_rgbf32_cells_lock);
    }
#endif
}

/* One encoder preserves bindings for initialization and both phase cycles.
 * Resident parameters get their color count from the producer on the GPU. */
static void
sixel_fs_rgbf32_record_phases(id<MTLComputeCommandEncoder> compute,
    sixel_fs_rgbf32_params_t *params, id<MTLBuffer> resident,
    NSUInteger initial_lanes, NSUInteger group_width)
{
    NSUInteger pass, lanes, groups, phase_lanes;

    phase_lanes = (NSUInteger)params->tiles_x *
        ((params->height + 63u) / 64u) * 1024u;
    for (pass = 0; pass < 9; ++pass) {
        params->step = pass == 0 ? 8u : (uint32_t)(pass - 1u);
        lanes = pass == 0 ? initial_lanes : phase_lanes;
        groups = (lanes + group_width - 1u) / group_width;
        if (resident != nil)
            [compute setBuffer:resident
                        offset:pass * FS_RGBF32_PARAMETER_STRIDE atIndex:7];
        else
            [compute setBytes:params length:sizeof(*params) atIndex:7];
        [compute dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(group_width, 1, 1)];
    }
}

/* The standalone and retained paths use the same palette builder stages. */
static int
sixel_fs_rgbf32_record_build(id<MTLCommandBuffer> command,
    id<MTLComputePipelineState> builder, id<MTLBuffer> palette,
    id<MTLBuffer> workspace, sixel_gpu_lookup_rgbf32_program_view_t const *program,
    uint32_t const counts[2], id<MTLComputePipelineState> seeds,
    id<MTLBuffer> failure, NSUInteger failure_offset)
{
    id<MTLComputeCommandEncoder> compute;
    sixel_gpu_lookup_rgbf32_build_pass_t const *pass;
    uint32_t stage;
    NSUInteger limit;

    limit = builder.maxTotalThreadsPerThreadgroup;
    if (program->build_passes == NULL) {
        if (program->build_threads == 0 || program->build_threads > limit)
            return 0;
    } else {
        for (stage = 0; stage < program->build_pass_count; ++stage) {
            pass = &program->build_passes[stage];
            if (pass->groups != 0 &&
                    (pass->threads == 0 || pass->threads > limit))
                return 0;
        }
    }
    compute = [command computeCommandEncoder];
    if (compute == nil) return 0;
    [compute setComputePipelineState:builder];
    [compute setBuffer:palette offset:0 atIndex:0];
    [compute setBytes:counts length:2u * sizeof(*counts) atIndex:1];
    [compute setBuffer:workspace offset:0 atIndex:2];
    if (seeds != nil) {
        [compute setBuffer:workspace offset:program->workspace_size -
            SIXEL_PALETTE_MAX * sizeof(uint32_t) atIndex:3];
        [compute setBuffer:failure offset:failure_offset atIndex:9];
        [compute setComputePipelineState:seeds];
        [compute dispatchThreads:MTLSizeMake(counts[1], 1, 1)
            threadsPerThreadgroup:MTLSizeMake(seeds.threadExecutionWidth,
                                             1, 1)];
        [compute memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [compute setComputePipelineState:builder];
    }
    if (program->build_passes == NULL) {
        [compute dispatchThreadgroups:MTLSizeMake(program->build_groups, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(program->build_threads, 1, 1)];
    } else {
        [compute setBytes:program->configuration
                   length:program->configuration_size atIndex:3];
        for (stage = 0; stage < program->build_pass_count; ++stage) {
            pass = &program->build_passes[stage];
            if (pass->groups == 0) continue;
            [compute setBytes:&stage length:sizeof(stage) atIndex:4];
            [compute dispatchThreadgroups:MTLSizeMake(pass->groups, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(pass->threads, 1, 1)];
        }
    }
    [compute endEncoding];
    return 1;
}

SIXELSTATUS
sixel_fs_metal_float32_record(id<MTLCommandBuffer> command,
    id<MTLBuffer> pixels, id<MTLBuffer> palette, id<MTLBuffer> count,
    NSUInteger count_offset, id<MTLBuffer> indexes, id<MTLBuffer> failure,
    NSUInteger failure_offset, id<MTLBuffer> queries,
    unsigned int width, unsigned int height, unsigned int exact_limit,
    sixel_fs_metal_float32_resident_options_t const *options,
    sixel_fs_metal_float32_scratch_t *scratch)
{
    id<MTLComputePipelineState> pipeline, builder, seeds;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> compute;
    id<MTLBuffer> params_buffer, a, b, workspace;
    id<MTLDevice> device;
    sixel_fs_rgbf32_params_t params;
    size_t pixels_count, bytes, second_plane, residual_bytes;
    NSUInteger initial_lanes, group_width;
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    uint32_t counts[2];
    int cell, packed, tiled;
    unsigned int pass;
    float deadzone;
    SIXELSTATUS status;

    program = options->lookup;
    cell = options->cell;
    tiled = program != NULL && program->tile_edge != 0u;
    packed = cell || tiled;
    if (!sixel_fs_rgbf32_prepare(program, cell, &pipeline, &builder, &seeds))
        return SIXEL_FALSE;
    device = command.device;
    pixels_count = (size_t)width * height;
    bytes = pixels_count * 3u * sizeof(float);
    second_plane = (bytes + 15u) & ~(size_t)15u;
    status = SIXEL_FALSE;
    params_buffer = nil;
    a = nil;
    b = nil;
    workspace = nil;
    if (device != g_fs_rgbf32_device)
        goto end;
    if (count != nil)
        params_buffer = [device newBufferWithLength:
            9u * FS_RGBF32_PARAMETER_STRIDE
            options:MTLResourceStorageModeShared];
    if (!packed)
        bytes = pixels_count * 4u * sizeof(float);
    residual_bytes = bytes + (packed ? second_plane : 0u);
    a = scratch != NULL
        ? sixel_fs_rgbf32_reserve(&scratch->residuals, residual_bytes,
                                  MTLResourceStorageModePrivate)
        : [device newBufferWithLength:residual_bytes
            options:MTLResourceStorageModePrivate];
    if (!packed)
        b = [device newBufferWithLength:bytes
            options:MTLResourceStorageModePrivate];
    if (builder != nil)
        workspace = scratch != NULL
            ? sixel_fs_rgbf32_reserve(&scratch->workspace,
                program->workspace_size, MTLResourceStorageModePrivate)
            : [device newBufferWithLength:program->workspace_size
                options:MTLResourceStorageModePrivate];
    if ((count != nil && params_buffer == nil) || a == nil ||
            (!packed && b == nil) ||
            (builder != nil && workspace == nil))
        goto end;

    deadzone = (float)(options->deadzone / 255.0);
    params = (sixel_fs_rgbf32_params_t){width, height, options->color_limit,
        options->scan == SIXEL_SCAN_SERPENTINE, 0, (width + 63u) / 64u,
        (uint32_t)options->clamp, (uint32_t)pixels_count,
        (float)(options->threshold - 1.0), deadzone * deadzone,
        (uint32_t)pixels_count, 0, exact_limit, queries != nil,
        options->perturb, options->perturb_seed
    };
    /* A retained frame already knows its palette count on the host. */
    if (count != nil) {
        for (pass = 0; pass < 9; ++pass) {
            params.step = pass == 0 ? 8u : pass - 1u;
            memcpy((unsigned char *)params_buffer.contents +
                       pass * FS_RGBF32_PARAMETER_STRIDE,
                   &params, sizeof(params));
        }
        blit = [command blitCommandEncoder];
        if (blit == nil)
            goto end;
        for (pass = 0; pass < 9; ++pass) {
            [blit copyFromBuffer:count sourceOffset:count_offset
                toBuffer:params_buffer destinationOffset:
                    pass * FS_RGBF32_PARAMETER_STRIDE +
                    offsetof(sixel_fs_rgbf32_params_t, colors)
                size:sizeof(params.colors)];
            if (exact_limit != 0u)
                [blit copyFromBuffer:count sourceOffset:0
                    toBuffer:params_buffer destinationOffset:
                    pass * FS_RGBF32_PARAMETER_STRIDE +
                        offsetof(sixel_fs_rgbf32_params_t, original_count)
                    size:sizeof(params.original_count)];
        }
        [blit endEncoding];
    }

    if (builder != nil) {
        counts[0] = (uint32_t)pixels_count;
        counts[1] = options->color_limit;
        if (!sixel_fs_rgbf32_record_build(command, builder, palette, workspace,
                program, counts, seeds, failure, failure_offset))
            goto end;
    }

    group_width = pipeline.threadExecutionWidth * 4u;
    initial_lanes = pixels_count;
    if (tiled) {
        if (!sixel_gpu_metal_blockcull_width(group_width / 4u) ||
                group_width > pipeline.maxTotalThreadsPerThreadgroup)
            goto end;
        if (options->color_limit > 32u)
            initial_lanes = ((width + 7u) / 8u) *
                (NSUInteger)((height + 3u) / 4u) * 32u;
    }
    compute = [command computeCommandEncoder];
    if (compute == nil)
        goto end;
    [compute setComputePipelineState:pipeline];
    [compute setBuffer:pixels offset:0 atIndex:0];
    [compute setBuffer:palette offset:0 atIndex:1];
    [compute setBuffer:a offset:0 atIndex:2];
    [compute setBuffer:packed ? a : b
                 offset:packed ? second_plane : 0u atIndex:3];
    [compute setBuffer:indexes offset:0 atIndex:4];
    [compute setBuffer:g_fs_rgbf32_phase offset:0 atIndex:5];
    [compute setBuffer:packed ? g_fs_rgbf32_tile_positions :
                g_fs_rgbf32_positions offset:0 atIndex:6];
    [compute setBuffer:failure offset:failure_offset atIndex:8];
    [compute setBuffer:queries != nil ? queries : pixels offset:0 atIndex:13];
    if (tiled) {
        [compute setBuffer:pixels offset:0 atIndex:9];
    } else if (workspace != nil) {
        [compute setBuffer:workspace offset:0 atIndex:9];
        if (cell) {
            [compute setBuffer:pixels offset:0 atIndex:10];
            [compute setBuffer:indexes offset:0 atIndex:11];
            if (program->configuration != NULL) {
                [compute setBytes:program->configuration
                           length:program->configuration_size atIndex:12];
            }
        }
    }
    sixel_fs_rgbf32_record_phases(compute, &params, params_buffer,
                                 initial_lanes, group_width);
    [compute endEncoding];
    sixel_trace_topic_message("palette_resident",
        "LSXMETALRECORD1|precision=float32|dither=fs|lookup=%s|phases=8",
        program == NULL ? "none" : program->logical_name);
    status = SIXEL_OK;

end:
    [workspace release];
    [b release];
    [a release];
    [params_buffer release];
    [seeds release];
    [builder release];
    [pipeline release];
    return status;
}

/* Encode both cycles in one command buffer. Each encoder boundary orders
 * its phase's writes before the next phase reads the updated generation. */
static SIXELSTATUS
sixel_fs_rgbf32_run(sixel_gpu_fs_rgbf32_request_t const *r, sixel_index_t *dest,
    sixel_fs_rgbf32_params_t *params, size_t count, int cell, void *metal_input,
    int scratch)
{
    id<MTLBuffer> pixels, borrowed, upload, palette, direct, result;
    id<MTLBuffer> a, b, invalid, workspace, positions;
    id<MTLComputePipelineState> pipeline, builder;
    sixel_gpu_lookup_rgbf32_program_view_t const *program;
    uint32_t counts[2];
    size_t shape[3];
    uint64_t submitted;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger group_width, initial_lanes;
    size_t bytes, borrowed_bytes, palette_bytes, result_bytes, residual_bytes;
    size_t second_plane;
    SIXELSTATUS status;
    int tiled, packed, rebuild, trace_wait;

    program = r->lookup_program;
    tiled = program != NULL && program->tile_edge != 0;
    packed = tiled || cell;
    if (packed && count > SIZE_MAX / (6u * sizeof(float)))
        return SIXEL_BAD_ARGUMENT;
    if (!sixel_fs_rgbf32_prepare(program, cell, &pipeline, &builder, NULL)) {
        return SIXEL_FEATURE_ERROR;
    }
    if (cell) (void)pthread_mutex_lock(&g_fs_rgbf32_cells_lock);
    bytes = count * 3u * sizeof(float);
    palette_bytes = (size_t)r->ncolors * 3u * sizeof(float);
    borrowed_bytes = 0;
    borrowed = (id<MTLBuffer>)metal_input;
    if (borrowed != nil && [borrowed device] == g_fs_rgbf32_device &&
            [borrowed contents] == r->pixels && [borrowed length] >= bytes) {
        [borrowed retain];
        borrowed_bytes = bytes;
    } else {
        borrowed = packed ? sixel_gpu_metal_borrow_pages(g_fs_rgbf32_device,
            r->pixels, bytes, 3u * sizeof(float), &borrowed_bytes) : nil;
    }
    upload = borrowed_bytes < bytes ? [g_fs_rgbf32_device
        newBufferWithBytes:(unsigned char const *)r->pixels + borrowed_bytes
        length:bytes - borrowed_bytes options:MTLResourceStorageModeShared]
        : nil;
    pixels = borrowed == nil ? upload : borrowed;
    params->source_tail = borrowed != nil && upload != nil
        ? (uint32_t)(borrowed_bytes / (3u * sizeof(float))) : (uint32_t)count;
    palette = [g_fs_rgbf32_device newBufferWithBytes:r->palette
        length:palette_bytes options:MTLResourceStorageModeShared];
    result_bytes = 0;
    /* Borrow full pages of encoder scratch and stage only the final bytes. */
    direct = cell && scratch ? sixel_gpu_metal_borrow_pages(g_fs_rgbf32_device,
        dest, count, sizeof(*dest), &result_bytes) : nil;
    result = nil;
    if (result_bytes < count) {
        result = cell ? sixel_fs_rgbf32_reserve(&g_fs_rgbf32_cells_result,
            count - result_bytes, MTLResourceStorageModeShared) :
            [g_fs_rgbf32_device newBufferWithLength:count
                options:MTLResourceStorageModeShared];
    }
    params->index_tail = (uint32_t)result_bytes;
    /* Store each generation in a contiguous plane. Sender masks
     * still choose which generation is valid for each tap. */
    second_plane = (bytes + 15u) & ~(size_t)15u;
    residual_bytes = packed ? bytes + second_plane : count * 4u * sizeof(float);
    a = cell ? sixel_fs_rgbf32_reserve(&g_fs_rgbf32_cells_residuals,
        residual_bytes, MTLResourceStorageModePrivate) :
        [g_fs_rgbf32_device newBufferWithLength:residual_bytes
            options:MTLResourceStorageModePrivate];
    b = packed ? nil : [g_fs_rgbf32_device
        newBufferWithLength:residual_bytes
        options:MTLResourceStorageModePrivate];
    invalid = [g_fs_rgbf32_device newBufferWithLength:sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    workspace = nil;
    rebuild = builder != nil;
    if (builder != nil) {
        counts[0] = (uint32_t)count;
        counts[1] = params->colors;
        if (cell) {
            shape[0] = program->workspace_size;
            shape[1] = program->build_groups;
            shape[2] = program->build_threads;
            rebuild = program->chunks != g_fs_rgbf32_cells_key_chunks ||
                program->build_entry != g_fs_rgbf32_cells_key_entry ||
                program->source_prefix != g_fs_rgbf32_cells_key_prefix ||
                memcmp(shape, g_fs_rgbf32_cells_key_shape,
                       sizeof(shape)) != 0 ||
                memcmp(counts, g_fs_rgbf32_cells_key_counts,
                       sizeof(counts)) != 0 ||
                memcmp(r->palette, g_fs_rgbf32_cells_key_palette,
                       palette_bytes) != 0;
            if (rebuild) g_fs_rgbf32_cells_key_chunks = NULL;
            workspace = sixel_fs_rgbf32_reserve(&g_fs_rgbf32_cells_workspace,
                program->workspace_size,
                program->build_passes == NULL ? MTLResourceStorageModePrivate
                                              : MTLResourceStorageModeShared);
        } else {
            workspace = [g_fs_rgbf32_device
                newBufferWithLength:program->workspace_size
                options:MTLResourceStorageModePrivate];
        }
    }
    status = SIXEL_BAD_ALLOCATION;
    if (pixels == nil || palette == nil || invalid == nil ||
            (result_bytes < count && result == nil) ||
            a == nil || (!packed && b == nil) ||
            (builder != nil && workspace == nil) ||
            (borrowed_bytes < bytes && upload == nil)) {
        goto end;
    }
    *(uint32_t *)[invalid contents] = 0;
    status = SIXEL_FEATURE_ERROR;
    command = [g_fs_rgbf32_queue commandBuffer];
    if (rebuild && !sixel_fs_rgbf32_record_build(command, builder, palette,
                            workspace, program, counts, nil, nil, 0))
        goto end;
    group_width = [pipeline threadExecutionWidth] * 4u;
    if (tiled && (!sixel_gpu_metal_blockcull_width(group_width / 4u) ||
                  [pipeline maxTotalThreadsPerThreadgroup] < group_width)) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal FP32 FS tile dispatch unavailable.");
        goto end;
    }
    initial_lanes = count;
    positions = packed ? g_fs_rgbf32_tile_positions
                      : g_fs_rgbf32_positions;
    if (tiled && params->colors > 32u) {
        initial_lanes = ((params->width + 7u) / 8u) *
            (NSUInteger)((params->height + 3u) / 4u) * 32u;
    }
    /* A serial encoder orders the phases and retains invariant bindings.
     * Only the pass parameters change between dispatches. */
    compute = [command computeCommandEncoder];
    if (compute == nil) goto end;
    [compute setComputePipelineState:pipeline];
    [compute setBuffer:pixels offset:0 atIndex:0];
    [compute setBuffer:palette offset:0 atIndex:1];
    [compute setBuffer:a offset:0 atIndex:2];
    [compute setBuffer:packed ? a : b
                 offset:packed ? second_plane : 0u atIndex:3];
    [compute setBuffer:direct == nil ? result : direct offset:0 atIndex:4];
    [compute setBuffer:g_fs_rgbf32_phase offset:0 atIndex:5];
    [compute setBuffer:positions offset:0 atIndex:6];
    [compute setBuffer:invalid offset:0 atIndex:8];
    [compute setBuffer:pixels offset:0 atIndex:13];
    if (tiled) {
        [compute setBuffer:upload == nil ? pixels : upload
                    offset:0 atIndex:9];
    } else if (workspace != nil) {
        [compute setBuffer:workspace offset:0 atIndex:9];
        if (cell) {
            [compute setBuffer:upload == nil ? pixels : upload
                        offset:0 atIndex:10];
            [compute setBuffer:result == nil ? direct : result
                        offset:0 atIndex:11];
            if (program->configuration != NULL) {
                [compute setBytes:program->configuration
                           length:program->configuration_size atIndex:12];
            }
        }
    }
    sixel_fs_rgbf32_record_phases(compute, params, nil, initial_lanes,
                                 group_width);
    [compute endEncoding];
    trace_wait = sixel_trace_topic_is_enabled("gpu_wait");
    submitted = trace_wait ? sixel_gpu_metal_host_tick() : 0u;
    [command commit];
    [command waitUntilCompleted];
    if (trace_wait) {
        sixel_gpu_metal_trace_wait(command,
            program == NULL ? "fs.float32" : program->logical_name,
            submitted, sixel_gpu_metal_host_tick());
    }
    if ([command status] != MTLCommandBufferStatusCompleted) {
        sixel_helper_set_additional_message(
            "gpu palette apply: Metal FP32 FS command failed.");
        goto end;
    }
    if (*(uint32_t *)[invalid contents] != 0) {
        status = SIXEL_BAD_INPUT;
        sixel_helper_set_additional_message("Diffusion: nonfinite sample.");
        goto end;
    }
    if (cell && rebuild) {
        memcpy(g_fs_rgbf32_cells_key_shape, shape, sizeof(shape));
        memcpy(g_fs_rgbf32_cells_key_counts, counts, sizeof(counts));
        memcpy(g_fs_rgbf32_cells_key_palette, r->palette, palette_bytes);
        g_fs_rgbf32_cells_key_entry = program->build_entry;
        g_fs_rgbf32_cells_key_prefix = program->source_prefix;
        g_fs_rgbf32_cells_key_chunks = program->chunks;
    }
    if (result_bytes < count) {
        memcpy(dest + result_bytes, [result contents], count - result_bytes);
    }
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr, "LSXGPU2|consumer=palette-apply|"
            "kernel=sixel_gpu_palette_rgbf32_fs|pixels=%" SIXEL_PRI_SIZE
            "|phases=8|scan=%s|lookup=%s", SIXEL_PRINTF_SIZE(count),
            params->serpentine ? "serpentine" : "raster",
            program == NULL ? "none" : program->logical_name);
        if (cell) {
            fprintf(stderr, "|rebuild=%d|upload_bytes=%" SIXEL_PRI_SIZE,
                rebuild, SIXEL_PRINTF_SIZE(bytes - borrowed_bytes));
        }
        fputc('\n', stderr);
    }
    status = SIXEL_OK;

end:
    [builder release];
    [pipeline release];
    [workspace release];
    [invalid release];
    [b release];
    [a release];
    [result release];
    [direct release];
    [palette release];
    [upload release];
    [borrowed release];
    if (cell) (void)pthread_mutex_unlock(&g_fs_rgbf32_cells_lock);
    return status;
}

static SIXELSTATUS
sixel_fs_rgbf32_apply_to(sixel_gpu_fs_rgbf32_request_t const *r,
    int cell, void *metal_input, int scratch, sixel_index_t *dest)
{
    sixel_fs_rgbf32_params_t params;
    size_t count, i;
    int clamp;
    float deadzone;

    if (r == NULL || dest == NULL || r->pixels == NULL || r->palette == NULL ||
            r->options == NULL || r->width <= 0 || r->height <= 0 ||
            r->ncolors <= 0 || r->ncolors > SIXEL_PALETTE_MAX ||
            (r->scan != SIXEL_SCAN_RASTER &&
                r->scan != SIXEL_SCAN_SERPENTINE) ||
            (size_t)r->width > SIZE_MAX / (4u * sizeof(float)) /
                (size_t)r->height ||
            (uint32_t)r->width > UINT32_MAX / (uint32_t)r->height) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (cell && (r->lookup_program == NULL || r->lookup_program->tile_edge))
        return SIXEL_BAD_ARGUMENT;
    if (r->lookup_program != NULL &&
            (r->lookup_program->logical_name == NULL ||
             r->lookup_program->chunks == NULL ||
             r->lookup_program->chunk_count == 0 ||
             (r->lookup_program->tile_edge == 0 &&
              (r->lookup_program->workspace_size == 0 ||
               r->lookup_program->build_entry == NULL ||
               (r->lookup_program->build_passes == NULL &&
                (r->lookup_program->build_groups == 0 ||
                 r->lookup_program->build_threads == 0)))) ||
             (r->lookup_program->tile_edge != 0 &&
              (r->lookup_program->tile_edge != 8u ||
               r->lookup_program->build_entry != NULL)))) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (r->lookup_program != NULL && r->lookup_program->build_passes != NULL &&
            (!cell || r->lookup_program->build_pass_count == 0 ||
             r->lookup_program->configuration == NULL ||
             r->lookup_program->configuration_size == 0 ||
             r->lookup_program->configuration_size > 4096u)) {
        return SIXEL_BAD_ARGUMENT;
    }
    clamp = r->options->clamp_policy;
    if (clamp < SIXEL_DITHER_CLAMP_AUTO || clamp > SIXEL_DITHER_CLAMP_NONE ||
            !(r->options->diffusion_perturb >= 0.0f &&
              r->options->diffusion_perturb <= 1.0f) ||
            !isfinite(r->options->clamp_threshold) ||
            r->options->clamp_threshold < 1.0 ||
            r->options->clamp_threshold > 16.0) {
        return SIXEL_BAD_ARGUMENT;
    }
    for (i = 0; i < (size_t)r->ncolors * 3u; ++i) {
        if (!isfinite(r->palette[i])) {
            return SIXEL_BAD_INPUT;
        }
    }
    count = (size_t)r->width * (size_t)r->height;
    params.width = (uint32_t)r->width;
    params.height = (uint32_t)r->height;
    params.colors = (uint32_t)r->ncolors;
    params.serpentine = r->scan == SIXEL_SCAN_SERPENTINE;
    params.tiles_x = (params.width + 63u) / 64u;
    params.clamp_policy = (uint32_t)clamp;
    params.margin = (float)(r->options->clamp_threshold - 1.0);
    deadzone = (float)(r->options->diffusion_deadzone / 255.0);
    params.deadzone_squared = deadzone * deadzone;
    params.original_count = 0;
    params.exact_limit = 0;
    params.capture_query = 0;
    params.perturb = r->options->diffusion_perturb;
    params.perturb_seed = (uint32_t)r->options->diffusion_perturb_seed;
    @autoreleasepool {
        return sixel_fs_rgbf32_run(r, dest, &params, count, cell, metal_input,
                                  scratch);
    }
}

static SIXELSTATUS
sixel_fs_rgbf32_apply(sixel_gpu_fs_dither_rgbf32_interface_t *self,
    sixel_gpu_fs_rgbf32_request_t const *r, sixel_index_t *dest)
{
    (void)self;
    return sixel_fs_rgbf32_apply_to(r, 0, NULL, 0, dest);
}

static SIXELSTATUS
sixel_fs_rgbf32_apply_cells(sixel_gpu_fs_dither_rgbf32_interface_t *self,
    sixel_gpu_fs_rgbf32_request_t const *r, void *metal_input, int scratch,
    sixel_index_t *dest)
{
    (void)self;
    return sixel_fs_rgbf32_apply_to(r, 1, metal_input, scratch, dest);
}

static void
sixel_fs_rgbf32_ref(sixel_gpu_fs_dither_rgbf32_interface_t *self)
{
    (void)self;
}

/* The Metal device context owns its completed table and scratch storage. */
static sixel_gpu_fs_dither_rgbf32_vtbl_t const sixel_fs_rgbf32_vtbl = {
    sixel_fs_rgbf32_ref,
    sixel_fs_rgbf32_ref,
    sixel_fs_rgbf32_apply,
    sixel_fs_rgbf32_apply_cells
};

static sixel_gpu_fs_dither_rgbf32_interface_t sixel_fs_rgbf32_singleton = {
    &sixel_fs_rgbf32_vtbl
};

SIXELSTATUS
sixel_dither_policy_fs_metal_float32_new(sixel_allocator_t *allocator,
                                        void **result)
{
    if (allocator == NULL || result == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *result = &sixel_fs_rgbf32_singleton;
    return SIXEL_OK;
}

#endif /* HAVE_METAL */
