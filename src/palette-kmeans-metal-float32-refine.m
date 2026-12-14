/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "palette-kmeans-refine.h"
#include "palette-kmeans-metal-float32-refine.h"
#include "allocator.h"
#include "sixel_atomic.h"
#include "filter-binning.h"
#include "filter-factory.h"
#include "filter-sample.h"
#include "compat_stub.h"
#include "palette-kmeans-metal-float32.h"
#include "loader-common.h"
#include "options.h"
#include "timer.h"
#include "gpu-runtime-metal.h"
#include "encoder-body-metal-8bit.h"
#include "lookup-policy-6bit-metal-8bit-resident.h"
#include "palette-common-cover.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "pixelformat.h"

/* Only immutable pipelines and a thread-safe command queue are shared. Each
 * palette attempt owns all buffers, including its convergence state. */
static pthread_mutex_t sixel_km_metal_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> sixel_km_metal_device = nil;
static id<MTLCommandQueue> sixel_km_metal_queue = nil;
static id<MTLComputePipelineState> sixel_km_metal_pipelines[4];
static int sixel_km_metal_initialized = 0;
static SIXELSTATUS sixel_km_metal_status = SIXEL_FALSE;

/* An integer atomic failure flag detects collapsed nonzero distances and
 * residuals without racing assignment threads. Rejection is request-wide;
 * no partial result is published and AUTO retries the unchanged CPU seeds.
 * Separate literals stay below C99's 4095-byte translation limit. The first
 * pass uses a full center scan. A cooperative 512-point tile then builds
 * ordered membership lists in 14 KiB of threadgroup storage: every weighted
 * point is added once, in exactly the original ascending index order. This
 * avoids the per-center full tile scan without introducing FP32 atomics or
 * reordering sums. The second sum pass retains tile order.
 * Each tile stores its maximum and a maximum for each 32-point block.
 * Consuming a donor changes one residual. Refresh that block and scan
 * the block maxima in ascending order to retain the lowest index on
 * ties, including when every residual is zero.
 * All iterations are submitted together: no CPU readback occurs between
 * assignment, reduction, empty-cluster repair and convergence decisions. */
