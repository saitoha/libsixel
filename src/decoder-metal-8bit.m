/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "decoder-chunks.inc.h"
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include "decoder-device.h"
#include "decoder-prescan.h"
#include "gpu-program.h"
#include "gpu-runtime-metal.h"
#include "sixel_decode_pixels.h"
#include <sixel_metal.h>
#include <stdlib.h>

static char const *const decoder_gpu_source[] = {
#include "generated-metal/decoder-metal-8bit-shader.inc.h"
};

/* Raster decodes share process scratch. Explicit resident decoders own
 * scratch on the application's queue and publish a private buffer per frame. */
struct decoder_metal_state {
    pthread_mutex_t gate;
    int prepared;
    id<MTLComputePipelineState> parse;
    id<MTLComputePipelineState> pack;
    id<MTLComputePipelineState> measure;
    id<MTLCommandQueue> queue;
    id<MTLBuffer> body;
    id<MTLBuffer> segments;
    id<MTLBuffer> pixels;
    id<MTLBuffer> columns;
    id<MTLBuffer> flags;
    id<MTLBuffer> info;
};

struct sixel_metal_decoder {
    struct decoder_metal_state state;
    unsigned int refs;
    unsigned int frames;
};

struct sixel_metal_band_frame {
    sixel_metal_decoder_t *decoder;
    id<MTLBuffer> columns;
    int width;
    int height;
    unsigned int refs;
    unsigned char palette[SIXEL_BANDCOLUMNS_PALETTE_BYTES];
};

struct decoder_metal_resident_request {
    sixel_metal_decoder_t *decoder;
    sixel_metal_band_frame_t *frame;
};

static struct decoder_metal_state decoder_metal_default_state = {
    .gate = PTHREAD_MUTEX_INITIALIZER
};

/* Only the explicit resident decode flag consults this call-scoped target. */
static __thread struct decoder_metal_resident_request
    *decoder_metal_resident_scope;

#define DECODER_METAL_FRAMES 3u

static int
decoder_gpu_prepare(struct decoder_metal_state *state)
{
    sixel_gpu_device_interface_t *device;
    id<MTLDevice> native;
    id<MTLLibrary> library;
    id<MTLFunction> parse;
    id<MTLFunction> pack;
    id<MTLFunction> measure;
    NSMutableString *source;
    size_t chunk;

    if (state->prepared != 0)
        return state->prepared > 0;
    state->prepared = -1;
    if (state->queue == nil) {
        if (sixel_gpu_device_acquire(&device) != SIXEL_OK)
            return 0;
        native = sixel_gpu_metal_device(device);
        state->queue = [native newCommandQueue];
    }
    native = [state->queue device];
    if (native == nil)
        return 0;
    @autoreleasepool {
        source = [NSMutableString string];
        for (chunk = 0; chunk < sizeof(decoder_gpu_source) /
                sizeof(decoder_gpu_source[0]); ++chunk) {
            [source appendString:[NSString stringWithUTF8String:
                decoder_gpu_source[chunk]]];
        }
        library = [native newLibraryWithSource:source options:nil error:NULL];
        parse = [library newFunctionWithName:@"decoder_gpu_parse"];
        pack = [library newFunctionWithName:@"decoder_gpu_pack"];
        measure = [library newFunctionWithName:@"decoder_gpu_measure"];
        if (parse != nil && pack != nil && measure != nil) {
            state->measure =
                [native newComputePipelineStateWithFunction:measure error:NULL];
            state->parse =
                [native newComputePipelineStateWithFunction:parse error:NULL];
            state->pack =
                [native newComputePipelineStateWithFunction:pack error:NULL];
        }
        [parse release];
        [pack release];
        [measure release];
        [library release];
    }
    state->flags = [native newBufferWithLength:sizeof(uint32_t)
        options:MTLResourceStorageModeShared];
    if (state->parse == nil || state->pack == nil ||
            state->measure == nil ||
            state->queue == nil || state->flags == nil)
        return 0;
    state->prepared = 1;
    return 1;
}

