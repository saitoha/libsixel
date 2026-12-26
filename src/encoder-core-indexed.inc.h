/* SPDX-License-Identifier: MIT */
/* Included by encoder-core-encode.c to share its band algorithms. This
 * component owns index consumption and ordered byte production; its scratch
 * uses no SIXEL writer, terminal framing, lookup or retained-plane state. */

typedef struct sixel_indexed_core {
    sixel_encoder_core_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
    sixel_indexed_frame_t *image;
    sixel_output_t *body;
    sixel_encoder_core_options_t options;
    sixel_encode_work_t work;
    int rows;
    int band;
    int palette_sent;
    int force_ormode;
    double (*test_clock)(void *);
    void *test_clock_context;
    SIXELSTATUS status;
    /* GPU band composition: requested per frame by the session, created on
     * first use, and disabled for this core after the device fails once. */
    int gpu_body;  /* SIXEL_GPU_POLICY_*; OFF keeps the CPU. */
    size_t gpu_body_threshold;  /* Minimum frame pixels; 0 admits all. */
    int gpu_unavailable;
    sixel_body_gpu_t *gpu;
    sixel_body_gpu_result_t gpu_result;
    uint32_t gpu_registers[SIXEL_PALETTE_MAX];
#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
    /* The planner's placement of this frame's body, made at prepare
     * before palette application can keep its indexes on the device. */
    sixel_planner_placement_t webgpu_placement;
    sixel_planner_work_t webgpu_work;
#endif
#if SIXEL_ENABLE_THREADS
    sixel_parallel_context_t parallel;
    int parallel_active;
    int parallel_cached;
    int worker_capacity;
#endif
} sixel_indexed_core_t;

static void
sixel_indexed_core_ref(sixel_encoder_core_t *self)
{
    sixel_indexed_core_t *core;

    core = (sixel_indexed_core_t *)self;
    if (core != NULL) {
        (void)sixel_atomic_fetch_add_u32(&core->ref, 1);
    }
}

static SIXELSTATUS
sixel_indexed_core_release(sixel_indexed_core_t *core, int aborting)
{
    SIXELSTATUS status;
#if SIXEL_ENABLE_THREADS
    SIXELSTATUS wait_status;
#endif

    status = core->status;
#if SIXEL_ENABLE_THREADS
    /* A frame that did not complete returns the planner's band history to
     * single-band jobs, whatever its jobs timed; a sink failure is known
     * only after the jobs that reported their times. */
    if (aborting || SIXEL_FAILED(status))
        sixel_planner_feedback_report_bands(0.0, 0);
    if (core->parallel_active) {
        wait_status = sixel_parallel_context_wait(&core->parallel, aborting);
        if (status == SIXEL_OK) status = wait_status;
        sixel_parallel_context_cleanup(&core->parallel);
        core->parallel_active = 0;
        /* Cleanup discards the pool; it cannot also remain a warm cache. */
        core->parallel_cached = 0;
    }
    if (core->parallel_cached && aborting) {
        sixel_parallel_context_cleanup(&core->parallel);
        core->parallel_cached = 0;
    }
    if (core->parallel_cached) {
        sixel_parallel_context_park(&core->parallel);
    }
#else
    (void)aborting;
#endif
    if (core->body != NULL) {
        sixel_encode_nodes_release(core->body, core->allocator);
        core->body->transparent_mask = NULL;
        core->body->wire_colors = NULL;
        memset(&core->body->body_sink, 0, sizeof(core->body->body_sink));
    }
    sixel_encode_work_cleanup(&core->work, core->allocator);
    if (core->image != NULL) {
        sixel_indexed_frame_release_user(core->image);
        sixel_indexed_frame_unref(core->image);
        core->image = NULL;
    }
    return status;
}