/* Accel: KMEANS-LLOYD metal metal-fp32 */
static char const *const sixel_km_metal_source[] = {
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "struct Params { uint points, centers, groups, min_iterations;\n"
    " uint round_centers; float threshold; };\n"
    "struct State { uint done, iterations; atomic_uint failed; float delta;\n"
    " uint repairs; };\n"
    "kernel void km_assign(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const float *weights [[buffer(1)]],\n"
    " device const packed_float3 *centers [[buffer(2)]],\n"
    " device uint *membership [[buffer(3)]],\n"
    " device float *distances [[buffer(4)]],\n"
    " device State &s [[buffer(7)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint gid [[thread_position_in_grid]]) {\n"
    " if (s.done || gid >= p.points) return;\n"
    " float weight = weights[gid];\n"
    " if (weight <= 0) { membership[gid] = 0; distances[gid] = 0; return; }\n"
    " float3 point = float3(points[gid]);\n"
    " uint owner = s.iterations == 0 ? 0 : membership[gid];\n"
    " float3 d = point - float3(centers[owner]);\n"
    " float best = d.x*d.x + d.y*d.y + d.z*d.z;\n"
    " if (best == 0 && any(d != 0))\n"
    "  atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    " for (uint c = 0; c < p.centers; ++c) {\n"
    "  d = point - float3(centers[c]);\n"
    "  float distance = d.x*d.x + d.y*d.y + d.z*d.z;\n"
    "  if (distance == 0 && any(d != 0))\n"
    "   atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    "  if (distance < best) { best = distance; owner = c; }\n"
    " }\n"
    " float residual = best * weight;\n"
    " if (!isfinite(residual) || (residual == 0 && best > 0))\n"
    "  atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    " membership[gid] = owner; distances[gid] = residual;\n"
    "}\n",
    "kernel void km_partial(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const float *weights [[buffer(1)]],\n"
    " device const uint *membership [[buffer(3)]],\n"
    " device const float *distances [[buffer(4)]],\n"
    " device float4 *partials [[buffer(5)]],\n"
    " device const State &s [[buffer(7)]],\n"
    " device uint *maxima [[buffer(8)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint group [[threadgroup_position_in_grid]],\n"
    " uint lane [[thread_index_in_threadgroup]],\n"
    " uint lanes [[threads_per_threadgroup]]) {\n"
    " threadgroup float4 moments[512];\n"
    " threadgroup uint heads[1024], links[512];\n"
    " uint begin, count, i, c, owner, selected;\n"
    " float weight, farthest;\n"
    " float4 sum;\n"
    " if (s.done) return;\n"
    " begin = group * 512u; count = min(512u, p.points - begin);\n"
    " for (c = lane; c < p.centers; c += lanes) heads[c] = 512u;\n"
    " for (i = lane; i < count; i += lanes) {\n"
    "  weight = weights[begin+i];\n"
    "  moments[i] = float4(float3(points[begin+i]) * weight, weight);\n"
    "  links[i] = membership[begin+i];\n"
    " }\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " if (lane == 0) {\n"
    "  farthest = -1; selected = begin;\n"
    "  // Prepend in reverse order to preserve ascending sample summation.\n"
    "  for (i = count; i > 0;) {\n"
    "   --i; owner = links[i]; links[i] = heads[owner]; heads[owner] = i;\n"
    "   // Reverse traversal uses >= so equal residuals keep the lowest "
    "index.\n"
    "   if (distances[begin+i] >= farthest) {\n"
    "    farthest = distances[begin+i]; selected = begin+i;\n"
    "   }\n"
    "  }\n"
    "  maxima[group * 17u] = selected;\n"
    " }\n"
    " for (uint block = lane; block < 16u; block += lanes) {\n"
    "  uint first = begin + block * 32u;\n"
    "  uint end = min(first + 32u, begin + count);\n"
    "  if (first >= end) continue;\n"
    "  uint pick = first;\n"
    "  float score = distances[first];\n"
    "  for (uint j = first + 1u; j < end; ++j) {\n"
    "   float candidate = distances[j];\n"
    "   if (candidate > score) { score = candidate; pick = j; }\n"
    "  }\n"
    "  maxima[group * 17u + 1u + block] = pick;\n"
    " }\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " for (c = lane; c < p.centers; c += lanes) {\n"
    "  sum = 0;\n"
    "  for (i = heads[c]; i != 512u; i = links[i]) {\n"
    "   if (moments[i].w > 0) sum += moments[i];\n"
    "  }\n"
    "  partials[group*p.centers+c] = sum;\n"
    " }\n"
    "}\n"
    "kernel void km_reduce(\n"
    " device const float4 *partials [[buffer(5)]],\n"
    " device float4 *sums [[buffer(6)]],\n"
    " device const State &s [[buffer(7)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint gid [[thread_position_in_grid]]) {\n"
    " if (s.done || gid >= p.centers) return;\n"
    " float4 sum = 0;\n"
    " for (uint g = 0; g < p.groups; ++g) sum += partials[g*p.centers+gid];\n"
    " sums[gid] = sum;\n"
    "}\n",
    "kernel void km_update(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const float *weights [[buffer(1)]],\n"
    " device packed_float3 *centers [[buffer(2)]],\n"
    " device uint *membership [[buffer(3)]],\n"
    " device float *distances [[buffer(4)]],\n"
    " device float4 *sums [[buffer(6)]],\n"
    " device State &s [[buffer(7)]],\n"
    " device uint *maxima [[buffer(8)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint gid [[thread_position_in_grid]]) {\n"
    " if (gid != 0 || s.done) return;\n"
    " if (atomic_load_explicit(&s.failed, memory_order_relaxed)) {\n"
    "  s.done = 1; return;\n"
    " }\n"
    " for (uint c = 0; c < p.centers; ++c) {\n"
    "  if (sums[c].w > 0) continue;\n"
    "  ++s.repairs;\n"
    "  float farthest = -1; uint selected = 0;\n"
    "  for (uint g = 0; g < p.groups; ++g) {\n"
    "   uint i = maxima[g * 17u];\n"
    "   if (distances[i] > farthest) { farthest = distances[i]; selected = i; "
    "}\n"
    "  }\n"
    "  uint old = membership[selected]; float weight = weights[selected];\n"
    "  float4 moved = float4(float3(points[selected]) * weight, weight);\n"
    "  if (sums[old].w > 0) {\n"
    "   float4 remaining = sums[old] - moved;\n"
    "   if (p.round_centers) remaining.xyz = max(remaining.xyz, float3(0));\n"
    "   remaining.w = max(remaining.w, 0.0f); sums[old] = remaining;\n"
    "  }\n"
    "  sums[c] = moved; membership[selected] = c; distances[selected] = 0;\n"
    "  uint group = selected / 512u, begin = group * 512u;\n"
    "  uint end = min(begin + 512u, p.points);\n"
    "  uint block = (selected - begin) / 32u;\n"
    "  uint first = begin + block * 32u;\n"
    "  uint last = min(first + 32u, end);\n"
    "  uint base = group * 17u;\n"
    "  farthest = -1; selected = first;\n"
    "  for (uint i = first; i < last; ++i) {\n"
    "   float candidate = distances[i];\n"
    "   if (candidate > farthest) { farthest = candidate; selected = i; }\n"
    "  }\n"
    "  maxima[base + 1u + block] = selected;\n"
    "  farthest = -1;\n"
    "  for (uint b = 0; begin + b * 32u < end; ++b) {\n"
    "   uint i = maxima[base + 1u + b];\n"
    "   float candidate = distances[i];\n"
    "   if (candidate > farthest) { farthest = candidate; selected = i; }\n"
    "  }\n"
    "  maxima[base] = selected;\n"
    " }\n"
    " float delta = 0;\n"
    " for (uint c = 0; c < p.centers; ++c) {\n"
    "  if (!all(isfinite(sums[c]))) {\n"
    "   atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    "   s.done = 1; return;\n"
    "  }\n"
    "  if (sums[c].w <= 0) continue;\n"
    "  float3 next = sums[c].xyz / sums[c].w;\n"
    "  if (p.round_centers) next = floor(clamp(next, 0.0f, 255.0f) + 0.5f);\n"
    "  float3 d = next - float3(centers[c]);\n"
    "  delta += d.x*d.x + d.y*d.y + d.z*d.z; centers[c] = "
    "packed_float3(next);\n"
    " }\n"
    " ++s.iterations; s.delta = delta;\n"
    " if (!isfinite(delta)) {\n"
    "  atomic_store_explicit(&s.failed, 1u, memory_order_relaxed); s.done = "
    "1;\n"
    " }\n"
    " else if (delta <= p.threshold && s.iterations >= p.min_iterations)\n"
    "  s.done = 1;\n"
    "}\n"};

void
sixel_kmeans_metal_append_lloyd_shader(void *source)
{
    NSMutableString *text;
    unsigned int i;

    text = (__bridge NSMutableString *)source;
    for (i = 0; i < sizeof(sixel_km_metal_source) /
                    sizeof(sixel_km_metal_source[0]); ++i)
        [text appendString:@(sixel_km_metal_source[i])];
}

static SIXELSTATUS sixel_km_metal_prepare(void)
{
    NSMutableString *source;
    NSString *chunk;
    MTLCompileOptions *options;
    NSError *error;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    char const *names[4];
    size_t index;

    if (sixel_km_metal_initialized) {
        return sixel_km_metal_status;
    }
    /* A transient initialization failure must not poison future requests.
     * The caller holds the lock; discard only unpublished partial state. */
    for (index = 0u; index < 4u; ++index) {
        [sixel_km_metal_pipelines[index] release];
        sixel_km_metal_pipelines[index] = nil;
    }
    [sixel_km_metal_queue release];
    sixel_km_metal_queue = nil;
    [sixel_km_metal_device release];
    sixel_km_metal_status = SIXEL_FALSE;
    sixel_km_metal_device = MTLCreateSystemDefaultDevice();
    if (sixel_km_metal_device == nil) {
        return SIXEL_FALSE;
    }
    sixel_km_metal_status = SIXEL_FEATURE_ERROR;
    sixel_km_metal_queue = [sixel_km_metal_device newCommandQueue];
    if (sixel_km_metal_queue == nil) {
        return sixel_km_metal_status;
    }
    source = [[NSMutableString alloc] init];
    if (source == nil) {
        return SIXEL_BAD_ALLOCATION;
    }
    for (index = 0u; index < sizeof(sixel_km_metal_source) /
                                 sizeof(sixel_km_metal_source[0]);
         ++index) {
        chunk =
            [[NSString alloc] initWithUTF8String:sixel_km_metal_source[index]];
        if (chunk == nil) {
            [source release];
            return SIXEL_BAD_ALLOCATION;
        }
        [source appendString:chunk];
        [chunk release];
    }
    options = [[MTLCompileOptions alloc] init];
    /* Keep the deployment target compatible with pre-macOS-15 SDKs. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [sixel_km_metal_device newLibraryWithSource:source
                                                  options:options
                                                    error:&error];
    [options release];
    [source release];
    if (library == nil) {
        return sixel_km_metal_status;
    }
    names[0] = "km_assign";
    names[1] = "km_partial";
    names[2] = "km_reduce";
    names[3] = "km_update";
    for (index = 0u; index < 4u; ++index) {
        function = [library
            newFunctionWithName:[NSString stringWithUTF8String:names[index]]];
        if (function == nil) {
            [library release];
            return sixel_km_metal_status;
        }
        sixel_km_metal_pipelines[index] =
            [sixel_km_metal_device newComputePipelineStateWithFunction:function
                                                                 error:&error];
        [function release];
        if (sixel_km_metal_pipelines[index] == nil) {
            [library release];
            return sixel_km_metal_status;
        }
    }
    [library release];
    sixel_km_metal_initialized = 1;
    sixel_km_metal_status = SIXEL_OK;
    return SIXEL_OK;
}

static int
sixel_kmeans_metal_is_initialized(void)
{
    int initialized;

    /* The compiler publishes all four pipelines under this lock and never
     * replaces them after success. A concurrent preparation is still cold
     * for AUTO: do not wait for it or speculatively compile for later work. */
    if (pthread_mutex_trylock(&sixel_km_metal_lock) != 0) {
        return 0;
    }
    initialized = sixel_km_metal_initialized;
    pthread_mutex_unlock(&sixel_km_metal_lock);
    return initialized;
}

static int
sixel_kmeans_metal_is_available(void)
{
    id<MTLDevice> device;
    int available;

    available = 0;
    @autoreleasepool {
        device = MTLCreateSystemDefaultDevice();
        available = device != nil;
        [device release];
    }
    return available;
}

static SIXELSTATUS
sixel_kmeans_metal_refine(sixel_kmeans_refine_request_t const *request,
                          unsigned int *iterations)
{
    SIXELSTATUS status;
    sixel_km_metal_params_t params;
    sixel_km_metal_state_t *state;
    id<MTLBuffer> buffers[SIXEL_KM_BUFFERS];
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger lengths[SIXEL_KM_BUFFERS];
    NSUInteger counts[4];
    NSUInteger threads;
    NSUInteger count;
    size_t index;
    unsigned int iteration;
    unsigned int stage;
    float *values;
    double minimum[3];
    double maximum[3];
    double value;
    double margin;
    unsigned int channel;
    /* Profiling splits dispatches only when explicitly requested. Normal
     * tracing retains the production single-command-buffer submission. */
    id<MTLCommandBuffer> commands[116 * 4];
    double encode_ms[116 * 4];
    double submit_ms[116 * 4];
    double phase_ms[9];
    double start, mark, phase_start, gpu_start, gpu_end, total_ms;
    char const *profile;
    char const *device_name;
    char const *phase_names[9] = {"prepare",  "allocate", "upload",
                                  "encode",   "submit",   "wait",
                                  "validate", "publish",  "release"};
    char const *stage_names[4] = {"assign", "partial", "reduce", "update"};
    unsigned int command_count, finished_iterations, repairs, command_index;
    int trace, split, completed, active_phase;

    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    profile = sixel_compat_getenv("SIXEL_KMEANS_GPU_PROFILE");
    split = trace && profile != NULL && strcmp(profile, "stages") == 0;
    start = trace ? sixel_timer_now() : 0.0;
    phase_start = start;
    active_phase = 0;
    command_count = finished_iterations = repairs = 0u;
    completed = 0;
    command = nil;
    memset(commands, 0, sizeof(commands));
    memset(encode_ms, 0, sizeof(encode_ms));
    memset(submit_ms, 0, sizeof(submit_ms));
    memset(phase_ms, 0, sizeof(phase_ms));
    memset(buffers, 0, sizeof(buffers));
    memset(&params, 0, sizeof(params));
    params.points = request->point_count;
    params.centers = request->center_count;
    params.groups = (params.points + 511u) / 512u;
    params.min_iterations = request->min_iterations;
    params.round_centers = request->round_centers != 0;
    params.threshold = (float)request->threshold;
    lengths[SIXEL_KM_POINTS] = (NSUInteger)params.points * 3u * sizeof(float);
    lengths[SIXEL_KM_WEIGHTS] = (NSUInteger)params.points * sizeof(float);
    lengths[SIXEL_KM_CENTERS] = (NSUInteger)params.centers * 3u * sizeof(float);
    lengths[SIXEL_KM_MEMBERSHIP] = (NSUInteger)params.points * sizeof(uint32_t);
    lengths[SIXEL_KM_DISTANCES] = lengths[SIXEL_KM_WEIGHTS];
    lengths[SIXEL_KM_PARTIALS] =
        (NSUInteger)params.groups * params.centers * 4u * sizeof(float);
    lengths[SIXEL_KM_SUMS] = (NSUInteger)params.centers * 4u * sizeof(float);
    lengths[SIXEL_KM_STATE] = sizeof(*state);
    lengths[SIXEL_KM_MAXIMA] = (NSUInteger)params.groups *
        SIXEL_KMEANS_GPU_MAXIMA_PER_TILE * sizeof(uint32_t);
    counts[0] = params.points;
    counts[1] = params.groups;
    counts[2] = params.centers;
    counts[3] = 1u;

    @autoreleasepool {
        if (request->test_failure == 1) {
            status = SIXEL_FEATURE_ERROR;
            goto cleanup;
        }
        pthread_mutex_lock(&sixel_km_metal_lock);
        status = sixel_km_metal_prepare();
        pthread_mutex_unlock(&sixel_km_metal_lock);
        if (status != SIXEL_OK) {
            goto cleanup;
        }
        if (trace) {
            phase_ms[0] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = 1;
        status = SIXEL_BAD_ALLOCATION;
        for (index = 0u; index < SIXEL_KM_BUFFERS; ++index) {
            buffers[index] = [sixel_km_metal_device
                newBufferWithLength:lengths[index]
                            options:MTLResourceStorageModeShared];
            if (buffers[index] == nil ||
                (request->test_failure == 2 && index == 3u)) {
                goto cleanup;
            }
        }
        if (trace) {
            phase_ms[1] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = 2;
        values = [buffers[SIXEL_KM_POINTS] contents];
        for (index = 0u; index < (size_t)params.points * 3u; ++index) {
            values[index] = (float)request->points[index];
        }
        values = [buffers[SIXEL_KM_WEIGHTS] contents];
        for (index = 0u; index < params.points; ++index) {
            values[index] = request->weights == NULL
                                ? 1.0f
                                : (float)request->weights[index];
        }
        values = [buffers[SIXEL_KM_CENTERS] contents];
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            values[index] = (float)request->centers[index];
        }
        state = [buffers[SIXEL_KM_STATE] contents];
        memset(state, 0, sizeof(*state));
        if (trace) {
            phase_ms[2] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = -1;
        mark = trace ? sixel_timer_now() : 0.0;
        if (!split) {
            command = [sixel_km_metal_queue commandBuffer];
            if (command == nil)
                goto cleanup;
        }
        if (trace)
            phase_ms[3] += (sixel_timer_now() - mark) * 1000.0;
        for (iteration = 0u; iteration < request->max_iterations; ++iteration) {
            for (stage = 0u; stage < 4u; ++stage) {
                command_index = iteration * 4u + stage;
                mark = trace ? sixel_timer_now() : 0.0;
                if (split) {
                    command = [sixel_km_metal_queue commandBuffer];
                    if (command == nil)
                        goto cleanup;
                }
                encoder = [command computeCommandEncoder];
                if (encoder == nil) {
                    goto cleanup;
                }
                [encoder
                    setComputePipelineState:sixel_km_metal_pipelines[stage]];
                for (index = 0u; index < SIXEL_KM_BUFFERS; ++index) {
                    [encoder setBuffer:buffers[index] offset:0 atIndex:index];
                }
                [encoder setBytes:&params
                           length:sizeof(params)
                          atIndex:SIXEL_KM_BUFFERS];
                threads = stage == 3u ? 1u : 128u;
                if (threads > [sixel_km_metal_pipelines[stage]
                                  maxTotalThreadsPerThreadgroup]) {
                    threads = [sixel_km_metal_pipelines[stage]
                        maxTotalThreadsPerThreadgroup];
                }
                /* Partial sums use one cooperative group per 512 points;
                 * the other kernels retain one thread per output item. */
                count = stage == 1u ? counts[stage]
                                    : (counts[stage] + threads - 1u) / threads;
                [encoder dispatchThreadgroups:MTLSizeMake(count, 1, 1)
                        threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
                [encoder endEncoding];
                if (trace) {
                    encode_ms[command_index] =
                        (sixel_timer_now() - mark) * 1000.0;
                    phase_ms[3] += encode_ms[command_index];
                }
                if (split) {
                    /* Queue order preserves every dependency. There is no
                     * CPU wait/readback between iterations, even here. */
                    commands[command_count++] = command;
                    mark = sixel_timer_now();
                    [command commit];
                    submit_ms[command_index] =
                        (sixel_timer_now() - mark) * 1000.0;
                    phase_ms[4] += submit_ms[command_index];
                }
            }
        }
        if (!split) {
            commands[command_count++] = command;
            mark = trace ? sixel_timer_now() : 0.0;
            [command commit];
            if (trace)
                phase_ms[4] = (sixel_timer_now() - mark) * 1000.0;
        }
        mark = trace ? sixel_timer_now() : 0.0;
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        completed = 1;
        if (trace)
            phase_ms[5] = (sixel_timer_now() - mark) * 1000.0;
        phase_start = trace ? sixel_timer_now() : 0.0;
        active_phase = 6;
        status = SIXEL_RUNTIME_ERROR;
        /* A later buffer can complete after an earlier one failed. Check
         * every submission before reading or publishing shared results. */
        for (index = 0u; index < command_count; ++index) {
            if ([commands[index] status] != MTLCommandBufferStatusCompleted)
                goto cleanup;
        }
        if (request->test_failure == 3 || state->failed ||
            state->iterations == 0u ||
            state->iterations > request->max_iterations) {
            goto cleanup;
        }
        finished_iterations = state->iterations;
        repairs = state->repairs;
        /* Means must remain in the convex coordinate envelope. Empty
         * centers may retain their seeds; byte rounding expands by 0.5.
         * This also catches unstable cancellation during donor repair. */
        for (channel = 0u; channel < 3u; ++channel) {
            minimum[channel] = maximum[channel] = request->points[channel];
        }
        for (index = 0u; index < (size_t)params.points * 3u; ++index) {
            channel = (unsigned int)(index % 3u);
            value = request->points[index];
            minimum[channel] = fmin(minimum[channel], value);
            maximum[channel] = fmax(maximum[channel], value);
        }
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            channel = (unsigned int)(index % 3u);
            value = request->centers[index];
            minimum[channel] = fmin(minimum[channel], value);
            maximum[channel] = fmax(maximum[channel], value);
        }
        values = [buffers[SIXEL_KM_CENTERS] contents];
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            channel = (unsigned int)(index % 3u);
            margin =
                fmax(maximum[channel] - minimum[channel],
                     fmax(fabs(minimum[channel]), fabs(maximum[channel]))) *
                0.0001;
            if (request->round_centers)
                margin += 0.5;
            if (!isfinite(values[index]) ||
                values[index] < minimum[channel] - margin ||
                values[index] > maximum[channel] + margin) {
                goto cleanup;
            }
        }
        if (trace) {
            phase_ms[6] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = 7;
        /* Publish atomically with respect to fallback: no caller-owned
         * state changes until every output component has been checked. */
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            request->centers[index] = (double)values[index];
        }
        if (request->membership != NULL) {
            memcpy(request->membership, [buffers[SIXEL_KM_MEMBERSHIP] contents],
                   (size_t)params.points * sizeof(unsigned int));
        }
        *iterations = state->iterations;
        status = SIXEL_OK;
    cleanup:
        if (trace && active_phase >= 0)
            phase_ms[active_phase] +=
                (sixel_timer_now() - phase_start) * 1000.0;
        /* Encoding failure after partial submission must still drain the
         * queue before freeing attempt resources or returning to fallback. */
        if (!completed && command_count > 0u) {
            mark = trace ? sixel_timer_now() : 0.0;
            [commands[command_count - 1u] waitUntilCompleted];
            sixel_gpu_statistics_record_metal(commands[command_count - 1u]);
            if (trace)
                phase_ms[5] += (sixel_timer_now() - mark) * 1000.0;
        }
        mark = trace ? sixel_timer_now() : 0.0;
        for (index = 0u; index < SIXEL_KM_BUFFERS; ++index) {
            [buffers[index] release];
        }
        if (trace) {
            phase_ms[8] = (sixel_timer_now() - mark) * 1000.0;
            total_ms = (sixel_timer_now() - start) * 1000.0;
            device_name = [[sixel_km_metal_device name] UTF8String];
            fprintf(stderr,
                    "LSXKMTIME1|mode=%s|M=%u|K=%u|limit=%u|"
                    "iterations=%u|repairs=%u|commands=%u|status=0x%04x|"
                    "wall_ms=%.6f|device=%s|\n",
                    split ? "stages" : "batch", params.points, params.centers,
                    request->max_iterations, finished_iterations, repairs,
                    command_count, (unsigned int)status, total_ms,
                    device_name != NULL ? device_name : "unavailable");
            for (index = 0u; index < 9u; ++index) {
                fprintf(stderr, "LSXKMPHASE1|phase=%s|cpu_ms=%.6f|\n",
                        phase_names[index], phase_ms[index]);
            }
            for (index = 0u; index < command_count; ++index) {
                /* GPU timestamps are valid only after completion. Zero
                 * means unavailable, not a zero-cost GPU dispatch. */
                gpu_start = [commands[index] GPUStartTime];
                gpu_end = [commands[index] GPUEndTime];
                fprintf(stderr,
                        "LSXKMSTAGE1|mode=%s|phase=%s|iteration=%u|"
                        "noop=%d|gpu_valid=%d|gpu_start_s=%.9f|gpu_end_s=%.9f|"
                        "gpu_ms=%.6f|encode_ms=%.6f|submit_ms=%.6f|\n",
                        split ? "stages" : "batch",
                        split ? stage_names[index % 4u] : "batch",
                        split ? (unsigned int)(index / 4u + 1u) : 0u,
                        split && index / 4u >= finished_iterations,
                        gpu_start > 0.0 && gpu_end >= gpu_start, gpu_start,
                        gpu_end,
                        gpu_start > 0.0 && gpu_end >= gpu_start
                            ? (gpu_end - gpu_start) * 1000.0
                            : -1.0,
                        split ? encode_ms[index] : phase_ms[3],
                        split ? submit_ms[index] : phase_ms[4]);
            }
        }
    }
    return status;
}

typedef struct kmeans_m32_refiner {
    sixel_kmeans_refiner_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
} kmeans_m32_refiner_t;

static void
kmeans_m32_ref(sixel_kmeans_refiner_interface_t *self)
{
    kmeans_m32_refiner_t *refiner;

    refiner = (kmeans_m32_refiner_t *)self;
    (void)sixel_atomic_fetch_add_u32(&refiner->ref, 1);
}

static void
kmeans_m32_unref(sixel_kmeans_refiner_interface_t *self)
{
    kmeans_m32_refiner_t *refiner;
    sixel_allocator_t *allocator;

    refiner = (kmeans_m32_refiner_t *)self;
    if (sixel_atomic_fetch_sub_u32(&refiner->ref, 1) != 1) return;
    allocator = refiner->allocator;
    sixel_allocator_free(allocator, refiner);
    sixel_allocator_unref(allocator);
}

static int
kmeans_m32_available(sixel_kmeans_refiner_interface_t *self)
{
    (void)self;
    return sixel_kmeans_metal_is_available();
}

static int
kmeans_m32_initialized(sixel_kmeans_refiner_interface_t *self)
{
    (void)self;
    return sixel_kmeans_metal_is_initialized();
}

static SIXELSTATUS
kmeans_m32_refine(sixel_kmeans_refiner_interface_t *self,
    sixel_kmeans_refine_request_t const *request, unsigned int *iterations)
{
    (void)self;
    return sixel_kmeans_metal_refine(request, iterations);
}

static sixel_kmeans_refiner_vtbl_t const kmeans_m32_vtbl = {
    kmeans_m32_ref, kmeans_m32_unref, kmeans_m32_available,
    kmeans_m32_initialized, kmeans_m32_refine
};

/* Ownership escapes through the returned component interface. */
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK) && !defined(__clang__)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_palette_kmeans_metal_float32_refine_new(sixel_allocator_t *allocator,
    void **result)
{
    kmeans_m32_refiner_t *refiner;

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    refiner = sixel_allocator_calloc(allocator, 1, sizeof(*refiner));
    if (refiner == NULL) return SIXEL_BAD_ALLOCATION;
    refiner->iface.vtbl = &kmeans_m32_vtbl;
    refiner->ref = 1;
    refiner->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &refiner->iface;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK) && !defined(__clang__)
# pragma GCC diagnostic pop
#endif
#endif /* HAVE_METAL */