/* Keep one device buffer of at least LENGTH bytes. */
static int
decoder_gpu_reserve(id<MTLDevice> native, id<MTLBuffer> *buffer,
                    NSUInteger length, MTLResourceOptions options)
{
    if (*buffer != nil && [*buffer length] >= length)
        return 1;
    if (@available(macOS 10.14, *)) {
        if (length > [native maxBufferLength])
            return 0;
    }
    [*buffer release];
    *buffer = [native newBufferWithLength:length options:options];
    return *buffer != nil;
}

static SIXELSTATUS
decoder_metal_parse_columns(unsigned char const *input,
              size_t length, size_t body, int width, int height,
              int initial_color, int trust_raster_size, uint64_t *columns,
              int *alpha_opaque, int *painted_outside_raster,
              sixel_decode_prescan_t const *plan,
              sixel_timeline_logger_t *logger,
              struct decoder_metal_resident_request *resident)
{
    struct decoder_metal_state *state;
    sixel_metal_band_frame_t *frame;
    id<MTLDevice> device;
    id<MTLBuffer> target;
    decoder_gpu_params_t params;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> compute;
    NSUInteger simd;
    size_t span;
    size_t words;
    uint32_t capacity;
    uint32_t count;
    uint32_t end;
    uint32_t reached;
    uint32_t flags;
    int prescanned;
    SIXELSTATUS status;