static void
sixel_indexed_core_unref(sixel_encoder_core_t *self)
{
    sixel_indexed_core_t *core;
    sixel_allocator_t *allocator;

    core = (sixel_indexed_core_t *)self;
    if (core == NULL || sixel_atomic_fetch_sub_u32(&core->ref, 1) != 1) {
        return;
    }
    allocator = core->allocator;
    (void)sixel_indexed_core_release(core, 1);
    sixel_body_gpu_destroy(core->gpu);
    sixel_output_storage_unref(core->body);
    sixel_allocator_free(allocator, core);
    sixel_allocator_unref(allocator);
}

#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
/* Only consider a complete, full-origin raster. Size mode's first sweep
 * can underpaint, so it must retain its own emission path. */
static int
sixel_indexed_core_webgpu_eligible(sixel_indexed_core_t const *core,
    sixel_indexed_frame_description_t const *desc, int ncolors)
{
    return core->gpu_body && !core->options.ormode &&
        core->options.encode_policy != SIXEL_ENCODEPOLICY_SIZE &&
        desc->encoded_x == 0 && desc->encoded_y == 0 &&
        desc->encoded_width == desc->width &&
        desc->encoded_height == desc->height &&
        desc->width <= 2048 && desc->height <= 2160 &&
        (size_t)desc->width * desc->height >= core->gpu_body_threshold &&
        ncolors >= 1 && ncolors <= 256;
}
#endif

static SIXELSTATUS
sixel_indexed_core_prepare(sixel_encoder_core_t *self,
    sixel_encoder_core_prepare_request_t const *request)
{
    sixel_indexed_core_t *core;
    sixel_indexed_frame_description_t const *desc;
    sixel_wire_palette_view_t palette;
    size_t i;
    SIXELSTATUS status;

    if (self == NULL || request == NULL || request->image == NULL ||
            request->sink.write == NULL || request->threads < 1 ||
            request->queue_bands < 1 || request->worker_capacity < 0 ||
            (request->worker_capacity != 0 &&
             request->worker_capacity < request->threads) ||
            request->options.encode_policy < SIXEL_ENCODEPOLICY_AUTO ||
            request->options.encode_policy > SIXEL_ENCODEPOLICY_SIZE) {
        return SIXEL_BAD_ARGUMENT;
    }
    core = (sixel_indexed_core_t *)self;
    if (core->image != NULL) {
        return SIXEL_LOGIC_ERROR;
    }
    if (sixel_indexed_frame_get_state(request->image) == SIXEL_INDEXED_FAILED) {
        return SIXEL_BAD_ARGUMENT;
    }
    desc = &request->image->description;
    status = sixel_wire_palette_get_view(desc->palette, &palette);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (request->options.ormode || core->force_ormode) {
        /* OR bitplanes designate register bits, so arbitrary register
         * remapping and retained holes cannot be represented by this mode. */
        if (desc->transparent_background || desc->keycolor >= 0) {
            return SIXEL_BAD_ARGUMENT;
        }
        for (i = 0; i < palette.count; ++i) {
            if (palette.colors[i].definition.register_index != i) {
                return SIXEL_BAD_ARGUMENT;
            }
        }
    }
    core->options = request->options;
    core->options.ormode |= core->force_ormode;
    core->rows = 0;
    core->band = 0;
    core->palette_sent = 0;
    core->status = SIXEL_OK;
    core->body->body_status = SIXEL_OK;
    core->body->body_sink = request->sink;
    core->body->pos = 0;
    core->body->save_count = 0;
    core->body->save_pixel = 0;
    core->body->active_palette = -1;
    core->body->has_gri_arg_limit = !!request->options.has_gri_arg_limit;
    core->body->encode_policy = request->options.encode_policy;
    core->body->ormode = core->options.ormode;
    core->body->emit_keyed_palette = desc->keycolor_reserved;
    core->body->transparent_offset_left = desc->encoded_x;
    core->body->transparent_offset_top = desc->encoded_y;
    core->body->encoded_width = desc->encoded_width;
    core->body->encoded_height = desc->encoded_height;
    core->body->transparent_mask = request->image->skip;
    core->body->wire_colors = palette.colors;
    core->image = request->image;
    sixel_indexed_frame_ref(core->image);
    sixel_indexed_frame_acquire_user(core->image);
#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
    /* Palette application runs after prepare. If the body may bind its
     * indexes on the device, let it skip the host readback. */
    core->webgpu_placement = SIXEL_PLANNER_PLACE_CPU;
    if (sixel_indexed_core_webgpu_eligible(core, desc, (int)palette.count)) {
        core->webgpu_work.width = desc->width;
        core->webgpu_work.height = desc->height;
        core->webgpu_work.ncolors = (int)palette.count;
        core->webgpu_placement = sixel_planner_feedback_place(
            SIXEL_PLANNER_STAGE_WEBGPU_BODY, core->gpu_body,
            &core->webgpu_work);
        sixel_indexed_frame_request_device_indexes(core->image);
    }
#endif
    status = SIXEL_OK;
#if SIXEL_ENABLE_THREADS
    core->worker_capacity = request->worker_capacity != 0
        ? request->worker_capacity : request->threads;
    if (core->parallel_cached &&
            (request->threads <= 1 || desc->encoded_height <= 6)) {
        sixel_parallel_context_cleanup(&core->parallel);
        core->parallel_cached = 0;
    }
    if (!core->parallel_cached) {
        sixel_parallel_context_init(&core->parallel);
    }
    core->parallel_cached = 0;
    core->parallel.reuse_pool = 1;
    if (request->threads > 1 && desc->encoded_height > 6) {
        status = sixel_parallel_context_begin(&core->parallel,
            core->image->indexes, desc->width, desc->height,
            (int)palette.count, desc->keycolor, NULL, core->body,
            core->allocator, request->threads, core->worker_capacity,
            request->queue_bands, 0, request->logger);
        if (SIXEL_FAILED(status)) {
            sixel_parallel_context_cleanup(&core->parallel);
        } else {
            core->parallel.gpu_result = NULL;
            core->parallel.clock = core->test_clock;
            core->parallel.clock_context = core->test_clock_context;
            core->parallel.adaptive_bands = 1;
            /* The planner owns the band history across frames and cores;
             * this frame keeps the quantum it gives now. */
            core->parallel.schedule.quantum =
                sixel_planner_feedback_band_quantum();
            core->parallel.batch_queue = sixel_band_schedule_span(
                &core->parallel.schedule, core->parallel.band_count,
                core->parallel.band_count, core->parallel.worker_capacity,
                core->parallel.queue_capacity) > 1;
            core->parallel_active = 1;
        }
    } else
#endif
    if (!core->options.ormode) {
        status = sixel_encode_work_allocate(&core->work,
            desc->encoded_width, (int)palette.count, core->allocator);
    }
    if (SIXEL_FAILED(status)) {
        core->status = status;
        (void)sixel_indexed_core_release(core, 1);
    }
    return status;
}

