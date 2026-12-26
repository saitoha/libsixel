/* SPDX-License-Identifier: MIT */
/* Composition root for indexed application and retained output. Admission
 * is before output; unsupported precision, coverage and wire modes use the
 * legacy adapter. Once output starts, failures never retry a different backend. */
static SIXELSTATUS
sixel_session_write(char const *bytes, size_t size, void *context)
{
    sixel_writer_t *writer;

    writer = context;
    if (size > INT_MAX) return SIXEL_BAD_INTEGER_OVERFLOW;
    return writer->vtbl->write(writer, bytes, (int)size);
}

/* Preserve the writer's packet bound for a pre-spelled raster. */
static SIXELSTATUS
sixel_session_write_serialized(sixel_writer_t *writer,
    unsigned char const *bytes, int size)
{
    int offset, length;
    SIXELSTATUS status;

    for (offset = 0; offset < size; offset += length) {
        length = size - offset;
        if (length > SIXEL_OUTPUT_PACKET_SIZE)
            length = SIXEL_OUTPUT_PACKET_SIZE;
        status = sixel_session_write((char const *)bytes + offset,
            (size_t)length, writer);
        if (status != SIXEL_OK)
            return status;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_session_rows(sixel_indexed_frame_t *image, int rows, void *context)
{
    sixel_encoder_core_t *core;

    (void)image;
    core = context;
    return core->vtbl->consume(core, rows);
}

/* The physical stream filter drives its producer while complete published
 * bands are consumed. Nesting here is scheduling, not a frame barrier: row
 * notifications call the same body consumer before PaletteApply returns. */

typedef struct sixel_indexed_subgraph {
    sixel_filter_t apply_filter;
    sixel_filter_t stream_filter;
    sixel_filter_t commit_filter;
    sixel_palette_apply_interface_t *apply;
    sixel_dither_t *rgbf32_dither;
    sixel_encoder_core_t *core;
    sixel_writer_t *writer;
    sixel_writer_image_header_t header;
    sixel_palette_apply_run_request_t *run;
    sixel_encode_session_t *session;
    sixel_retained_update_t *update;
    sixel_output_deferred_t *prepared;
    sixel_palette_resident_body_t *body;
    sixel_encoder_core_prepare_request_t const *body_request;
    int body_limited, body_independent_bands;
    int opened;
    int consumed;
    int applied;
    SIXELSTATUS apply_status;
} sixel_indexed_subgraph_t;

static SIXELSTATUS
sixel_indexed_run(sixel_indexed_subgraph_t *graph)
{
#if defined(HAVE_METAL)
    sixel_dither_t *dither;

    dither = graph->rgbf32_dither;
    if (dither != NULL) {
        switch (dither->method_for_diffuse) {
        case SIXEL_DIFFUSE_FS:
        case SIXEL_DIFFUSE_ATKINSON:
        case SIXEL_DIFFUSE_JAJUNI:
        case SIXEL_DIFFUSE_STUCKI:
        case SIXEL_DIFFUSE_BURKES:
        case SIXEL_DIFFUSE_SIERRA1:
        case SIXEL_DIFFUSE_SIERRA2:
        case SIXEL_DIFFUSE_SIERRA3:
        case SIXEL_DIFFUSE_LSO2:
            return sixel_gpu_retained_metal_float32_run_diffusion(dither,
                graph->run, graph->prepared != NULL
                    ? graph->prepared->metal_diffusion : NULL,
                graph->update, graph->body, graph->body_limited,
                graph->body_independent_bands);
        case SIXEL_DIFFUSE_A_DITHER:
            return sixel_dither_a_dither_metal_float32_run(dither, graph->run,
                dither->lut_policy, graph->update, graph->body,
                graph->body_limited, graph->body_independent_bands);
        case SIXEL_DIFFUSE_X_DITHER:
            return sixel_dither_x_dither_metal_float32_run(dither, graph->run,
                dither->lut_policy, graph->update, graph->body,
                graph->body_limited, graph->body_independent_bands);
        case SIXEL_DIFFUSE_BLUENOISE_DITHER:
            return sixel_dither_bluenoise_metal_float32_run(dither, graph->run,
                dither->lut_policy, graph->update, graph->body,
                graph->body_limited, graph->body_independent_bands);
        default:
            return sixel_dither_none_metal_float32_run(dither,
                graph->run, dither->lut_policy, graph->update);
        }
    }
#elif defined(HAVE_VULKAN)
    if (graph->rgbf32_dither)
        return sixel_vulkan_float32_delta(graph->rgbf32_dither, graph->run);
#endif
    return graph->apply->vtbl->run(graph->apply, graph->run);
}

static SIXELSTATUS
sixel_indexed_apply_filter(sixel_filter_t *filter,
    sixel_allocator_t *allocator, sixel_timeline_logger_t *logger)
{
    sixel_indexed_subgraph_t *graph;
    SIXELSTATUS status;

    (void)allocator;
    graph = filter->userdata;
    graph->run->source = sixel_frame_as_interface(*filter->input.slot);
    graph->run->baseline = *filter->input.retained;
    graph->run->result = *filter->output.indexed;
    graph->applied = 1;
    sixel_timeline_logger_logf(logger, "controller", "dither",
        "apply_start", -1);
    status = sixel_indexed_run(graph);
    graph->apply_status = status;
    sixel_timeline_logger_logf(logger, "controller", "dither",
        "apply_finish", -1);
    return status;
}

static SIXELSTATUS
sixel_indexed_stream_filter(sixel_filter_t *filter,
    sixel_allocator_t *allocator, sixel_timeline_logger_t *logger)
{
    sixel_indexed_subgraph_t *graph;
    sixel_indexed_frame_t *image;
    SIXELSTATUS status;
    int body_started;

    graph = filter->userdata;
    image = *filter->input.indexed;
    body_started = 0;
    graph->opened = 1;
    if (graph->prepared != NULL) graph->prepared->output_started = 1;
    if (graph->session != NULL) graph->session->partial_output = 1;
    status = graph->writer->vtbl->begin_image(graph->writer, &graph->header,
        &image->identity);
    if (status != SIXEL_OK) return status;
    if (graph->run->rows_ready != NULL) {
        sixel_timeline_logger_logf(logger, "controller", "encode",
            "body_start", -1);
        body_started = 1;
    }
    if (!graph->applied) {
        status = sixel_filter_run(&graph->apply_filter, allocator, logger);
        if (status != SIXEL_OK) goto end;
    }
    if (graph->run->rows_ready == NULL) {
        sixel_timeline_logger_logf(logger, "controller", "encode",
            "body_start", -1);
        body_started = 1;
        if (graph->body != NULL && graph->body->bytes != NULL) {
            status = sixel_session_write_serialized(graph->writer,
                graph->body->bytes, graph->body->size);
        } else {
            /* A declined resident body still uses the ordinary band writer. */
            if (!graph->consumed) {
                status = graph->core->vtbl->prepare(graph->core,
                    graph->body_request);
                if (status != SIXEL_OK) goto end;
                graph->consumed = 1;
            }
            status = graph->core->vtbl->consume(graph->core,
                image->description.height);
        }
        if (status != SIXEL_OK) goto end;
    }
    if (graph->session != NULL) {
        /* History reads host indexes; the body may have used the device. */
        status = sixel_indexed_frame_sync_indexes(image);
        if (status != SIXEL_OK) goto end;
        sixel_timeline_logger_logf(logger, "controller", "retained_stage",
            "start", -1);
        status = graph->session->plane->vtbl->stage(graph->session->plane,
            graph->update);
        sixel_timeline_logger_logf(logger, "controller", "retained_stage",
            "finish", -1);
        if (status != SIXEL_OK) goto end;
    }
    if (graph->consumed) {
        status = graph->core->vtbl->finish(graph->core);
        if (status != SIXEL_OK) goto end;
        graph->consumed = 0;
    }
    status = graph->writer->vtbl->end_image(graph->writer,
        filter->output.receipt);
    if (status == SIXEL_OK) graph->opened = 0;
end:
    if (body_started) {
        sixel_timeline_logger_logf(logger, "controller", "encode",
            "body_finish", -1);
    }
    return status;
}

static SIXELSTATUS
sixel_indexed_commit_filter(sixel_filter_t *filter,
    sixel_allocator_t *allocator, sixel_timeline_logger_t *logger)
{
    sixel_indexed_subgraph_t *graph;
    SIXELSTATUS status;

    (void)allocator;
    graph = filter->userdata;
    /* The completed stream drained its producer and body consumers. Release
     * the session read lease before exclusive, allocation-free publication. */
    sixel_retained_read_unref(*filter->input.retained);
    *filter->input.retained = NULL;
    sixel_timeline_logger_logf(logger, "controller", "retained_commit",
        "start", -1);
    status = graph->session->plane->vtbl->commit(graph->session->plane,
        graph->update, *filter->input.receipt, &graph->session->stats);
    sixel_timeline_logger_logf(logger, "controller", "retained_commit",
        "finish", -1);
    if (status == SIXEL_OK) {
        sixel_timeline_logger_logf(logger, "controller", "retained_commit",
            "workers", graph->session->stats.worker_threads);
        graph->session->committed = 1;
        graph->session->partial_output = 0;
    }
    return status;
}

/* The indexed CPU provider reads coverage from its source frame. Keep
 * the mask alive with that frame, independently of the dither's hints. */
static SIXELSTATUS
sixel_indexed_copy_source_mask(sixel_frame_t *source,
                               sixel_dither_t const *dither, size_t pixels)
{
    sixel_frame_interface_t *iface;
    sixel_frame_transparency_t coverage;
    SIXELSTATUS status;

    if (dither->pipeline_transparent_mask == NULL) {
        return SIXEL_OK;
    }
    if (dither->pipeline_transparent_mask_size < pixels) {
        return SIXEL_BAD_INPUT;
    }
    memset(&coverage, 0, sizeof(coverage));
    coverage.transparent = -1;
    coverage.transparent_mask_size = pixels;
    coverage.transparent_mask = sixel_allocator_malloc(dither->allocator,
                                                        pixels);
    if (coverage.transparent_mask == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    memcpy(coverage.transparent_mask, dither->pipeline_transparent_mask,
           pixels);
    iface = sixel_frame_as_interface(source);
    status = iface->vtbl->set_transparency(iface, &coverage);
    if (status != SIXEL_OK) {
        sixel_allocator_free(dither->allocator, coverage.transparent_mask);
    }
    return status;
}

/* Freeze the selected palette into immutable SIXEL color definitions. */
static SIXELSTATUS
sixel_indexed_wire_palette(sixel_dither_t *dither, sixel_output_t *output,
                           sixel_wire_palette_t **wire)
{
    sixel_palette_entries_view_t entries;
    sixel_wire_color_definition_t definitions[SIXEL_PALETTE_MAX];
    unsigned char colors[SIXEL_PALETTE_MAX * 3];
    unsigned char const *rgb101;
    unsigned int count;
    sixel_wire_palette_request_t wire_request;
    double rgb[3];
    size_t i;
    int channel;
    SIXELSTATUS status;

    memset(&wire_request, 0, sizeof(wire_request));
    status = dither->palette->vtbl->get_entries(dither->palette, &entries);
    if (SIXEL_FAILED(status)) return status;
    if (entries.entry_count == 0 || entries.entry_count > SIXEL_PALETTE_MAX) {
        status = SIXEL_BAD_ARGUMENT;
        return status;
    }
    rgb101 = NULL;
    if (dither->use_rgb101_palette) {
        status = sixel_palette_get_rgb101(dither->palette, &rgb101, &count);
        if (status != SIXEL_OK) return status;
        if (rgb101 == NULL || count != entries.entry_count)
            return SIXEL_BAD_ARGUMENT;
    }
    memcpy(colors, entries.entries, entries.entry_count * 3);
    if (dither->palette_snap_exact) {
        sixel_palette_snap_output(colors, NULL, entries.entry_count);
    }
    for (i = 0; i < entries.entry_count; ++i) {
        definitions[i].register_index = (unsigned int)i;
        definitions[i].type = output->palette_type == SIXEL_PALETTETYPE_HLS
            ? 1 : 2;
        if (definitions[i].type == 1) {
            for (channel = 0; channel < 3; ++channel) {
                rgb[channel] = colors[i * 3 + channel] / 255.0;
            }
            sixel_color_rgb_to_hls(definitions[i].fields, rgb);
        } else {
            for (channel = 0; channel < 3; ++channel) {
                definitions[i].fields[channel] =
                    rgb101 != NULL ? rgb101[i * 3 + channel] :
                    (colors[i * 3 + channel] * 100 + 127) / 255;
            }
        }
    }
    wire_request.definitions = definitions;
    wire_request.count = entries.entry_count;
    wire_request.color_definition = SIXEL_PALETTE_OUTPUT_LEGACY;
    wire_request.colorspace = SIXEL_COLORSPACE_SRGB;
    status = sixel_wire_palette_new(wire, &wire_request, dither->allocator);
    return status;
}

/* Resolve geometry and application before acquiring retained state. */
static SIXELSTATUS
sixel_indexed_prepare(sixel_legacy_encode_request_t const *request,
    sixel_frame_t *frame, sixel_output_deferred_t *prepared, int include_mask,
    int rgbf32)
{
    sixel_dither_t *dither;
    sixel_output_t *output;
    sixel_encode_session_t *session;
    sixel_palette_apply_interface_t *apply;
    sixel_frame_t *source;
    sixel_wire_palette_t *wire;
    sixel_indexed_frame_description_t description;
    sixel_dither_policy_prepare_request_t configuration;
    sixel_palette_apply_prepare_request_t prepare;
    sixel_dither_encode_allocation_t allocation;
    void *object;
    size_t pixels;
    int threads, gpu_policy;
    SIXELSTATUS status;

    dither = request->dither;
    output = request->output;
    session = output->session;
    threads = sixel_threads_resolve();
    gpu_policy = dither->gpu_policy;
prepare:
    source = NULL;
    wire = NULL;
    apply = NULL;
    memset(&prepare, 0, sizeof(prepare));
    if (!rgbf32) {
        status = sixel_dither_prepare_indexed_components(dither, threads > 1,
            0, include_mask);
        if (status != SIXEL_OK) goto end;
    }
    pixels = (size_t)request->width * (size_t)request->height;
    memset(&description, 0, sizeof(description));
    status = sixel_indexed_wire_palette(dither, output, &wire);
    if (status != SIXEL_OK) goto end;
    description.width = request->width;
    description.height = request->height;
    description.encoded_x = output->transparent_offset_left;
    description.encoded_y = output->transparent_offset_top;
    status = sixel_output_compute_transparent_extent(output, request->width,
        request->height, &description.encoded_width,
        &description.encoded_height);
    if (SIXEL_FAILED(status)) goto end;
    description.origin_x = session != NULL ? session->origin_x : 0;
    description.origin_y = session != NULL ? session->origin_y : 0;
    description.plane_width = session != NULL ? session->plane_width
        : request->width;
    description.plane_height = session != NULL ? session->plane_height
        : request->height;
    description.palette = wire;
    description.keycolor = dither->keycolor;
    description.keycolor_reserved = dither->keycolor_reserved;
    description.transparent_background = dither->keycolor >= 0 ||
        (rgbf32 && dither->pipeline_6delta_enabled) ||
        output->require_keep_header ||
        sixel_output_has_transparent_offset(output);
    /* The encoder already owns the original read-only RGB plane.
     * Reuse its frame so the apply component can bind resident storage. */
    if (frame == NULL && !include_mask && dither->pipeline_metal_frame != NULL
            && sixel_frame_get_pixels(dither->pipeline_metal_frame) ==
                request->pixels) {
        frame = dither->pipeline_metal_frame;
    }
    if (frame != NULL) {
        /* Playback owns the preprocessed frame and its coverage. GPU solve
         * needs the mask before it distributes error to visible neighbors. */
        source = frame;
        sixel_frame_ref(source);
    } else {
        status = sixel_frame_new(&source, dither->allocator);
        if (SIXEL_FAILED(status)) goto end;
        status = sixel_frame_init_borrowed(source, request->pixels,
            request->width, request->height, rgbf32
                ? dither->pixelformat : SIXEL_PIXELFORMAT_RGB888,
            NULL, -1);
        if (SIXEL_FAILED(status)) goto end;
        if (include_mask) {
            status = sixel_indexed_copy_source_mask(source, dither, pixels);
            if (status != SIXEL_OK) goto end;
        }
    }
    if (rgbf32) goto prepared;
    status = dither->gpu_dither != NULL
        ? dither->gpu_dither->vtbl->get_configuration(dither->gpu_dither,
            &configuration)
        : dither->dither_policy->vtbl->get_configuration(
            dither->dither_policy, &configuration);
    if (SIXEL_FAILED(status)) goto end;
#if SIXEL_ENABLE_THREADS
    sixel_parallel_dither_configure(request->height, threads, pixels,
        dither, &allocation);
#else
    (void)pixels;
    (void)threads;
    memset(&allocation, 0, sizeof(allocation));
    allocation.mode = SIXEL_DITHER_ENCODE_SERIAL;
    allocation.dither_threads = allocation.encode_threads = 1;
#endif
    prepare.working_palette = dither->palette;
    prepare.dither = dither->dither_policy;
    prepare.gpu_dither = dither->gpu_dither;
    prepare.output = description;
    prepare.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    prepare.colorspace = SIXEL_COLORSPACE_SRGB;
    prepare.scan = configuration.method_for_scan;
    prepare.worker_threads = allocation.dither_threads > 0
        ? allocation.dither_threads : 1;
    prepare.band_height = allocation.band_height;
    prepare.band_overlap = allocation.overlap;
    prepare.gpu_policy = gpu_policy;
    prepare.gpu_auto_threshold = dither->gpu_palette_threshold;
    status = sixel_dither_lookup_preparers(dither, &prepare);
    if (status != SIXEL_OK) goto end;
    object = NULL;
    status = sixel_palette_apply_factory_new(dither->allocator, &object);
    if (SIXEL_FAILED(status)) goto end;
    apply = object;
    status = apply->vtbl->prepare(apply, &prepare);
    if (status == SIXEL_FEATURE_ERROR && prepare.dither != NULL) {
        /* Unsupported plans keep the legacy admission/framing behavior. */
        status = SIXEL_FALSE;
    }
    if (status != SIXEL_OK) goto end;
prepared:
    prepared->apply = apply;
    prepared->source = source;
    prepared->description = description;
    apply = NULL;
    source = NULL;
    wire = NULL;
end:
    sixel_wire_palette_unref(wire);
    sixel_frame_unref(source);
    if (apply != NULL) apply->vtbl->unref(apply);
    if (prepare.cpu_lookup != NULL)
        prepare.cpu_lookup->vtbl->unref(prepare.cpu_lookup);
    if (prepare.gpu_lookup != NULL)
        prepare.gpu_lookup->vtbl->unref(prepare.gpu_lookup);
    if (prepare.device != NULL) prepare.device->vtbl->unref(prepare.device);
    /* Both methods selected by automatic diffusion have CPU components.
     * AUTO and OFFLOAD may retry a declined GPU preparation here, before
     * acquiring history or starting a writer. Execution errors propagate. */
    if ((status == SIXEL_FALSE || status == SIXEL_FEATURE_ERROR) &&
            (gpu_policy == SIXEL_GPU_POLICY_AUTO ||
             gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            dither->diffuse_on_gpu &&
            (dither->method_for_diffuse == SIXEL_DIFFUSE_FS ||
             dither->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON)) {
        dither->diffuse_on_gpu = 0;
        gpu_policy = SIXEL_GPU_POLICY_OFF;
        goto prepare;
    }
    return status;
}

void
sixel_output_dispose_deferred(sixel_output_deferred_t *prepared)
{
    if (prepared->solution != NULL)
        prepared->solution->vtbl->unref(prepared->solution);
    if (prepared->capability != NULL)
        prepared->capability->vtbl->unref(prepared->capability);
    if (prepared->apply != NULL)
        prepared->apply->vtbl->unref(prepared->apply);
    sixel_frame_unref(prepared->source);
    sixel_wire_palette_unref(prepared->description.palette);
    memset(prepared, 0, sizeof(*prepared));
}

static int
sixel_indexed_accepts_transparency(sixel_dither_t const *dither,
                                  sixel_output_t const *output)
{
    return dither->keycolor < 0 ||
        output->transparent_policy == SIXEL_ALPHA_POLICY_KEEP ||
        output->transparent_policy == SIXEL_ALPHA_POLICY_COMPOSITE;
}

SIXELSTATUS
sixel_output_prepare_deferred(sixel_legacy_encode_request_t const *request,
    sixel_frame_t *frame, sixel_output_deferred_t *prepared)
{
    SIXELSTATUS status;

    if (!sixel_indexed_accepts_transparency(request->dither,
                                            request->output)) {
        return SIXEL_FEATURE_ERROR;
    }
    status = sixel_indexed_prepare(request, frame, prepared, 0, 0);
    if (status == SIXEL_OK)
        status = prepared->apply->vtbl->get_deferred(prepared->apply,
            &prepared->capability);
    if (status != SIXEL_OK) sixel_output_dispose_deferred(prepared);
    return status;
}

SIXELSTATUS
sixel_output_solve_deferred(sixel_output_deferred_t *prepared,
    sixel_timeline_logger_t *logger, sixel_cancel_function cancel,
    void *cancel_context)
{
    sixel_palette_apply_solve_request_t solve;
    SIXELSTATUS status;
    double start;

    memset(&solve, 0, sizeof(solve));
    solve.source = sixel_frame_as_interface(prepared->source);
    solve.logger = logger;
    solve.cancel = cancel;
    solve.cancel_context = cancel_context;
    prepared->solve_started = sixel_timer_now();
    start = sixel_timer_monotonic();
    status = prepared->capability->vtbl->solve(prepared->capability, &solve,
        &prepared->solution);
    prepared->solve_completed = sixel_timer_monotonic();
    if (status == SIXEL_OK) {
        prepared->stages.valid |= SIXEL_PLAYBACK_STAGE_SOLVE |
            SIXEL_PLAYBACK_STAGE_DEFERRED;
        prepared->stages.solve_seconds = prepared->solve_completed -
            start;
    }
    return status;
}

void
sixel_output_bind_deferred(sixel_output_t *output,
    sixel_output_deferred_t *prepared)
{
    output->deferred = prepared;
}

int
sixel_output_is_resolve_only(sixel_output_t const *output)
{
    return output != NULL && output->deferred != NULL &&
        output->deferred->capture != NULL;
}

/* A completed indexed image or pre-spelled body has the same ownership,
 * terminal framing and failure handling at both output entry points. */
SIXELSTATUS
sixel_output_encode_resolved(sixel_output_t *output,
    sixel_output_resolved_t const *resolved)
{
    sixel_encoder_core_prepare_request_t body;
    unsigned char const *bytes;
    SIXELSTATUS status;
    int opened, size;

    if (output == NULL || resolved == NULL)
        return SIXEL_BAD_ARGUMENT;
    bytes = resolved->serialized;
    size = resolved->serialized_size;
#if defined(HAVE_METAL)
    if (resolved->metal_delta_body && resolved->image != NULL &&
            sixel_indexed_frame_get_state(resolved->image) ==
                SIXEL_INDEXED_COMPLETE) {
        /* R has published immutable planes. E only waits on its own queue.
         * Before opening the writer, the CPU can still spell on decline. */
        status = sixel_body_metal_encode_delta(&output->metal_delta_body,
            resolved->image, resolved->options.has_gri_arg_limit,
            resolved->threads > 1, &bytes, &size);
        if (status != SIXEL_OK) bytes = NULL;
    }
#endif
    if (bytes == NULL) {
        if (resolved->image == NULL) return SIXEL_BAD_ARGUMENT;
        if (sixel_indexed_frame_get_state(resolved->image) !=
                SIXEL_INDEXED_COMPLETE)
            return SIXEL_BAD_ARGUMENT;
        if (output->core == NULL) {
            status = sixel_encoder_core_create_interface_from_factory(
                output->allocator, &output->core);
            if (status != SIXEL_OK)
                return status;
        }
        sixel_encoder_core_set_gpu_body(output->core, resolved->gpu_body);
        sixel_encoder_core_set_gpu_body_threshold(output->core,
            output->gpu_body_threshold);
        memset(&body, 0, sizeof(body));
        body.image = resolved->image;
        body.options = resolved->options;
        body.threads = resolved->threads;
        body.worker_capacity = body.threads;
        body.queue_bands = body.threads * 3;
        body.sink.write = sixel_session_write;
        body.sink.context = output->writer;
        status = output->core->vtbl->prepare(output->core, &body);
        if (status != SIXEL_OK)
            return status;
    }
    if (bytes != NULL && size <= 0) return SIXEL_BAD_ARGUMENT;
    status = output->writer->vtbl->begin_image(output->writer,
        &resolved->header, NULL);
    opened = status == SIXEL_OK;
    if (opened && bytes != NULL) {
        status = sixel_session_write_serialized(output->writer, bytes, size);
    } else if (opened) {
        status = output->core->vtbl->consume(output->core,
            resolved->image->description.height);
        if (status == SIXEL_OK)
            status = output->core->vtbl->finish(output->core);
    }
    if (status == SIXEL_OK)
        return output->writer->vtbl->end_image(output->writer, NULL);
    if (bytes == NULL)
        (void)output->core->vtbl->abort(output->core);
    if (opened)
        (void)output->writer->vtbl->abort_image(output->writer);
    return status;
}

static SIXELSTATUS
sixel_output_publish_resolved(sixel_output_t *output,
    sixel_output_resolved_t *resolved)
{
    SIXELSTATUS status;

    status = SIXEL_OK;
    if (sixel_output_is_resolve_only(output)) {
        *output->deferred->capture = *resolved;
        resolved->image = NULL;
        resolved->serialized = NULL;
    } else {
        status = sixel_output_encode_resolved(output, resolved);
    }
    if (status == SIXEL_OK)
        ++output->indexed_count;
    return status;
}

SIXELSTATUS
sixel_output_publish_prepared(sixel_output_t *output, int *published)
{
    sixel_output_resolved_t *result;

    *published = output != NULL && output->deferred != NULL &&
        output->deferred->ready != NULL;
    if (!*published)
        return SIXEL_OK;
    result = output->deferred->ready;
    result->header.parameter_count = output->require_keep_header ? 2 : 0;
    result->header.parameter1 = output->require_keep_header;
    return sixel_output_publish_resolved(output, result);
}

/* A resident solver supplies complete PAL8 indexes. Borrow the result only
 * until it has been copied into the immutable indexed packet input. */
static SIXELSTATUS
sixel_encode_resident_indexed(sixel_legacy_encode_request_t const *request)
{
    sixel_output_t *output;
    sixel_allocator_t *allocator;
    sixel_indexed_frame_take_request_t take;
    sixel_output_resolved_t result;
    size_t pixels;
    SIXELSTATUS status;

    output = request->output;
    allocator = request->dither->allocator;
    memset(&result, 0, sizeof(result));
    memset(&take, 0, sizeof(take));
    take.description.width = take.description.plane_width = request->width;
    take.description.height = take.description.plane_height = request->height;
    take.description.encoded_x = output->transparent_offset_left;
    take.description.encoded_y = output->transparent_offset_top;
    take.description.keycolor = -1;
    take.description.transparent_background = output->require_keep_header ||
        sixel_output_has_transparent_offset(output);
    status = sixel_output_compute_transparent_extent(output, request->width,
        request->height, &take.description.encoded_width,
        &take.description.encoded_height);
    if (status != SIXEL_OK)
        return status;
    status = sixel_indexed_wire_palette(request->dither, output,
                                        &take.description.palette);
    if (status != SIXEL_OK)
        return status;

    pixels = (size_t)request->width * (size_t)request->height;
    take.indexes = sixel_allocator_malloc(allocator, pixels);
    status = SIXEL_BAD_ALLOCATION;
    if (take.indexes == NULL)
        goto end;
    memcpy(take.indexes, request->pixels, pixels);
    take.indexes_size = pixels;
    if (request->dither->resident_gpu_colors != 0) {
        status = sixel_indexed_frame_take_gpu(&result.image, &take, allocator,
            request->dither->resident_gpu_colors);
    } else {
        status = sixel_indexed_frame_take(&result.image, &take, allocator);
    }
    if (status != SIXEL_OK)
        goto end;
    result.options.has_gri_arg_limit = output->has_gri_arg_limit;
    result.options.encode_policy = output->encode_policy;
    result.options.emit_palette = 1;
    result.header.parameter_count = take.description.transparent_background
        ? 2 : 0;
    result.header.parameter1 = take.description.transparent_background;
    result.header.width = take.description.encoded_width;
    result.header.height = take.description.encoded_height;
    result.header.use_raster_attributes = 1;
    result.threads = sixel_threads_resolve();
    result.gpu_body = request->dither->gpu_policy;
    status = sixel_output_publish_resolved(output, &result);
end:
    sixel_indexed_frame_unref(result.image);
    sixel_allocator_free(allocator, take.indexes);
    sixel_wire_palette_unref(take.description.palette);
    return status;
}

static SIXELSTATUS
sixel_encode_indexed_session(sixel_legacy_encode_request_t const *request)
{
    sixel_dither_t *dither;
    sixel_timeline_logger_t *logger;
    sixel_timeline_logger_t *saved_logger;
    sixel_output_t *output;
    sixel_encode_session_t *session;
    sixel_palette_apply_interface_t *apply;
    sixel_gpu_device_interface_t *retained_device;
    sixel_frame_t *source;
    sixel_indexed_frame_t *image;
    sixel_retained_read_t *read;
    sixel_retained_update_t *update;
    sixel_stream_receipt_t *receipt;
    sixel_indexed_frame_description_t description;
    sixel_palette_apply_run_request_t run;
    sixel_encoder_core_prepare_request_t body;
    sixel_writer_image_header_t header;
    sixel_retained_read_view_t baseline;
    sixel_retained_update_request_t update_request;
    sixel_dither_execution_t execution;
    sixel_dither_encode_allocation_t allocation;
    sixel_indexed_subgraph_t graph;
    sixel_palette_resident_body_t resident_body;
    size_t pixels;
    int threads, clear, capture, include_mask, saved_gpu_policy, rgbf32;
    int body_gpu_policy, native_workspace, metal_body;
#if defined(HAVE_METAL)
    int workspace;
#endif
    sixel_output_deferred_t local, *prepared;
    sixel_palette_apply_resolve_request_t resolve;
    double resolve_started, emit_started, history_started;
    SIXELSTATUS status;

    dither = request->dither;
    output = request->output;
    session = output->session;
    clear = !sixel_indexed_accepts_transparency(dither, output);
    capture = sixel_output_is_resolve_only(output);
    saved_gpu_policy = dither->gpu_policy;
    rgbf32 = 0;
    native_workspace = 0;
    retained_device = NULL;
#if defined(HAVE_METAL)
    /* Exact palettes can resolve a positional dither to NONE. */
    workspace = sixel_pixelformat_get_colorspace(dither->pixelformat);
    native_workspace = request->source != NULL &&
        SIXEL_WORKFORMAT_IS_FLOAT32(dither->pixelformat) &&
        sixel_gpu_retained_metal_float32_supports_workspace(
            workspace, dither->lut_policy, dither->method_for_diffuse);
    /* A native workspace can use the FP32 palette provider without a
     * retained plane. Opaque input needs no clear-mask work in that case. */
    if ((session != NULL || capture || native_workspace) &&
            dither->use_rgb101_palette &&
            (dither->pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 ||
             native_workspace) &&
            output->colorspace == SIXEL_COLORSPACE_SRGB &&
            output->palette_type != SIXEL_PALETTETYPE_HLS &&
            (output->transparent_policy != SIXEL_ALPHA_POLICY_CLEAR ||
             ((capture || native_workspace) && session == NULL &&
              dither->keycolor < 0)) &&
            !output->ormode && !dither->bodyonly &&
            !sixel_dither_is_terminal_mono(dither) &&
            dither->icc_workspace == NULL &&
            dither->pipeline_transparent_mask == NULL &&
            (dither->keycolor < 0 || dither->keycolor_reserved) &&
            (session != NULL || native_workspace ||
             dither->lut_policy == SIXEL_LUT_POLICY_NONE) &&
            (native_workspace || sixel_gpu_retained_metal_float32_supports(
                dither->lut_policy, dither->method_for_diffuse)) &&
            sixel_palette_output_is_gamma(dither->palette) &&
            (saved_gpu_policy == SIXEL_GPU_POLICY_FORCE ||
             saved_gpu_policy == SIXEL_GPU_POLICY_OFFLOAD)) {
        status = sixel_gpu_device_acquire(&retained_device);
        if (status == SIXEL_OK) rgbf32 = 1;
    }
#elif defined(HAVE_VULKAN)
    /* Use the indexed session so history advances only after publication.
     * A masked frame still follows the ordinary coverage-aware provider. */
    if (session && dither->use_rgb101_palette && !clear &&
            SIXEL_WORKFORMAT_IS_FLOAT32(dither->pixelformat) &&
            output->colorspace == SIXEL_COLORSPACE_SRGB &&
            output->palette_type != SIXEL_PALETTETYPE_HLS &&
            !output->ormode && !dither->bodyonly &&
            !dither->icc_workspace && !dither->pipeline_transparent_mask &&
            (dither->keycolor < 0 || dither->keycolor_reserved) &&
            !dither->pipeline_6delta_byte_weight &&
            sixel_gpu_palette_supports_rgbf32(dither->lut_policy,
                dither->method_for_diffuse) &&
            (saved_gpu_policy == SIXEL_GPU_POLICY_FORCE ||
             saved_gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            sixel_vulkan_float32_delta_available() &&
            sixel_gpu_device_acquire(&retained_device) == SIXEL_OK) {
        rgbf32 = 1;
        native_workspace = 1;
    }
#endif
    if (rgbf32) clear = 0;
    body_gpu_policy = clear ||
        (rgbf32 &&
         (native_workspace || dither->method_for_diffuse == SIXEL_DIFFUSE_NONE))
        ? SIXEL_GPU_POLICY_OFF : saved_gpu_policy;
#if defined(HAVE_METAL)
    /* Diffusion delta resolves shared indexes before body generation. A
     * CPU writer avoids two more Metal submissions on these lookup routes. */
    if (dither->pipeline_6delta_enabled &&
            sixel_gpu_retained_metal_float32_supports_diffusion(
                dither->lut_policy, dither->method_for_diffuse))
        body_gpu_policy = SIXEL_GPU_POLICY_OFF;
#endif
    /* No change to the legacy mono shortcut, explicit precision or output
     * interpretation is allowed merely to qualify for this physical plan. */
    if (output->indexed_disabled || dither->target_color != NULL ||
            (!rgbf32 && !sixel_encode_delta_is_legacy(dither, output)) ||
            (output->source_colorspace != SIXEL_COLORSPACE_SRGB &&
             !(rgbf32 && native_workspace)) ||
            (clear && (saved_gpu_policy == SIXEL_GPU_POLICY_FORCE ||
                       !capture)) ||
            ((dither->pipeline_accumulation_result_enabled ||
              dither->pipeline_6delta_enabled) && session == NULL)) {
        if (retained_device != NULL)
            retained_device->vtbl->unref(retained_device);
        return SIXEL_FALSE;
    }
    if (clear) {
        /* Resolve-only playback needs an indexed image for its packet
         * writer. Apply the CPU dither and preserve omissions in the image. */
        dither->diffuse_on_gpu = 0;
        dither->gpu_policy = SIXEL_GPU_POLICY_OFF;
    }
    threads = sixel_threads_resolve();

    memset(&local, 0, sizeof(local));
    emit_started = 0;
    source = NULL;
    image = NULL;
    read = NULL;
    update = NULL;
    receipt = NULL;
    apply = NULL;
    memset(&graph, 0, sizeof(graph));
    memset(&resident_body, 0, sizeof(resident_body));
    saved_logger = dither->pipeline_logger;
    logger = saved_logger;
    if (logger == NULL) {
        (void)sixel_timeline_logger_prepare_env(dither->allocator, &logger);
    }
    dither->pipeline_logger = logger;
    memset(&local, 0, sizeof(local));
    prepared = output->deferred;
    if (prepared == NULL || prepared->solution == NULL) {
        /* With no deferred GPU solution, the packet writer still needs a
         * complete indexed image. Give ordinary apply the bound coverage. */
        include_mask = capture && dither->keycolor >= 0 &&
            dither->pipeline_transparent_mask != NULL;
        status = sixel_indexed_prepare(request, request->source, &local,
                                       include_mask, rgbf32);
        if (status != SIXEL_OK) goto end;
        if (prepared != NULL) {
            local.capture = prepared->capture;
            local.metal_diffusion = prepared->metal_diffusion;
        }
        prepared = &local;
    }
    apply = prepared->apply;
    source = prepared->source;
    description = prepared->description;
    /* Recheck the consumer's geometry rather than silently relabeling a
     * speculative result after a setting or origin change. */
    if (description.width != request->width ||
            description.height != request->height ||
            description.keycolor != dither->keycolor ||
            description.keycolor_reserved != dither->keycolor_reserved ||
            (session != NULL &&
             (description.origin_x != session->origin_x ||
              description.origin_y != session->origin_y ||
              description.plane_width != session->plane_width ||
              description.plane_height != session->plane_height))) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    /* GPU applies write and consumers read the planes in shared storage. */
    if (!rgbf32) {
        status = apply->vtbl->get_device(apply, &retained_device);
        if (status != SIXEL_OK) goto end;
    }
    status = sixel_indexed_frame_new_on_device(&image, &description,
        dither->allocator,
        sixel_gpu_device_shares_frames(retained_device)
            ? retained_device : NULL);
    if (status != SIXEL_OK) goto end;
    if (rgbf32 && image->gpu_device != retained_device) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    pixels = (size_t)request->width * request->height;
#if SIXEL_ENABLE_THREADS
    sixel_parallel_dither_configure(request->height, threads, pixels,
        dither, &allocation);
#else
    (void)pixels;
    (void)threads;
    memset(&allocation, 0, sizeof(allocation));
    allocation.mode = SIXEL_DITHER_ENCODE_SERIAL;
    allocation.dither_threads = allocation.encode_threads = 1;
#endif
    memset(&run, 0, sizeof(run));
    memset(&body, 0, sizeof(body));
    memset(&header, 0, sizeof(header));
    memset(&update_request, 0, sizeof(update_request));
    if (session != NULL) {
        status = session->plane->vtbl->set_device(session->plane,
            retained_device);
        if (status != SIXEL_OK && (rgbf32 || status != SIXEL_FEATURE_ERROR))
            goto end;
        status = session->plane->vtbl->acquire_read(session->plane, &read);
        if (SIXEL_FAILED(status)) goto end;
        status = sixel_retained_read_get_view(read, &baseline);
        if (SIXEL_FAILED(status)) goto end;
        if (baseline.sequence == UINT64_MAX) {
            status = SIXEL_BAD_INTEGER_OVERFLOW;
            goto end;
        }
        update_request.baseline = read;
        update_request.image = image;
        update_request.sequence = baseline.sequence + 1;
        update_request.record_paint = session->record_paint;
        /* Direct commit reuses the drained encode budget. Independent R
         * uses this per-frame cap without an E completion dependency. GPU
         * history reports no CPU participants. */
        update_request.worker_threads = allocation.encode_threads;
        status = prepared->capture != NULL
            ? session->plane->vtbl->begin_resolved_update(session->plane,
                &update_request, &update)
            : session->plane->vtbl->begin_update(session->plane,
                &update_request, &update);
        if (SIXEL_FAILED(status)) goto end;
    }
    if (prepared->capture == NULL && output->core == NULL) {
        status = sixel_encoder_core_create_interface_from_factory(
            output->allocator, &output->core);
        if (SIXEL_FAILED(status)) goto end;
    }
    if (output->core != NULL) {
        sixel_encoder_core_set_gpu_body(output->core, body_gpu_policy);
        sixel_encoder_core_set_gpu_body_threshold(output->core,
            output->gpu_body_threshold);
    }
    body.image = image;
    body.options.has_gri_arg_limit = output->has_gri_arg_limit;
    body.options.encode_policy = output->encode_policy;
    body.options.emit_palette = 1;
    body.threads = allocation.encode_threads;
    body.queue_bands = body.threads * 3;
    body.worker_capacity = body.threads;
    if (allocation.mode == SIXEL_DITHER_ENCODE_PIPELINE) {
        body.worker_capacity += allocation.dither_threads;
    }
    body.logger = logger;
    body.sink.write = sixel_session_write;
    body.sink.context = output->writer;
    /* Full-origin RGB101 can spell from the same index and skip planes.
     * Keep the indexed consumer as a fallback before history publication. */
    metal_body = 0;
#if defined(HAVE_METAL)
    metal_body = rgbf32 && native_workspace && update != NULL &&
            dither->method_for_diffuse != SIXEL_DIFFUSE_NONE &&
            output->encode_policy != SIXEL_ENCODEPOLICY_SIZE &&
            pixels <= SIXEL_BODY_METAL_MASKED_MAX_PIXELS &&
            request->width <= (int)SIXEL_BODY_METAL_MAX_DIMENSION &&
            request->height <= (int)SIXEL_BODY_METAL_MAX_DIMENSION &&
            description.encoded_x == 0 && description.encoded_y == 0 &&
            description.width == description.encoded_width &&
            description.height == description.encoded_height;
#endif
    if (metal_body && prepared->capture == NULL) {
        graph.body = &resident_body;
        graph.body_limited = body.options.has_gri_arg_limit;
        graph.body_independent_bands = body.threads > 1;
    }
    graph.body_request = &body;
    if (prepared->capture == NULL && graph.body == NULL) {
        status = output->core->vtbl->prepare(output->core, &body);
        if (SIXEL_FAILED(status)) goto end;
        graph.consumed = 1;
    }
    header.parameter_count = description.transparent_background ? 2 : 0;
    header.parameter1 = clear ? 0 : description.transparent_background;
    header.width = description.encoded_width;
    header.height = description.encoded_height;
    header.use_raster_attributes = 1;
    sixel_dither_policy_capture_execution(dither, &execution);
    if (session != NULL) {
        run.cancel = session->cancel;
        run.cancel_context = session->cancel_context;
    }
    run.logger = logger;
    run.source = sixel_frame_as_interface(source);
    run.result = image;
    run.baseline = read;
    run.delta.enabled = dither->pipeline_6delta_enabled;
    run.delta.error_mode = dither->pipeline_6delta_error_mode;
    run.delta.threshold = dither->pipeline_6delta_threshold;
    run.delta.metric = dither->pipeline_6delta_metric;
    run.delta.compare = dither->pipeline_6delta_compare;
    run.delta.byte_weight = dither->pipeline_6delta_byte_weight;
    run.delta.selection = execution.selection;
    graph.apply = apply;
    graph.rgbf32_dither = rgbf32 ? dither : NULL;
    graph.run = &run;
    graph.prepared = prepared;
    graph.update = update;
    if (!rgbf32 && prepared->capture == NULL && prepared->solution == NULL &&
            allocation.mode == SIXEL_DITHER_ENCODE_PIPELINE) {
        run.rows_ready = sixel_session_rows;
        run.rows_context = output->core;
    }
    dither->pipeline_last_mode = allocation.mode;
    dither->pipeline_last_band_height = allocation.band_height;
    dither->pipeline_last_band_overlap = allocation.overlap;
    dither->pipeline_last_dither_threads = allocation.dither_threads;
    dither->pipeline_last_encode_threads = allocation.encode_threads;
    if (prepared->solution != NULL) {
        memset(&resolve, 0, sizeof(resolve));
        resolve.baseline = read;
        resolve.result = image;
        resolve.delta = run.delta;
        resolve.logger = logger;
        resolve.cancel = run.cancel;
        resolve.cancel_context = run.cancel_context;
        resolve_started = sixel_timer_monotonic();
        prepared->stages.ready_wait_seconds = resolve_started -
            prepared->solve_completed;
        prepared->stages.valid |= SIXEL_PLAYBACK_STAGE_READY_WAIT;
        status = prepared->solution->vtbl->resolve(prepared->solution,
            &resolve);
        if (status != SIXEL_OK) goto end;
        prepared->stages.resolve_seconds =
            sixel_timer_monotonic() - resolve_started;
        prepared->stages.valid |= SIXEL_PLAYBACK_STAGE_RESOLVE;
        graph.applied = 1;
        graph.apply_status = SIXEL_OK;
        /* Legacy two-worker callers can observe resolution here. Independent
         * playback releases solution ownership after history publication. */
        if (prepared->resolved != NULL)
            prepared->resolved(prepared->resolved_context);
        emit_started = sixel_timer_monotonic();
    }
    if (prepared->capture != NULL) {
        /* Resolve owns the only history edge. Reserve the destination before
         * entering this call; publication cannot be followed by queue loss. */
        if (!graph.applied) {
            sixel_timeline_logger_logf(logger, "controller", "dither",
                "apply_start", -1);
            status = sixel_indexed_run(&graph);
            sixel_timeline_logger_logf(logger, "controller", "dither",
                "apply_finish", -1);
            if (status != SIXEL_OK) goto end;
        }
        /* The packet writer and history read the host indexes. */
        status = sixel_indexed_frame_sync_indexes(image);
        if (status != SIXEL_OK) goto end;
        history_started = sixel_timer_monotonic();
        if (session != NULL) {
            sixel_timeline_logger_logf(logger, "controller", "retained_stage",
                "start", -1);
            status = session->plane->vtbl->stage(session->plane, update);
            if (status != SIXEL_OK) goto end;
            sixel_retained_read_unref(read);
            read = NULL;
            status = session->plane->vtbl->advance_resolved(session->plane,
                update, &session->stats);
            if (status != SIXEL_OK) goto end;
            session->committed = 1;
            session->update = update;
            update = NULL;
        }
        if (session != NULL)
            sixel_timeline_logger_logf(logger, "controller", "retained_stage",
                "finish", -1);
        prepared->history_seconds = sixel_timer_monotonic() - history_started;
        if (output->deferred != NULL)
            output->deferred->history_seconds = prepared->history_seconds;
        prepared->capture->image = image;
        prepared->capture->options = body.options;
        prepared->capture->header = header;
        prepared->capture->threads = body.threads;
        prepared->capture->gpu_body = body_gpu_policy;
        prepared->capture->metal_delta_body = metal_body;
        image = NULL;
        emit_started = 0;
        ++dither->apply_count;
        ++dither->apply_success_count;
        dither->last_apply_status = SIXEL_OK;
        ++output->indexed_count;
        goto end;
    }
    graph.core = output->core;
    graph.writer = output->writer;
    graph.header = header;
    graph.session = session;
    (void)sixel_filter_init(&graph.apply_filter, "palette-apply",
        SIXEL_FILTER_KIND_PALETTE_APPLY, sixel_indexed_apply_filter,
        NULL, &graph);
    graph.apply_filter.input.slot = &source;
    graph.apply_filter.input.retained = &read;
    graph.apply_filter.output.indexed = &image;
    (void)sixel_filter_init(&graph.stream_filter, "indexed-sixel-stream",
        SIXEL_FILTER_KIND_SIXEL_STREAM, sixel_indexed_stream_filter,
        NULL, &graph);
    graph.stream_filter.input.indexed = &image;
    graph.stream_filter.output.receipt = &receipt;
    graph.stream_filter.flags = run.rows_ready != NULL
        ? SIXEL_FILTER_FLAG_PIPELINED : 0;
    status = sixel_filter_run(&graph.stream_filter, dither->allocator, logger);
    if (graph.applied) {
        ++dither->apply_count;
        dither->last_apply_status = graph.apply_status;
        if (graph.apply_status == SIXEL_OK) ++dither->apply_success_count;
    }
    if (status != SIXEL_OK) goto end;
    if (session != NULL) {
        (void)sixel_filter_init(&graph.commit_filter, "retained-commit",
            SIXEL_FILTER_KIND_RETAINED_COMMIT, sixel_indexed_commit_filter,
            NULL, &graph);
        graph.commit_filter.input.indexed = &image;
        graph.commit_filter.input.retained = &read;
        graph.commit_filter.input.receipt = &receipt;
        status = sixel_filter_run(&graph.commit_filter, dither->allocator,
            logger);
        if (status != SIXEL_OK) goto end;
        session->update = update;
        update = NULL;
    }
    ++output->indexed_count;
end:
    if (clear) {
        dither->gpu_policy = saved_gpu_policy;
    }
    if (graph.consumed && output->core != NULL) {
        (void)output->core->vtbl->abort(output->core);
    }
    if (graph.opened) (void)output->writer->vtbl->abort_image(output->writer);
    sixel_retained_read_unref(read);
    sixel_retained_update_unref(update);
    sixel_stream_receipt_unref(receipt);
    free(resident_body.bytes);
    sixel_indexed_frame_unref(image);
    if (emit_started > 0 && status == SIXEL_OK) {
        prepared->stages.emit_seconds = sixel_timer_monotonic() - emit_started;
        prepared->stages.valid |= SIXEL_PLAYBACK_STAGE_EMIT;
    }
    if (rgbf32) retained_device->vtbl->unref(retained_device);
    sixel_output_dispose_deferred(&local);
    dither->pipeline_logger = saved_logger;
    if (saved_logger == NULL) sixel_timeline_logger_unref(logger);
    return status;
}