    if (input == NULL || (columns == NULL && resident == NULL) ||
            alpha_opaque == NULL ||
            painted_outside_raster == NULL || body >= length ||
            length - body > UINT32_MAX / 2u || width <= 0 || height <= 0 ||
            initial_color < 0 || initial_color >= 256)
        return SIXEL_FALSE;
    span = length - body;
    params.bands = ((uint32_t)height + 5u) / 6u;
    if ((size_t)width > SIZE_MAX / 24u / params.bands ||
            (uint32_t)width > UINT32_MAX / 6u / params.bands)
        return SIXEL_FALSE;
    words = (size_t)width * params.bands;
    frame = NULL;
    state = resident == NULL ? &decoder_metal_default_state
                             : &resident->decoder->state;
    if (pthread_mutex_trylock(&state->gate) != 0)
        return SIXEL_FALSE;
    status = SIXEL_FALSE;
    if (!decoder_gpu_prepare(state))
        goto end;
    device = [state->queue device];
    @autoreleasepool {
        /* Chunk cuts are at least a block apart; a body dense with
         * delimiters overflows the capacity and takes the CPU parser. */
        capacity = (uint32_t)(span / 32u) + 1024u;
        if (capacity > DECODER_GPU_MAX_SEGMENTS)
            capacity = DECODER_GPU_MAX_SEGMENTS;
        if (!decoder_gpu_reserve(device, &state->body, span,
                    MTLResourceStorageModeShared |
                    MTLResourceCPUCacheModeWriteCombined) ||
                !decoder_gpu_reserve(device, &state->segments,
                    (NSUInteger)capacity * sizeof(decoder_gpu_segment_t),
                    MTLResourceStorageModeShared) ||
                !decoder_gpu_reserve(device, &state->pixels,
                    (NSUInteger)words * 6u * sizeof(uint32_t),
                    MTLResourceStorageModePrivate))
            goto end;
        if (resident != NULL) {
            /* Limit the frames that can pin private device memory. */
            if (resident->frame != NULL ||
                    resident->decoder->frames >= DECODER_METAL_FRAMES)
                goto end;
            frame = calloc(1u, sizeof(*frame));
            if (frame == NULL)
                goto end;
            if (!decoder_gpu_reserve(device, &frame->columns,
                    words * sizeof(uint64_t), MTLResourceStorageModePrivate))
                goto end;
            target = frame->columns;
        } else {
            if (!decoder_gpu_reserve(device, &state->columns,
                    words * sizeof(uint64_t), MTLResourceStorageModeShared))
                goto end;
            target = state->columns;
        }
        count = 0u;
        if (plan != NULL && body <= length - 2u) {
            count = decoder_gpu_rebase(plan, input, length, body,
                (decoder_gpu_segment_t *)[state->segments contents],
                capacity, &end, &reached);
        }
        prescanned = count != 0u;
        if (!prescanned) {
            count = decoder_gpu_split(input + body, (uint32_t)span,
                (decoder_gpu_segment_t *)[state->segments contents],
                capacity, &end, &reached);
        }
        if (count == 0u ||
                !decoder_gpu_reserve(device, &state->info,
                    (NSUInteger)count * 2u * sizeof(uint32_t),
                    MTLResourceStorageModePrivate))
            goto end;
        memcpy([state->body contents], input + body, end);
        *(uint32_t *)[state->flags contents] = 0u;
        params.segments = count;
        params.width = (uint32_t)width;
        params.height = (uint32_t)height;
        params.initial_color = (uint32_t)initial_color;

        command = [state->queue commandBuffer];
        blit = [command blitCommandEncoder];
        if (blit == nil)
            goto end;
        [blit fillBuffer:state->pixels
                   range:NSMakeRange(0, words * 6u * sizeof(uint32_t))
                   value:0];
        [blit endEncoding];
        compute = [command computeCommandEncoder];
        if (compute == nil)
            goto end;
        simd = [state->measure threadExecutionWidth];
        [compute setComputePipelineState:state->measure];
        [compute setBuffer:state->body offset:0 atIndex:0];
        [compute setBuffer:state->segments offset:0 atIndex:1];
        [compute setBuffer:state->info offset:0 atIndex:2];
        [compute setBytes:&params length:sizeof(params) atIndex:3];
        [compute dispatchThreads:MTLSizeMake(count, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(simd * 2u, 1, 1)];
        simd = [state->parse threadExecutionWidth];
        [compute setComputePipelineState:state->parse];
        [compute setBuffer:state->body offset:0 atIndex:0];
        [compute setBuffer:state->segments offset:0 atIndex:1];
        [compute setBuffer:state->pixels offset:0 atIndex:2];
        [compute setBytes:&params length:sizeof(params) atIndex:3];
        [compute setBuffer:state->flags offset:0 atIndex:4];
        [compute setBuffer:state->info offset:0 atIndex:5];
        [compute dispatchThreads:MTLSizeMake(count, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(simd * 2u, 1, 1)];
        simd = [state->pack threadExecutionWidth];
        [compute setComputePipelineState:state->pack];
        [compute setBuffer:state->pixels offset:0 atIndex:0];
        [compute setBuffer:target offset:0 atIndex:1];
        [compute setBytes:&params length:sizeof(params) atIndex:2];
        [compute setBuffer:state->flags offset:0 atIndex:3];
        [compute dispatchThreads:MTLSizeMake(words, 1, 1)
            threadsPerThreadgroup:MTLSizeMake(simd * 8u, 1, 1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto end;
        flags = *(uint32_t const *)[state->flags contents];
        if ((flags & DECODER_GPU_NEEDS_CPU) != 0u ||
                ((flags & DECODER_GPU_OUTSIDE) != 0u && !trust_raster_size))
            goto end;
        if (frame != NULL) {
            frame->decoder = resident->decoder;
            frame->width = width;
            frame->height = height;
            frame->refs = 1u;
            resident->decoder->refs++;
            resident->decoder->frames++;
            resident->frame = frame;
            frame = NULL;
        } else {
            memcpy(columns, [target contents], words * sizeof(uint64_t));
        }
        *painted_outside_raster = (flags & DECODER_GPU_OUTSIDE) != 0u;
        /* Like the gather, bands the body never reached leave it unknown. */
        *alpha_opaque = reached < params.bands ? (-1)
            : (flags & DECODER_GPU_TRANSPARENT) == 0u;
        if (logger != NULL) {
            sixel_timeline_logger_logf(logger, "decoder", "metal",
                prescanned ? "complete_prescan" : "complete", 0);
        }
        status = SIXEL_OK;
    }
end:
    if (frame != NULL) {
        [frame->columns release];
        free(frame);
    }
    pthread_mutex_unlock(&state->gate);
    return status;
}

SIXELSTATUS
sixel_decoder_gpu_parse_columns(unsigned char const *input,
    size_t length, size_t body, int width, int height, int initial_color,
    int trust_raster_size, uint64_t *columns, int *alpha_opaque,
    int *painted_outside_raster, sixel_decode_prescan_t const *plan,
    sixel_timeline_logger_t *logger)
{
    return decoder_metal_parse_columns(input, length, body, width, height,
        initial_color, trust_raster_size, columns, alpha_opaque,
        painted_outside_raster, plan, logger, NULL);
}

SIXELSTATUS
sixel_decoder_gpu_parse_resident(unsigned char const *input,
    size_t length, size_t body, int width, int height, int initial_color,
    int trust_raster_size, int *alpha_opaque, int *painted_outside_raster,
    sixel_decode_prescan_t const *plan, sixel_timeline_logger_t *logger)
{
    if (decoder_metal_resident_scope == NULL ||
            decoder_metal_resident_scope->decoder == NULL)
        return SIXEL_FALSE;
    return decoder_metal_parse_columns(input, length, body, width, height,
        initial_color, trust_raster_size, NULL, alpha_opaque,
        painted_outside_raster, plan, logger, decoder_metal_resident_scope);
}

SIXELAPI SIXELSTATUS
sixel_metal_decoder_create(void *native_queue,
                           sixel_metal_decoder_t **out)
{
    sixel_metal_decoder_t *decoder;
    id<MTLCommandQueue> queue;

    if (out == NULL)
        return SIXEL_BAD_ARGUMENT;
    *out = NULL;
    queue = (id<MTLCommandQueue>)native_queue;
    if (queue == nil || [queue device] == nil)
        return SIXEL_BAD_ARGUMENT;
#if !SIXEL_ENABLE_THREADS
    return SIXEL_FEATURE_ERROR;
#endif
    decoder = calloc(1u, sizeof(*decoder));
    if (decoder == NULL)
        return SIXEL_BAD_ALLOCATION;
    if (pthread_mutex_init(&decoder->state.gate, NULL) != 0) {
        free(decoder);
        return SIXEL_RUNTIME_ERROR;
    }
    decoder->refs = 1u;
    decoder->state.queue = [queue retain];
    *out = decoder;
    return SIXEL_OK;
}

SIXELAPI void
sixel_metal_decoder_ref(sixel_metal_decoder_t *decoder)
{
    pthread_mutex_lock(&decoder->state.gate);
    decoder->refs++;
    pthread_mutex_unlock(&decoder->state.gate);
}

SIXELAPI void
sixel_metal_decoder_unref(sixel_metal_decoder_t *decoder)
{
    struct decoder_metal_state *state;
    unsigned int refs;

    if (decoder == NULL)
        return;
    state = &decoder->state;
    pthread_mutex_lock(&state->gate);
    refs = --decoder->refs;
    pthread_mutex_unlock(&state->gate);
    if (refs != 0u)
        return;
    [state->parse release];
    [state->pack release];
    [state->measure release];
    [state->body release];
    [state->segments release];
    [state->pixels release];
    [state->columns release];
    [state->flags release];
    [state->info release];
    [state->queue release];
    pthread_mutex_destroy(&state->gate);
    free(decoder);
}

SIXELAPI SIXELSTATUS
sixel_metal_decoder_decode(sixel_metal_decoder_t *decoder,
                            sixel_metal_decode_request_t const *request,
                            sixel_decode_result_t *result,
                            sixel_metal_band_frame_t **frame)
{
    struct decoder_metal_resident_request work;
    sixel_decode_options_t options;
    sixel_allocator_t *allocator;
    SIXELSTATUS status;

    if (frame == NULL)
        return SIXEL_BAD_ARGUMENT;
    *frame = NULL;
    if (request == NULL || result == NULL)
        return SIXEL_BAD_ARGUMENT;
    memset(&options, 0, sizeof(options));
    if (request->options != NULL)
        options = *request->options;
    if (decoder_metal_resident_scope != NULL)
        return SIXEL_BAD_ARGUMENT;
    options.preferred_pixelformat = SIXEL_PIXELFORMAT_BANDCOLUMNS;
    options.flags &= ~(SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL |
                       SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL |
                       SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL);
    if (decoder != NULL) {
        options.flags |= SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL |
                         SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL |
                         SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL;
    }
    allocator = request->allocator;
    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (SIXEL_FAILED(status))
            return status;
    } else {
        sixel_allocator_ref(allocator);
    }
    work.decoder = decoder;
    work.frame = NULL;
    decoder_metal_resident_scope = &work;
    status = sixel_decode_pixels_mapped_prescan(request->data, request->size,
        &options, request->transform, request->prescan, result, allocator);
    decoder_metal_resident_scope = NULL;
    if (work.frame != NULL) {
        if (status == SIXEL_OK && result->pixels != NULL &&
                result->pixelformat == SIXEL_PIXELFORMAT_BANDCOLUMNS &&
                result->width == work.frame->width &&
                result->height == work.frame->height) {
            memcpy(work.frame->palette, result->pixels,
                   sizeof(work.frame->palette));
            sixel_allocator_free(allocator, result->pixels);
            result->pixels = NULL;
            *frame = work.frame;
        } else {
            sixel_metal_band_frame_unref(work.frame);
            if (status == SIXEL_OK) {
                if (result->pixels != NULL)
                    sixel_allocator_free(allocator, result->pixels);
                options.flags &= ~(SIXEL_DECODE_PIXELS_OPTION_GPU_INTERNAL |
                    SIXEL_DECODE_PIXELS_OPTION_GPU_FORCE_INTERNAL |
                    SIXEL_DECODE_PIXELS_OPTION_GPU_RESIDENT_INTERNAL);
                status = sixel_decode_pixels_mapped_prescan(request->data,
                    request->size, &options, request->transform,
                    request->prescan, result, allocator);
            }
        }
    }
    sixel_allocator_unref(allocator);
    return status;
}

SIXELAPI void
sixel_metal_band_frame_view(sixel_metal_band_frame_t const *frame,
                            sixel_metal_band_view_t *view)
{
    view->device = (void *)[frame->columns device];
    view->columns = (void *)frame->columns;
    view->columns_bytes = [frame->columns length];
    view->palette_rgba = frame->palette;
}

SIXELAPI void
sixel_metal_band_frame_ref(sixel_metal_band_frame_t *frame)
{
    struct decoder_metal_state *state;

    state = &frame->decoder->state;
    pthread_mutex_lock(&state->gate);
    frame->refs++;
    pthread_mutex_unlock(&state->gate);
}

SIXELAPI void
sixel_metal_band_frame_unref(sixel_metal_band_frame_t *frame)
{
    sixel_metal_decoder_t *decoder;
    unsigned int refs;

    if (frame == NULL)
        return;
    decoder = frame->decoder;
    pthread_mutex_lock(&decoder->state.gate);
    refs = --frame->refs;
    if (refs == 0u)
        decoder->frames--;
    pthread_mutex_unlock(&decoder->state.gate);
    if (refs == 0u) {
        [frame->columns release];
        free(frame);
        sixel_metal_decoder_unref(decoder);
    }
}
#endif