static SIXELSTATUS
sixel_indexed_core_palette(sixel_indexed_core_t *core)
{
    sixel_wire_palette_view_t palette;
    sixel_wire_color_definition_t const *color;
    char bytes[80];
    size_t i;
    int length;
    SIXELSTATUS status;

    if (core->palette_sent) {
        return SIXEL_OK;
    }
    core->palette_sent = 1;
    if (!core->options.emit_palette) {
        return SIXEL_OK;
    }
    status = sixel_wire_palette_get_view(
        core->image->description.palette, &palette);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    for (i = 0; i < palette.count; ++i) {
        if ((int)i == core->image->description.keycolor) {
            continue;
        }
        color = &palette.colors[i].definition;
        length = snprintf(bytes, sizeof(bytes), "#%u;%d;%d;%d;%d",
            color->register_index, color->type, color->fields[0],
            color->fields[1], color->fields[2]);
        if (length < 0 || (size_t)length >= sizeof(bytes)) {
            return SIXEL_LOGIC_ERROR;
        }
        status = sixel_output_write_bytes(core->body, bytes, length);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }
    return SIXEL_OK;
}

#if SIXEL_ENABLE_THREADS
/* Compose every band on the GPU when the whole frame is published before
 * its first band is submitted. Any failure leaves the CPU compose in place;
 * a missing device or failed run stops further attempts on this core. */
static void
sixel_indexed_core_compose_gpu(sixel_indexed_core_t *core, int ncolors)
{
    sixel_indexed_frame_description_t const *desc;
    sixel_body_gpu_request_t request;
    sixel_output_t const *body;
    SIXELSTATUS status;
    int i;

    core->parallel.gpu_result = NULL;
    if (!core->gpu_body || core->gpu_unavailable || core->options.ormode ||
            core->options.encode_policy == SIXEL_ENCODEPOLICY_SIZE) {
        return;
    }
    if (core->gpu == NULL) {
        status = sixel_body_gpu_new(&core->gpu);
        if (SIXEL_FAILED(status)) {
            core->gpu_unavailable = 1;
            return;
        }
    }
    desc = &core->image->description;
    request.indexes = core->image->indexes;
    request.mask = core->image->skip;
    request.width = desc->width;
    request.height = desc->height;
    request.encoded_width = desc->encoded_width;
    request.encoded_height = desc->encoded_height;
    request.offset_left = desc->encoded_x;
    request.offset_top = desc->encoded_y;
    request.ncolors = ncolors;
    request.keycolor = desc->keycolor;
    request.device = core->image->gpu_device;
    request.indexes_buffer = core->image->gpu_indexes;
    request.mask_buffer = core->image->gpu_skip;
    /* The settings sixel_put_node reads from the worker outputs, which
     * copy them from the body output. */
    body = core->body;
    for (i = 0; i < ncolors; ++i) {
        core->gpu_registers[i] = body->wire_colors != NULL
            ? body->wire_colors[i].definition.register_index
            : (uint32_t)i;
    }
    request.registers = core->gpu_registers;
    request.selectors = ncolors != 2 || desc->keycolor == -1 ||
        body->emit_keyed_palette;
    request.limited = body->has_gri_arg_limit;
    /* Vulkan weighs device headroom under AUTO and FORCE; OFFLOAD keeps
     * spelling on the device however busy it is. */
    request.gpu_policy = core->gpu_body;
    status = sixel_body_gpu_run(core->gpu, &request, &core->gpu_result);
    if (SIXEL_FAILED(status)) {
        core->gpu_unavailable = 1;
        return;
    }
    core->parallel.gpu_result = &core->gpu_result;
}
#endif

#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
/* Run the placement the planner made at prepare and report its cost; the
 * planner, not this core, decides from those reports. Both chains are
 * measured from the end of palette application. A resident frame's GPU chain is the device body plus its
 * readback; its CPU chain is the index readback (the sync in consume) plus
 * CPU emission. A frame whose host indexes are already current pays an
 * index upload on the GPU side instead and nothing extra on the CPU side. */
static int
sixel_indexed_core_webgpu_body(sixel_indexed_core_t *core,
    sixel_indexed_frame_description_t const *desc, int ncolors,
    double *cpu_start)
{
    sixel_body_gpu_request_t request;
    sixel_output_t const *body;
    unsigned char *data;
    uint32_t length, offset;
    sixel_planner_report_t report;
    double gpu_ms;
    int i;

    if (core->webgpu_placement == SIXEL_PLANNER_PLACE_MEASURE_CPU) {
        *cpu_start = sixel_timer_monotonic();
        return 0;
    }
    if (core->webgpu_placement != SIXEL_PLANNER_PLACE_GPU ||
            !sixel_indexed_core_webgpu_eligible(core, desc, ncolors)) {
        return 0;
    }
    gpu_ms = 0.0;
    memset(&request, 0, sizeof(request));
    body = core->body;
    for (i = 0; i < ncolors; ++i)
        core->gpu_registers[i] = body->wire_colors[i].definition.register_index;
    request.indexes = core->image->indexes;
    request.indexes_buffer = core->image->device_indexes;
    request.mask = core->image->skip;
    request.width = desc->width;
    request.height = desc->height;
    request.ncolors = ncolors;
    request.keycolor = desc->keycolor;
    request.registers = core->gpu_registers;
    request.selectors = ncolors != 2 || desc->keycolor == -1 ||
        body->emit_keyed_palette;
    request.limited = body->has_gri_arg_limit;
    data = sixel_body_webgpu_spell(&request, &length, &gpu_ms);
    report.placement = SIXEL_PLANNER_PLACE_GPU;
    report.failed = data == NULL;
    report.seconds = gpu_ms * 0.001;
    sixel_planner_feedback_report(SIXEL_PLANNER_STAGE_WEBGPU_BODY,
        &core->webgpu_work, &report);
    if (data == NULL) {
        return 0;
    }
    /* Keep the serial writer's packet sizes. Finish owns the short tail
     * after retained staging, just as it does for CPU-emitted bands. */
    for (offset = 0; length - offset >= SIXEL_OUTPUT_PACKET_SIZE;
            offset += SIXEL_OUTPUT_PACKET_SIZE) {
        core->status = sixel_output_write_bytes(core->body,
            (char const *)data + offset, SIXEL_OUTPUT_PACKET_SIZE);
        if (SIXEL_FAILED(core->status)) break;
    }
    if (SIXEL_SUCCEEDED(core->status)) {
        core->body->pos = (int)(length - offset);
        memcpy(core->body->buffer, data + offset, length - offset);
        core->band = sixel_count_sixel_bands(desc->encoded_height);
    }
    free(data);
    return 1;
}
#endif

static SIXELSTATUS
sixel_indexed_core_consume(sixel_encoder_core_t *self, int published_rows)
{
    sixel_indexed_core_t *core;
    sixel_indexed_frame_description_t const *desc;
    sixel_wire_palette_view_t palette;
    sixel_indexed_rows_view_t rows;
    sixel_band_state_t band;
    int start;
    int height;
    int ready;
    int span;
#if SIXEL_ENABLE_THREADS
    int ready_bands;
#endif
#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
    sixel_planner_report_t report;
    double cpu_start;
#endif
    SIXELSTATUS status;

    if (self == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    core = (sixel_indexed_core_t *)self;
    if (core->image == NULL || published_rows < core->rows ||
            SIXEL_FAILED(core->status)) {
        return SIXEL_LOGIC_ERROR;
    }
    status = sixel_indexed_frame_get_rows(core->image, 0,
        published_rows, &rows);
    if (status != SIXEL_OK) {
        return status;
    }
    desc = &core->image->description;
    status = sixel_wire_palette_get_view(desc->palette, &palette);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    core->rows = published_rows;
    status = sixel_indexed_core_palette(core);
    if (SIXEL_FAILED(status)) {
        core->status = status;
        return status;
    }
#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
    cpu_start = 0.0;
    if (published_rows == desc->height && core->band == 0 &&
            sixel_indexed_core_webgpu_body(
                core, desc, (int)palette.count, &cpu_start)) {
        return core->status;
    }
    /* CPU emission reads host indexes; a measured frame charges the
     * readback to the CPU chain. */
    status = sixel_indexed_frame_sync_indexes(core->image);
    if (SIXEL_FAILED(status)) {
        core->status = status;
        return status;
    }
#endif
    ready = published_rows == desc->height ? desc->encoded_height :
        desc->encoded_y + published_rows;
    while (core->band < sixel_count_sixel_bands(desc->encoded_height)) {
        start = core->band * 6;
        height = desc->encoded_height - start;
        if (height > 6) {
            height = 6;
        }
        span = 1;
        if (start + height > ready) {
            break;
        }
#if SIXEL_ENABLE_THREADS
        if (core->parallel_active && core->band == 0 &&
                published_rows == desc->height) {
            sixel_indexed_core_compose_gpu(core, (int)palette.count);
        }
        if (core->parallel_active) {
            ready_bands = published_rows == desc->height
                ? core->parallel.band_count : ready / 6;
            span = sixel_band_schedule_span(&core->parallel.schedule,
                ready_bands - core->band,
                core->parallel.band_count - core->band,
                core->parallel.worker_capacity, core->parallel.queue_capacity);
            if (core->parallel.gpu_result != NULL &&
                    core->parallel.gpu_result->bytes != NULL) {
                /* Spelled bands are copies; one job per queue's worth. */
                span = core->parallel.band_count - core->band;
                if (span > core->parallel.queue_capacity) {
                    span = core->parallel.queue_capacity;
                }
            }
            if (published_rows == desc->height &&
                    core->parallel.gpu_result == NULL) {
                sixel_parallel_submit_tail(&core->parallel, core->band, span);
                span = core->parallel.band_count - core->band;
            } else {
                sixel_parallel_submit_span(&core->parallel, core->band, span);
            }
            if (!sixel_parallel_jobs_allowed(&core->parallel)) {
                status = SIXEL_RUNTIME_ERROR;
                break;
            }
        } else
#endif
        if (core->options.ormode) {
            status = sixel_encode_body_ormode_band_offset(core->image->indexes,
                desc->width, desc->height, core->band,
                sixel_encode_body_ormode_nplanes((int)palette.count),
                desc->encoded_width, desc->encoded_height,
                desc->encoded_x, desc->encoded_y, core->body);
        } else {
            sixel_band_state_reset(&band);
            sixel_band_classify(&core->work, &band, core->image->indexes,
                desc->width, desc->height, desc->encoded_width, start, height,
                desc->encoded_x, desc->encoded_y, (int)palette.count,
                desc->keycolor, NULL, core->options.encode_policy,
                core->image->skip);
            status = sixel_band_compose(&core->work, &band, core->body,
                desc->encoded_width, (int)palette.count, desc->keycolor,
                core->allocator);
            if (SIXEL_SUCCEEDED(status)) {
                status = sixel_band_emit(&core->work, &band, core->body,
                    (int)palette.count, desc->keycolor, start + height - 1);
            }
            sixel_band_finish(&core->work, &band, desc->encoded_width);
        }
        if (SIXEL_FAILED(status)) {
            break;
        }
        core->band += span;
    }
#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
    if (cpu_start > 0.0 && SIXEL_SUCCEEDED(status)) {
        report.placement = SIXEL_PLANNER_PLACE_MEASURE_CPU;
        report.failed = 0;
        report.seconds = sixel_timer_monotonic() - cpu_start;
        sixel_planner_feedback_report(SIXEL_PLANNER_STAGE_WEBGPU_BODY,
            &core->webgpu_work, &report);
    }
#endif
    /* The parallel writer owns body_status until finish joins it. Submission
     * observes its failure through the queue lock, never through the sink's
     * unsynchronized status field. Serial emission owns that field here. */
#if SIXEL_ENABLE_THREADS
    if (core->parallel_active) {
        core->status = status;
    } else
#endif
    {
        core->status = SIXEL_FAILED(status) ? status : core->body->body_status;
    }
    return core->status;
}

static SIXELSTATUS
sixel_indexed_core_finish(sixel_encoder_core_t *self)
{
    sixel_indexed_core_t *core;
    SIXELSTATUS status;

    if (self == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    core = (sixel_indexed_core_t *)self;
    if (core->image == NULL || SIXEL_FAILED(core->status) ||
            sixel_indexed_frame_get_state(core->image) !=
                SIXEL_INDEXED_COMPLETE ||
            core->rows != core->image->description.height) {
        return SIXEL_LOGIC_ERROR;
    }
#if SIXEL_ENABLE_THREADS
    if (core->parallel_active) {
        /* COMPLETE seals all producer writes; its workers have joined before
         * the session calls finish, so their budget can drain the body tail. */
        status = sixel_parallel_context_grow(&core->parallel,
            core->worker_capacity);
        if (status != SIXEL_OK) return status;
        status = sixel_parallel_context_wait(&core->parallel, 0);
        if (SIXEL_SUCCEEDED(status) && core->parallel.reuse_pool) {
            core->parallel_cached = 1;
        } else {
            sixel_parallel_context_cleanup(&core->parallel);
        }
        core->parallel_active = 0;
        if (SIXEL_FAILED(status)) {
            sixel_planner_feedback_report_bands(0.0, 0);
            core->status = status;
            return status;
        }
    }
#endif
    status = core->body->body_status;
    if (SIXEL_SUCCEEDED(status) && core->body->pos > 0) {
        status = sixel_output_write_bytes(core->body,
            (char *)core->body->buffer, core->body->pos);
        core->body->pos = 0;
    }
    core->status = status;
    (void)sixel_indexed_core_release(core, SIXEL_FAILED(status));
    return status;
}

static SIXELSTATUS
sixel_indexed_core_abort(sixel_encoder_core_t *self)
{
    if (self == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    (void)sixel_indexed_core_release((sixel_indexed_core_t *)self, 1);
    return SIXEL_OK;
}

static sixel_encoder_core_vtbl_t const g_indexed_core_vtbl = {
    sixel_indexed_core_ref,
    sixel_indexed_core_unref,
    sixel_indexed_core_prepare,
    sixel_indexed_core_consume,
    sixel_indexed_core_finish,
    sixel_indexed_core_abort
};

/* Internal deterministic clock seam. It can be bound only while idle, so
 * workers never race a changed callback or context. NULL restores real time. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_encoder_core_test_clock(sixel_encoder_core_t *self,
    double (*clock)(void *), void *context)
{
    sixel_indexed_core_t *core;

    if (self == NULL || self->vtbl != &g_indexed_core_vtbl) {
        return SIXEL_BAD_ARGUMENT;
    }
    core = (sixel_indexed_core_t *)self;
    if (core->image != NULL) return SIXEL_LOGIC_ERROR;
    core->test_clock = clock;
    core->test_clock_context = context;
    return SIXEL_OK;
}

/* Internal: request GPU band composition for the next prepared frames.
 * Other core implementations ignore it. */
SIXEL_INTERNAL_API void
sixel_encoder_core_set_gpu_body(sixel_encoder_core_t *self, int policy)
{
    if (self == NULL || self->vtbl != &g_indexed_core_vtbl) {
        return;
    }
    ((sixel_indexed_core_t *)self)->gpu_body = policy;
}

/* Internal: minimum frame pixels for GPU body spelling. */
SIXEL_INTERNAL_API void
sixel_encoder_core_set_gpu_body_threshold(sixel_encoder_core_t *self,
                                          size_t threshold)
{
    if (self == NULL || self->vtbl != &g_indexed_core_vtbl) {
        return;
    }
    ((sixel_indexed_core_t *)self)->gpu_body_threshold = threshold;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_encoder_core_factory_new(sixel_allocator_t *allocator, void **object)
{
    sixel_indexed_core_t *core;
    SIXELSTATUS status;

    if (allocator == NULL || object == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *object = NULL;
    core = sixel_allocator_calloc(allocator, 1, sizeof(*core));
    if (core == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    core->iface.vtbl = &g_indexed_core_vtbl;
    core->ref = 1;
    core->allocator = allocator;
    core->gpu_body_threshold = SIXEL_GPU_BODY_AUTO_THRESHOLD_DEFAULT;
    sixel_encode_work_init(&core->work);
    status = sixel_output_storage_new(allocator, &core->body, 0);
    if (SIXEL_FAILED(status)) {
        sixel_allocator_free(allocator, core);
        return status;
    }
    sixel_allocator_ref(allocator);
    *object = &core->iface;
    return SIXEL_OK;
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_encoder_core_normal_factory_new(sixel_allocator_t *allocator,
    void **object)
{
    return sixel_encoder_core_factory_new(allocator, object);
}

SIXEL_INTERNAL_API SIXELSTATUS
sixel_encoder_core_ormode_factory_new(sixel_allocator_t *allocator,
    void **object)
{
    SIXELSTATUS status;

    status = sixel_encoder_core_factory_new(allocator, object);
    if (SIXEL_SUCCEEDED(status)) {
        ((sixel_indexed_core_t *)*object)->force_ormode = 1;
    }
    return status;
}
