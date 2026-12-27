/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2021-2026 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2019 Hayaki Saito
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of
 * this software and associated documentation files (the "Software"), to deal in
 * the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
 * FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
 * IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if !defined(_POSIX_C_SOURCE)
# define _POSIX_C_SOURCE 200809L
#endif

/* STDC_HEADERS */
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include <float.h>

# if HAVE_STRING_H
#include <string.h>
#endif  /* HAVE_STRING_H */
#if HAVE_UNISTD_H
# include <unistd.h>
#elif HAVE_SYS_UNISTD_H
# include <sys/unistd.h>
#endif  /* HAVE_SYS_UNISTD_H */
#if SIXEL_HAVE_ENCODER_SIGINT_SYNC
# include <signal.h>
#endif
#if HAVE_SYS_TYPES_H
# include <sys/types.h>
#endif  /* HAVE_SYS_TYPES_H */
#if HAVE_INTTYPES_H
# include <inttypes.h>
#endif  /* HAVE_INTTYPES_H */
#if HAVE_LIMITS_H
# include <limits.h>
#endif  /* HAVE_LIMITS_H */
#if HAVE_ERRNO_H
# include <errno.h>
#endif  /* HAVE_ERRNO_H */
#if HAVE_SYS_STAT_H
# include <sys/stat.h>
#endif  /* HAVE_SYS_STAT_H */
#if !defined(S_ISDIR) && defined(S_IFMT) && defined(S_IFDIR)
# define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#endif  /* !S_ISDIR */
#if HAVE_SYS_TIME_H
# include <sys/time.h>
#elif HAVE_TIME_H
# include <time.h>
#endif  /* HAVE_SYS_TIME_H HAVE_TIME_H */
#if HAVE_SYS_IOCTL_H
# include <sys/ioctl.h>
#endif  /* HAVE_SYS_IOCTL_H */
#if HAVE_FCNTL_H
# include <fcntl.h>
#endif  /* HAVE_FCNTL_H */
#if HAVE_ERRNO_H
# include <errno.h>
#endif  /* HAVE_ERRNO_H */
#if HAVE_CTYPE_H
# include <ctype.h>
#endif  /* HAVE_CTYPE_H */
#if HAVE_LIMITS_H
# include <limits.h>
#endif  /* HAVE_LIMITS_H */

#include <sixel.h>
#include "loader.h"
#include "loader-common.h"
#include "loader-order-schema.h"
#include "lookup-policy.h"
#include "tty.h"
#include "encoder.h"
#include "refresh-spatial.h"
#include "encode-result.h"
#include "encoder-palette.h"
#include "encoder-palette-store.h"
#include "presentation.h"
#include "decoder.h"
#include "color-option.h"
#include "gamut.h"
#include "target-color.h"
#include "filter-gamut.h"
#include "filter-pipeline.h"
#include "frame.h"
#include "frame-normalize.h"
#include "frame-factory.h"
#include "encoder-core.h"
#include "output.h"
#include "output-factory.h"
#include "timeline-logger.h"
#include "options.h"
#include "options-registry.h"
#include "dither.h"
#include "dither-cost.h"
#include "dither-common-pipeline.h"
#include "dither-policy-private.h"
#include "palette.h"
#include "palette-bin-histogram.h"
#include "palette-heckbert.h"
#include "palette-heckbert-metal-float32.h"
#include "palette-kmeans-metal-float32.h"
#include "palette-kcenter.h"
#include "palette-kmeans.h"
#include "encoder-body-device.h"
#include "palette-resident.h"
#include "palette-kmedoids.h"
#include "palette-plan.h"
#include "sample-stream.h"
#include "status.h"
#include "palette-common-cover.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "pixelformat.h"
#include "colorspace.h"
#include "cms.h"
#include "pthread-once.h"
#include "clipboard.h"
#include "compat_stub.h"
#include "path.h"
#include "mapfile.h"
#include "drcs.h"
#include "filter.h"
#include "filter-clip.h"
#include "filter-colors.h"
#include "filter-palette-colors.h"
#include "filter-factory-palette-colors.h"
#include "filter-dither.h"
#include "filter-gradient.h"
#include "filter-final-merge.h"
#include "filter-factory.h"
#include "gpu-palette.h"
#include "dither-policy-lso2-metal-8bit.h"
#include "dither-policy-lso2-metal-float32.h"
#include "dither-policy-fs-metal-float32.h"
#include "dither-policy-fs-metal-8bit.h"
#include "dither-policy-atkinson-metal-8bit.h"
#include "dither-policy-atkinson-metal-float32.h"
#include "dither-policy-jajuni-metal-8bit.h"
#include "dither-policy-jajuni-metal-float32.h"
#include "dither-policy-stucki-metal-8bit.h"
#include "dither-policy-stucki-metal-float32.h"
#include "dither-policy-burkes-metal-8bit.h"
#include "dither-policy-burkes-metal-float32.h"
#include "dither-policy-sierra1-metal-8bit.h"
#include "dither-policy-sierra2-metal-8bit.h"
#include "dither-policy-sierra3-metal-8bit.h"
#include "dither-policy-sierra1-metal-float32.h"
#include "dither-policy-sierra2-metal-float32.h"
#include "dither-policy-sierra3-metal-float32.h"
#include "gpu-program.h"
#include "dither-policy-device.h"
#if defined(HAVE_METAL)
#include "retained-plane-device.h"
#include "dither-policy-none-metal-float32.h"
#include "gpu-retained-metal-float32.h"
#endif
#include "lookup-policy-5bit-metal-float32.h"
#include "lookup-policy-6bit-metal-float32.h"
#include "lookup-policy-certlut-metal-float32.h"
#include "lookup-policy-eytzinger-metal-float32.h"
#include "lookup-policy-vptree-metal-float32.h"
#include "lookup-policy-rbc-metal-float32.h"
#include "lookup-policy-mahalanobis-metal-float32.h"
#include "lookup-policy-delaunay-metal-float32.h"
#include "lookup-policy-fhedt-cpu-8bit.h"
#include "lookup-policy-fhedt-metal-float32.h"
#include "lookup-policy-gridlut-metal-float32.h"
#include "lookup-policy-blockcull-metal-float32.h"
#include "lookup-policy-device.h"
#include "lookup-policy-mahalanobis-metal-8bit.h"
#include "lookup-policy-rbc-metal-8bit.h"
#include "lookup-policy-vptree-metal-8bit.h"
#include "lookup-policy-certlut-metal-8bit.h"
#include "filter-palette.h"
#include "filter-fhedt.h"
#include "filter-vptree.h"
#include "filter-eytzinger.h"
#include "filter-resize.h"
#include "filter-sample.h"
#include "sleep.h"
#include "threading.h"
#include "planner.h"
#include "timer.h"
#include "planner-feedback.h"
#include "sixel_atomic.h"

#define SIXEL_ENCODER_SIGINT_SYNC_PID_ENVVAR \
    "LSO_TEST_SIGINT_NOTIFY_PID"
#define SIXEL_ENCODER_SIGINT_SYNC_EVENT_ENVVAR \
    "LSO_TEST_SIGINT_NOTIFY_EVENT"
#define SIXEL_ENCODER_SIGINT_SYNC_FD_ENVVAR \
    "LSO_TEST_SIGINT_NOTIFY_FD"
#define SIXEL_ENCODER_SIGINT_SYNC_EVENT_DISPATCH_START \
    "callback_dispatch_start"

typedef struct sixel_encoder_callback_scope {
    sixel_thread_identity_t thread;
    struct sixel_encoder_callback_scope *next;
} sixel_encoder_callback_scope_t;

/* This mutex protects admission only. Keeping it free during computation
 * lets normal callers announce priority without touching image state. */
static void
sixel_encoder_operation_lock(sixel_encoder_t *encoder)
{
    if (encoder->operation_initialized) {
        sixel_mutex_lock(&encoder->operation_mutex);
    }
}

static void
sixel_encoder_operation_unlock(sixel_encoder_t *encoder)
{
    if (encoder->operation_initialized) {
        sixel_mutex_unlock(&encoder->operation_mutex);
    }
}

SIXELSTATUS
sixel_encoder_operation_enter_reason(sixel_encoder_t *encoder, int kind,
                                     int *yield_reason)
{
    sixel_thread_identity_t caller;
    sixel_encoder_callback_scope_t *callback;
    int registered;
    int reserved;
    int reentrant;

    if (yield_reason != NULL) {
        *yield_reason = SIXEL_PROGRESSIVE_YIELD_NONE;
    }
    if (encoder == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    caller = sixel_thread_identity_current();
    sixel_encoder_operation_lock(encoder);
    reentrant = encoder->operation_active &&
        sixel_thread_identity_equal(encoder->operation_owner, caller);
    if (kind == SIXEL_ENCODER_OPERATION_NORMAL &&
            encoder->operation_playback &&
            sixel_thread_identity_equal(encoder->playback_owner, caller)) {
        reentrant = 1;
    }
    for (callback = encoder->active_callbacks; callback != NULL;
            callback = callback->next) {
        if (sixel_thread_identity_equal(callback->thread, caller)) {
            reentrant = 1;
        }
    }
    if (reentrant) {
        sixel_encoder_operation_unlock(encoder);
        sixel_helper_set_additional_message(
            "encoder callback must not reenter the active encoder.");
        return SIXEL_RUNTIME_ERROR;
    }
    if (kind != SIXEL_ENCODER_OPERATION_PLAYBACK &&
            encoder->playback_attached) {
        sixel_encoder_operation_unlock(encoder);
        sixel_helper_set_additional_message(
            "encoder is attached to a playback queue.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (kind == SIXEL_ENCODER_OPERATION_REPAIR &&
            (encoder->operation_active || encoder->operation_waiters != 0)) {
        if (yield_reason != NULL) {
            *yield_reason = encoder->operation_waiters != 0
                ? SIXEL_PROGRESSIVE_YIELD_UPDATE_PENDING
                : SIXEL_PROGRESSIVE_YIELD_BUSY;
        }
        sixel_encoder_operation_unlock(encoder);
        return SIXEL_FALSE;
    }
    registered = 0;
    for (;;) {
        reserved = kind == SIXEL_ENCODER_OPERATION_NORMAL &&
            encoder->operation_playback;
        if (!encoder->operation_active && !reserved) {
            break;
        }
        /* A setter queued behind a whole playback job is not a due frame.
         * Count only callers that can run at the next safe frame boundary. */
        if (reserved && registered) {
            --encoder->operation_waiters;
            registered = 0;
        } else if (!reserved && !registered) {
            if (encoder->operation_waiters == UINT_MAX) {
                sixel_encoder_operation_unlock(encoder);
                return SIXEL_RUNTIME_ERROR;
            }
            ++encoder->operation_waiters;
            registered = 1;
            sixel_cond_broadcast(&encoder->operation_cond);
        }
        sixel_cond_wait(&encoder->operation_cond, &encoder->operation_mutex);
    }
    if (registered) {
        --encoder->operation_waiters;
    }
    encoder->operation_owner = caller;
    encoder->operation_active = 1;
    encoder->operation_emitting = 0;
    sixel_encoder_operation_unlock(encoder);
    return SIXEL_OK;
}

/* Ordinary callers need only status; repair also reports why admission was
 * declined, captured under the same short lock as the admission decision. */
SIXELSTATUS
sixel_encoder_operation_enter(sixel_encoder_t *encoder, int kind)
{
    return sixel_encoder_operation_enter_reason(encoder, kind, NULL);
}

void
sixel_encoder_operation_leave(sixel_encoder_t *encoder)
{
    sixel_encoder_operation_lock(encoder);
    encoder->operation_active = 0;
    encoder->operation_emitting = 0;
    if (encoder->operation_initialized) {
        sixel_cond_broadcast(&encoder->operation_cond);
    }
    sixel_encoder_operation_unlock(encoder);
}

int
sixel_encoder_operation_pending(sixel_encoder_t *encoder)
{
    int pending;

    sixel_encoder_operation_lock(encoder);
    pending = encoder->operation_waiters != 0;
    sixel_encoder_operation_unlock(encoder);
    return pending;
}

int
sixel_encoder_operation_admit_output(sixel_encoder_t *encoder)
{
    int admitted;

    sixel_encoder_operation_lock(encoder);
    admitted = encoder->operation_active &&
        encoder->operation_waiters == 0;
    if (admitted) {
        /* After this point later normal operations wait for a whole packet
         * and its retained-history commit, even when cancellation arrives. */
        encoder->operation_emitting = 1;
    }
    sixel_encoder_operation_unlock(encoder);
    return admitted;
}

static void
sixel_encoder_revision_advance(sixel_encoder_t *encoder, uint64_t *revision)
{
    /* Never let an old binding become current through integer wraparound. */
    if (*revision == UINT64_MAX) {
        encoder->revision_exhausted = 1;
    } else {
        ++*revision;
    }
}

static SIXELSTATUS
sixel_encoder_apply_gpu_policy_argument(sixel_encoder_t *encoder,
                                        char const *value,
                                        char *diagnostic,
                                        size_t diagnostic_size);
static SIXELSTATUS
sixel_encoder_apply_registered_policy_argument(
    sixel_encoder_t *encoder,
    sixel_option_schema_id_t option_id,
    char const *value,
    int *policy,
    int *override,
    char *diagnostic,
    size_t diagnostic_size);

#if defined(__EMSCRIPTEN__) && HAVE_MKSTEMP
# define SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING 1
#else
# define SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING 0
#endif

#if defined(_MSC_VER)
# define SIXEL_ENCODER_OVERRIDE_TLS_AVAILABLE 1
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L \
    && !defined(__PCC__)
# define SIXEL_ENCODER_OVERRIDE_TLS_AVAILABLE 1
#elif (defined(__GNUC__) || defined(__clang__)) && !defined(__PCC__)
# define SIXEL_ENCODER_OVERRIDE_TLS_AVAILABLE 1
#else
# define SIXEL_ENCODER_OVERRIDE_TLS_AVAILABLE 0
#endif

#if SIXEL_ENABLE_THREADS && !SIXEL_ENCODER_OVERRIDE_TLS_AVAILABLE
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
#  if !defined(UNICODE)
#   define UNICODE
#  endif
#  if !defined(_UNICODE)
#   define _UNICODE
#  endif
#  if !defined(WIN32_LEAN_AND_MEAN)
#   define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
static CRITICAL_SECTION sixel_encoder_quantize_override_mutex;
static INIT_ONCE sixel_encoder_quantize_override_once
    = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK
sixel_encoder_quantize_override_lock_init_once(PINIT_ONCE once,
                                               PVOID parameter,
                                               PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;

    InitializeCriticalSection(&sixel_encoder_quantize_override_mutex);
    return TRUE;
}
# else
#  include <pthread.h>
/*
 * Use runtime initialization so Cosmopolitan/pcc builds avoid warnings from
 * partial pthread struct initializers.
 */
static pthread_mutex_t sixel_encoder_quantize_override_mutex;
SIXEL_PTHREAD_ONCE_DECLARE(sixel_encoder_quantize_override_mutex_once);
static int sixel_encoder_quantize_override_mutex_ready = 0;

static void
sixel_encoder_quantize_override_lock_init_once(void)
{
    int rc;

    rc = pthread_mutex_init(&sixel_encoder_quantize_override_mutex, NULL);
    if (rc == 0) {
        sixel_encoder_quantize_override_mutex_ready = 1;
    }
}
# endif

/*
 * Quantize overrides are stored in TLS variables inside the palette backends.
 * Compilers without TLS support collapse those into process globals, so
 * concurrent encodes would otherwise race while one thread updates temporary
 * overrides for another thread's palette build.
 */
static int
sixel_encoder_quantize_override_lock_acquire(void)
{
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
    BOOL initialized;

    initialized = InitOnceExecuteOnce(
        &sixel_encoder_quantize_override_once,
        sixel_encoder_quantize_override_lock_init_once,
        NULL,
        NULL);
    if (!initialized) {
        return 0;
    }
    EnterCriticalSection(&sixel_encoder_quantize_override_mutex);
    return 1;
# else
    int rc;
    int once_status;

    once_status = pthread_once(&sixel_encoder_quantize_override_mutex_once,
                               sixel_encoder_quantize_override_lock_init_once);
    if (once_status != 0 || !sixel_encoder_quantize_override_mutex_ready) {
        return 0;
    }

    rc = pthread_mutex_lock(&sixel_encoder_quantize_override_mutex);
    if (rc != 0) {
        return 0;
    }
    return 1;
# endif
}

static void
sixel_encoder_quantize_override_lock_release(int acquired)
{
    if (acquired == 0) {
        return;
    }
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
    LeaveCriticalSection(&sixel_encoder_quantize_override_mutex);
# else
    if (!sixel_encoder_quantize_override_mutex_ready) {
        return;
    }
    (void)pthread_mutex_unlock(&sixel_encoder_quantize_override_mutex);
# endif
}
#else
static int
sixel_encoder_quantize_override_lock_acquire(void)
{
    return 0;
}

static void
sixel_encoder_quantize_override_lock_release(int acquired)
{
    (void)acquired;
}
#endif

static void clipboard_select_format(char *dest,
                                    size_t dest_size,
                                    char const *format,
                                    char const *fallback);
static SIXELSTATUS clipboard_create_spool(sixel_allocator_t *allocator,
                                          char const *prefix,
                                          char **path_out,
                                          int *fd_out);
static SIXELSTATUS clipboard_write_file(char const *path,
                                        unsigned char const *data,
                                        size_t size);
static SIXELSTATUS clipboard_read_file(char const *path,
                                       unsigned char **data,
                                       size_t *size);
static SIXELSTATUS sixel_palette_request_build(
    sixel_palette_build_request_t const *request, sixel_frame_t *frame,
    sixel_dither_t **dither, sixel_palette_frame_state_t *palette_state,
    sixel_timeline_logger_t *logger);
static SIXELSTATUS sixel_encoder_apply_lut_filter(sixel_dither_t *dither,
    int consumer_pixelformat, sixel_timeline_logger_t *logger,
    sixel_lookup_policy_interface_t *reuse);
static int sixel_encoder_pixelformat_has_alpha(int pixelformat);
static int sixel_encoder_resolve_transparent_policy(
    sixel_encoder_t const *encoder);
static int sixel_encoder_transparent_offset_enabled(
    sixel_encoder_t const *encoder);
static void sixel_encoder_begin_loader_transparent_policy(
    sixel_encoder_t const *encoder);
static void sixel_encoder_end_loader_transparent_policy(
    sixel_encoder_t const *encoder);
static SIXELSTATUS sixel_encoder_set_output_transparent_policy(
    sixel_output_t *output,
    int transparent_policy);
static SIXELSTATUS sixel_encoder_set_output_transparent_offset(
    sixel_output_t *output,
    int left,
    int top);
static SIXELSTATUS sixel_encoder_set_output_gpu_body_threshold(
    sixel_output_t *output,
    sixel_encoder_t const *encoder);
static SIXELSTATUS sixel_encoder_validate_alpha_feature_policy(
    sixel_encoder_t const *encoder);
static int sixel_encoder_frame_has_transparent_mask(
    sixel_frame_t const *frame);
static int sixel_encoder_frame_preserves_alpha_key(
    sixel_frame_t const *frame);
static int sixel_encoder_frame_get_transparent_mask_pixels(
    sixel_frame_t const *frame,
    size_t *pixel_count_out);
static int sixel_encoder_6delta_reserves_alpha_key(
    sixel_encoder_t const *encoder);
static SIXELSTATUS sixel_encoder_bind_transparent_mask(
    sixel_encoder_t *encoder,
    sixel_dither_t *dither,
    sixel_frame_t const *frame);
static SIXELSTATUS sixel_encoder_update_accumulation_from_frame(
    sixel_encoder_t *encoder,
    sixel_frame_t const *frame,
    sixel_dither_t *dither);
static SIXELSTATUS sixel_encoder_promote_pal8_transparent_for_geometry(
    sixel_encoder_t *encoder,
    sixel_frame_t *frame);

/* Queue storage; playback admission may hold more frames than the loader,
 * whose depth comes from the threading policy's load_depth key. */
#define SIXEL_ENCODER_FRAME_PIPELINE_SLOTS SIXEL_PLAYBACK_CAPACITY_MAX
#define SIXEL_TRACE_TOPIC_ENCODE_HANDOFF "encode_handoff"

typedef enum sixel_encoder_handoff_mode {
    SIXEL_ENCODER_HANDOFF_UNDECIDED = 0,
    SIXEL_ENCODER_HANDOFF_SERIAL = 1,
    SIXEL_ENCODER_HANDOFF_PIPELINE = 2
} sixel_encoder_handoff_mode_t;

typedef enum sixel_encoder_handoff_trace_reason {
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE = 0,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_CALLBACK_CANCEL,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_PLANNER_DISALLOW,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_THREAD_CREATE_FAILED,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_BEFORE_LOCK,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_PREWAIT,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_WAIT,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_CLONE_FAILED,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR,
    SIXEL_ENCODER_HANDOFF_TRACE_REASON_FINISH_CANCEL
} sixel_encoder_handoff_trace_reason_t;

typedef enum sixel_encoder_handoff_trace_event {
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENTER = 0,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_PLANNER,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_HANDOFF_DECIDE,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_DISPATCH_START,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENQUEUE_REQUEST,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENQUEUE_RESULT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_SERIAL_START,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_SERIAL_RESULT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_PIPELINE_STOP,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_BY_REF,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_CLONE_FAILED,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_WAIT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_ABORT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_OK,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_START,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_WAIT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_BREAK,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_POP,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_CLONE_FALLBACK_ENABLED,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_ENCODED,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_EXIT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_BEGIN,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_JOIN_WAIT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_JOIN_DONE,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_END,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_LOADER_RESULT,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_PIPELINE_FINISH_BEGIN,
    SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_PIPELINE_FINISH_END
} sixel_encoder_handoff_trace_event_t;

typedef enum sixel_palette_job_failure_stage {
    SIXEL_PALETTE_JOB_FAILURE_NONE = 0,
    SIXEL_PALETTE_JOB_FAILURE_INIT,
    SIXEL_PALETTE_JOB_FAILURE_SAMPLE,
    SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE,
    SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT,
    SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD,
    SIXEL_PALETTE_JOB_FAILURE_WORKER_POST_BUILD,
    SIXEL_PALETTE_JOB_FAILURE_LOOKUP
} sixel_palette_job_failure_stage_t;

/* Frozen generated-palette inputs. No live planner, cache, capture or
 * retained-plane pointer can cross this boundary. Owned endpoints survive
 * encoder reconfiguration and destruction. Attempt state is separate. */
struct sixel_palette_build_request {
    sixel_allocator_t *allocator;
    sixel_gamut_t *gamut_mapper;
    /* Owned gamut aim evaluator; NULL keeps the mapped samples. */
    sixel_target_color_t *target_color;
    sixel_color_def_t *output_icc;
    unsigned char const *bgcolor;
    unsigned char background[3];
    int capacity;
    unsigned int reserved_palette_count;
    unsigned char reserved_palette[SIXEL_PALETTE_MAX * 3];
    int delta_alpha_key;
    int native_palette;
    int native_candidate;
    int icc_workspace;
    int from_map_image;
    int consumer_pixelformat;
    int output_palette_type;
    int source_alpha_key;
    int shared_masked_kmeans;
    uint64_t configuration_revision;
    sixel_palette_frame_state_t initial_state;
    sixel_palette_quantizer_selection_t quantizer;
    sixel_color_geometry_t const *working;
    sixel_color_geometry_t const *clustering;
    sixel_color_def_t *clustering_icc;
    sixel_color_def_t *linear_srgb;
    int cover_policy;
    int cover_policy_grow;
    int cover_policy_grow_override;
    int cover_policy_mode;
    int cover_policy_mode_override;
    int cover_policy_override;
    int final_merge_mode;
    int force_palette;
    size_t gpu_palette_threshold;
    int gpu_policy;
    int gpu_apply_policy;
#if defined(HAVE_METAL)
    void *metal_heckbert_input;
    sixel_filter_sample_grid_t metal_heckbert_grid;
#endif
    int gpu_heckbert_samples;
    int heckbert_cut;
    int heckbert_cut_override;
    int heckbert_order;
    int heckbert_order_override;
    double heckbert_weights[3];
    int heckbert_weights_override;
    int lut_policy;
    int lut_policy_fhedt_first_touch;
    int lut_policy_fhedt_first_touch_override;
    int lut_policy_fhedt_refine;
    int lut_policy_fhedt_refine_override;
    int lut_policy_fhedt_resolution;
    int lut_policy_fhedt_resolution_override;
    int lut_policy_fhedt_shared;
    int lut_policy_fhedt_shared_override;
    unsigned int lut_policy_fhedt_tile_depth;
    int lut_policy_fhedt_tile_depth_override;
    unsigned int lut_policy_fhedt_tile_xy;
    int lut_policy_fhedt_tile_xy_override;
    int lut_policy_fhedt_use_cache;
    int lut_policy_fhedt_use_cache_override;
    int lut_policy_fhedt_use_dist2;
    int lut_policy_fhedt_use_dist2_override;
    double lut_policy_fhedt_weights[3];
    int lut_policy_fhedt_weights_override;
    int lut_policy_override;
    int lut_policy_packing;
    int lut_policy_packing_override;
    int lut_policy_shared_instance;
    int lut_policy_shared_instance_override;
    double merge_policy_channel_factor_l;
    int merge_policy_channel_factor_l_override;
    unsigned int merge_policy_lloyd;
    int merge_policy_lloyd_override;
    int merge_policy_override;
    double merge_policy_oversplit;
    int merge_policy_oversplit_override;
    int method_for_diffuse;
    int method_for_largest;
    int method_for_largest_override;
    int method_for_rep;
    int output_color_definition;
    int output_colorspace;
    int precision_requested;
    int apply_8bit;
    int prefer_float32;
    int quality_mode;
    int quantize_model;
    int quantize_model_heckbert_profile;
    int quantize_model_kcenter_algo;
    int quantize_model_kcenter_algo_override;
    unsigned int quantize_model_kcenter_auto_fft_threshold;
    int quantize_model_kcenter_auto_fft_threshold_override;
    int quantize_model_kcenter_auto_policy;
    int quantize_model_kcenter_auto_policy_override;
    int quantize_model_kcenter_budget_policy;
    int quantize_model_kcenter_budget_policy_override;
    double quantize_model_kcenter_budget_scale;
    int quantize_model_kcenter_budget_scale_override;
    int quantize_model_kcenter_candidate_policy;
    int quantize_model_kcenter_candidate_policy_override;
    unsigned int quantize_model_kcenter_histbits;
    int quantize_model_kcenter_histbits_override;
    unsigned int quantize_model_kcenter_init_seeds;
    int quantize_model_kcenter_init_seeds_override;
    unsigned int quantize_model_kcenter_iter;
    int quantize_model_kcenter_iter_override;
    unsigned int quantize_model_kcenter_point_budget;
    int quantize_model_kcenter_point_budget_override;
    int quantize_model_kcenter_profile;
    int quantize_model_kcenter_profile_override;
    double quantize_model_kcenter_prune_mass;
    int quantize_model_kcenter_prune_mass_override;
    unsigned int quantize_model_kcenter_rare_keep;
    int quantize_model_kcenter_rare_keep_override;
    unsigned int quantize_model_kcenter_restarts;
    int quantize_model_kcenter_restarts_override;
    unsigned int quantize_model_kcenter_seed;
    int quantize_model_kcenter_seed_override;
    int quantize_model_kcenter_space_policy;
    int quantize_model_kcenter_space_policy_override;
    double quantize_model_kcenter_swap_min_gain;
    int quantize_model_kcenter_swap_min_gain_override;
    unsigned int quantize_model_kcenter_swap_patience;
    int quantize_model_kcenter_swap_patience_override;
    unsigned int quantize_model_kcenter_swap_topk;
    int quantize_model_kcenter_swap_topk_override;
    int quantize_model_kcenter_swap_update;
    int quantize_model_kcenter_swap_update_override;
    int quantize_model_kmeans_backend;
    int quantize_model_kmeans_backend_override;
    unsigned int quantize_model_kmeans_binbits;
    int quantize_model_kmeans_binbits_override;
    unsigned int quantize_model_kmeans_feedback_interval;
    int quantize_model_kmeans_feedback_interval_override;
    int quantize_model_kmeans_feedback_mode;
    int quantize_model_kmeans_feedback_override;
    unsigned int quantize_model_kmeans_feedback_slots;
    int quantize_model_kmeans_feedback_slots_override;
    int quantize_model_kmeans_init_override;
    int quantize_model_kmeans_init_type;
    unsigned int quantize_model_kmeans_iter;
    unsigned int quantize_model_kmeans_iter_max;
    int quantize_model_kmeans_iter_max_override;
    int quantize_model_kmeans_iter_override;
    int quantize_model_kmeans_mapping_mode;
    int quantize_model_kmeans_mapping_override;
    unsigned int quantize_model_kmeans_miniter;
    int quantize_model_kmeans_miniter_override;
    unsigned int quantize_model_kmeans_polish_iter;
    int quantize_model_kmeans_polish_iter_override;
    int quantize_model_kmeans_prune_override;
    int quantize_model_kmeans_prune_policy;
    unsigned int quantize_model_kmeans_restarts;
    int quantize_model_kmeans_restarts_override;
    unsigned int quantize_model_kmeans_seed;
    int quantize_model_kmeans_seed_override;
    int quantize_model_kmeans_softdist_mode;
    int quantize_model_kmeans_softdist_override;
    double quantize_model_kmeans_threshold;
    int quantize_model_kmeans_threshold_override;
    int quantize_model_kmedoids_algo;
    int quantize_model_kmedoids_algo_override;
    int quantize_model_kmedoids_auction;
    int quantize_model_kmedoids_auction_override;
    unsigned int quantize_model_kmedoids_auction_shortlist;
    int quantize_model_kmedoids_auction_shortlist_override;
    unsigned int quantize_model_kmedoids_bandit_batch;
    int quantize_model_kmedoids_bandit_batch_override;
    unsigned int quantize_model_kmedoids_bandit_candidates;
    int quantize_model_kmedoids_bandit_candidates_override;
    unsigned int quantize_model_kmedoids_bandit_iter;
    int quantize_model_kmedoids_bandit_iter_override;
    unsigned int quantize_model_kmedoids_clara_sample;
    int quantize_model_kmedoids_clara_sample_override;
    unsigned int quantize_model_kmedoids_clara_trials;
    int quantize_model_kmedoids_clara_trials_override;
    unsigned int quantize_model_kmedoids_clarans_local;
    int quantize_model_kmedoids_clarans_local_override;
    unsigned int quantize_model_kmedoids_clarans_neighbors;
    int quantize_model_kmedoids_clarans_neighbors_override;
    unsigned int quantize_model_kmedoids_histbits;
    int quantize_model_kmedoids_histbits_override;
    unsigned int quantize_model_kmedoids_iter;
    int quantize_model_kmedoids_iter_override;
    unsigned int palette_range_strength;
    int palette_range_strength_override;
    unsigned int quantize_model_kmedoids_point_budget;
    int quantize_model_kmedoids_point_budget_override;
    double quantize_model_kmedoids_prune_mass;
    int quantize_model_kmedoids_prune_mass_override;
    unsigned int quantize_model_kmedoids_rare_keep;
    int quantize_model_kmedoids_rare_keep_override;
    unsigned int quantize_model_kmedoids_sample;
    int quantize_model_kmedoids_sample_override;
    unsigned int quantize_model_kmedoids_seed;
    int quantize_model_kmedoids_seed_override;
    int snap_policy;
    double snap_policy_approach_rate;
    int snap_policy_approach_rate_override;
    double snap_policy_channel_factor_l;
    int snap_policy_channel_factor_l_override;
    int snap_policy_grid;
    int snap_policy_grid_override;
    int snap_policy_override;
    int snap_policy_timing;
    int snap_policy_timing_override;
};

/* The completed builder is never applied or mutated. Its FHEDT wrapper and
 * borrowed byte palette stay alive together. References protect lifetime;
 * the session owner is responsible for synchronized publication. */
struct sixel_palette_snapshot {
    sixel_atomic_u32_t ref;
    sixel_dither_t *built;
    sixel_color_def_t *output_icc;
    sixel_palette_snapshot_profile_t profile;
    int icc_workspace;
};

typedef struct sixel_palette_async_job {
    struct sixel_encoder_palette_test_hooks const *test_hooks;
    sixel_threading_snapshot_t policy;
    sixel_thread_t thread;
    sixel_mutex_t mutex;
    sixel_cond_t cond;
    sixel_palette_build_request_t *request;
    sixel_timeline_logger_t *logger;
    sixel_sample_stream_t samples;
    sixel_allocator_t *allocator;
    sixel_palette_frame_state_t state;
    sixel_dither_t *dither;
    SIXELSTATUS status;
    sixel_status_message_t message;
    int threads;
    int frame_no;
    int loop_no;
    int multiframe;
    sixel_palette_job_failure_stage_t requested_failure_stage;
    sixel_palette_job_failure_stage_t failure_stage;
    int started;
    int finished;
    int measure_completion;
    double completed_at;
    double build_seconds;
} sixel_palette_async_job_t;

/* Return the palette reservation only after its child pools and native
 * thread have exited. The main pre-plan polls at conversion chunk boundaries;
 * palette work never waits for conversion and keeps its entire reservation. */
static int
sixel_encoder_palette_job_reclaim(void *context)
{
    sixel_palette_async_job_t *job;
    int finished;

    job = (sixel_palette_async_job_t *)context;
    sixel_mutex_lock(&job->mutex);
    finished = job->finished;
    sixel_mutex_unlock(&job->mutex);
    if (!finished) {
        return 0;
    }
    sixel_thread_join(&job->thread);
    sixel_timeline_logger_logf(job->logger, "controller", "palette",
        "budget-return", -1, -1, 0, 0, 0, 0,
        "threads=%d", job->threads);
    return 1;
}

static char const *
sixel_palette_job_failure_stage_name(
    sixel_palette_job_failure_stage_t stage)
{
    switch (stage) {
    case SIXEL_PALETTE_JOB_FAILURE_INIT:
        return "init";
    case SIXEL_PALETTE_JOB_FAILURE_SAMPLE:
        return "sample";
    case SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE:
        return "thread-create";
    case SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT:
        return "worker-convert";
    case SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD:
        return "worker-build";
    case SIXEL_PALETTE_JOB_FAILURE_WORKER_POST_BUILD:
        return "worker-post-build";
    case SIXEL_PALETTE_JOB_FAILURE_LOOKUP:
        return "lookup";
    case SIXEL_PALETTE_JOB_FAILURE_NONE:
    default:
        return "none";
    }
}

static void
sixel_encoder_trace_palette_fallback(
    sixel_palette_job_failure_stage_t stage,
    char const *action,
    SIXELSTATUS cause,
    SIXELSTATUS result)
{
    if (stage == SIXEL_PALETTE_JOB_FAILURE_NONE || action == NULL) {
        return;
    }
    sixel_trace_topic_message(
        "palette_contract",
        "LSXPFB1|stage=%s|action=%s|cause=%d|rc=%d",
        sixel_palette_job_failure_stage_name(stage),
        action,
        cause,
        result);
}

static char const *
sixel_palette_sampling_policy_name(int policy)
{
    switch (policy) {
    case SIXEL_PALETTE_SAMPLING_AUTO:
        return "auto";
    case SIXEL_PALETTE_SAMPLING_FULL_FRAME:
        return "full-frame";
    case SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID:
        return "adaptive-grid";
    case SIXEL_PALETTE_POLICY_VALUE_UNSET:
    default:
        return "unset";
    }
}

static char const *
sixel_palette_sampling_source_name(sixel_palette_sampling_source_t source)
{
    switch (source) {
    case SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME:
        return "loaded-frame";
    case SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME:
        return "preprocessed-frame";
    case SIXEL_PALETTE_SAMPLING_SOURCE_NONE:
    default:
        return "none";
    }
}

static char const *
sixel_palette_binning_policy_name(int policy)
{
    switch ((sixel_palette_binning_policy_t)policy) {
    case SIXEL_PALETTE_BINNING_AUTO:
        return "auto";
    case SIXEL_PALETTE_BINNING_NONE:
        return "none";
    case SIXEL_PALETTE_BINNING_EXACT:
        return "exact";
    case SIXEL_PALETTE_BINNING_HARD:
        return "hard";
    case SIXEL_PALETTE_BINNING_SOFT:
        return "soft";
    default:
        return "unset";
    }
}

static SIXELSTATUS
sixel_encoder_resolve_requested_binning(
    sixel_encoder_t const *encoder,
    sixel_palette_binning_policy_t *policy,
    sixel_palette_policy_origin_t *origin)
{
    if (encoder == NULL || policy == NULL || origin == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->palette_binning_override != 0) {
        *policy = (sixel_palette_binning_policy_t)
            encoder->palette_binning_policy;
        *origin = (sixel_palette_policy_origin_t)
            encoder->palette_binning_origin;
    } else {
        *policy = SIXEL_PALETTE_BINNING_AUTO;
        *origin = SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT;
    }
    return SIXEL_OK;
}

static char const *
sixel_palette_policy_origin_name(sixel_palette_policy_origin_t origin)
{
    switch (origin) {
    case SIXEL_PALETTE_POLICY_ORIGIN_AUTO:
        return "auto";
    case SIXEL_PALETTE_POLICY_ORIGIN_ENVIRONMENT:
        return "environment";
    case SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT:
        return "explicit";
    case SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT:
    default:
        return "default";
    }
}

static char const *
sixel_palette_policy_phase_name(sixel_palette_policy_phase_t phase)
{
    switch (phase) {
    case SIXEL_PALETTE_POLICY_RESOLVED:
        return "resolved";
    case SIXEL_PALETTE_POLICY_EXECUTED:
        return "executed";
    case SIXEL_PALETTE_POLICY_BYPASSED:
        return "bypassed";
    case SIXEL_PALETTE_POLICY_UNRESOLVED:
    default:
        return "unresolved";
    }
}

static char const *
sixel_palette_resolution_reason_name(
    sixel_palette_resolution_reason_t reason)
{
    switch (reason) {
    case SIXEL_PALETTE_RESOLUTION_EXPLICIT:
        return "explicit";
    case SIXEL_PALETTE_RESOLUTION_LEGACY_COMPAT:
        return "legacy-compat";
    case SIXEL_PALETTE_RESOLUTION_INPUT_METADATA:
        return "input-metadata";
    case SIXEL_PALETTE_RESOLUTION_SAMPLE_METADATA:
        return "sample-metadata";
    case SIXEL_PALETTE_RESOLUTION_QUANTIZER_CAPABILITY:
        return "quantizer-capability";
    case SIXEL_PALETTE_RESOLUTION_SAMPLING_DEFAULT:
        return "sampling-default";
    case SIXEL_PALETTE_RESOLUTION_RESOURCE_PROFILE:
        return "resource-profile";
    case SIXEL_PALETTE_RESOLUTION_FALLBACK:
        return "fallback";
    case SIXEL_PALETTE_RESOLUTION_NOT_APPLICABLE:
        return "not-applicable";
    case SIXEL_PALETTE_RESOLUTION_NONE:
    default:
        return "none";
    }
}

static void
sixel_encoder_trace_sampling_plan(
    sixel_palette_frame_state_t const *state,
    sixel_encoding_planner_t const *planner,
    int palette_job_ready)
{
    sixel_palette_policy_resolution_t const *sampling;
    int total_threads;
    int heavy_ops;
    int allow_async;

    if (state == NULL) {
        return;
    }
    sampling = &state->sampling;
    total_threads = planner != NULL ? planner->total_threads : 0;
    heavy_ops = planner != NULL ? planner->heavy_ops : 0;
    allow_async = planner != NULL ? planner->allow_palette_async : 0;
    sixel_trace_topic_message(
        "palette_contract",
        "LSXSPL1|requested=%s|effective=%s|source=%s|origin=%s|"
        "phase=%s|reason=%s|threads=%d|heavy=%d|budget_async=%d|"
        "job_ready=%d",
        sixel_palette_sampling_policy_name(sampling->requested),
        sixel_palette_sampling_policy_name(sampling->effective),
        sixel_palette_sampling_source_name(state->sampling_source),
        sixel_palette_policy_origin_name(sampling->origin),
        sixel_palette_policy_phase_name(sampling->phase),
        sixel_palette_resolution_reason_name(sampling->reason),
        total_threads,
        heavy_ops,
        allow_async,
        palette_job_ready != 0);
}

static void
sixel_encoder_trace_palette_plan(
    sixel_palette_frame_state_t const *state)
{
    sixel_palette_policy_resolution_t const *quantizer;
    sixel_palette_policy_resolution_t const *binning;

    if (state == NULL) {
        return;
    }
    quantizer = &state->quantizer;
    binning = &state->binning.policy;
    sixel_trace_topic_message(
        "palette_contract",
        "LSXBPS1|quantizer_requested=%d|quantizer_effective=%d|"
        "quantizer_origin=%s|quantizer_phase=%s|quantizer_reason=%s|"
        "binning_requested=%s|binning_effective=%s|binning_origin=%s|"
        "binning_phase=%s|binning_reason=%s|points=%" SIXEL_PRI_SIZE "|"
        "quantizer_retries=%u",
        quantizer->requested,
        quantizer->effective,
        sixel_palette_policy_origin_name(quantizer->origin),
        sixel_palette_policy_phase_name(quantizer->phase),
        sixel_palette_resolution_reason_name(quantizer->reason),
        sixel_palette_binning_policy_name(binning->requested),
        sixel_palette_binning_policy_name(binning->effective),
        sixel_palette_policy_origin_name(binning->origin),
        sixel_palette_policy_phase_name(binning->phase),
        sixel_palette_resolution_reason_name(binning->reason),
        SIXEL_PRINTF_SIZE(state->binning.source_point_count),
        state->quantizer_retry_count);
}

typedef struct sixel_palette_builder_context {
    sixel_encoder_t *encoder;
    sixel_palette_frame_state_t *palette_state;
    sixel_frame_t *metal_work;
    int allow_cache;
} sixel_palette_builder_context_t;

typedef struct sixel_encoder_frame_handoff_meta {
    int frame_no;
    int loop_no;
    int delay;
    int multiframe;
    int needs_preplan_clone;
    /* Session order, independent of loader frame/loop numbers. */
    uint64_t sequence;
    uint64_t palette_sequence;
    uint64_t user_tag;
    sixel_palette_source_t palette_source;
    int option_flags;
    int origin_x;
    int origin_y;
    unsigned int threshold_limit;
    double admitted_at;
    double started_at;
    sixel_playback_stage_sample_t stages;
    sixel_playback_pipeline_sample_t pipeline_sample;
    size_t painted_pixels;
    int refinement_needed;
    uint64_t stage_revision;
    int stage_geometry[6]; /* width, height, plane width/height, origin x/y */
    int cancelled;              /* complete with SIXEL_INTERRUPTED unencoded */
} sixel_encoder_frame_handoff_meta_t;

typedef struct sixel_encoder_frame_pipeline {
    sixel_threading_snapshot_t policy;
    sixel_palette_store_t *palette_store;
    int independent; /* Private controller owns history and stage records. */
    /* Stack controller lifetime is protected by mutex. */
    struct sixel_playback_independent *queue_controller;
    sixel_palette_scheduler_t palette_scheduler;
    sixel_planner_palette_t palette_auto;
    double auto_completed_at;
    double auto_emit_end;
    uint64_t next_sequence;
    sixel_thread_t thread;
    sixel_mutex_t mutex;
    sixel_cond_t cond;
    sixel_frame_t *queue[SIXEL_ENCODER_FRAME_PIPELINE_SLOTS];
    sixel_encoder_frame_handoff_meta_t
        queue_meta[SIXEL_ENCODER_FRAME_PIPELINE_SLOTS];
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_presentation_t *presentation;
    SIXELSTATUS worker_status;
    int queue_head;
    int queue_tail;
    int queue_count;
    int initialized;
    int started;
    int loader_done;
    int queue_limit;            /* frames the producer may queue */
    int worker_exited;
    struct sixel_playback *playback;    /* per-frame hooks, or NULL */
    sixel_encoder_handoff_mode_t handoff_mode;
} sixel_encoder_frame_pipeline_t;

typedef struct sixel_encoder_load_context {
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_encoding_planner_t *planner;
    sixel_allocator_t *allocator;
    int psd_trace_only;
    sixel_encoder_frame_pipeline_t frame_pipeline;
    sixel_presentation_t presentation;
} sixel_encoder_load_context_t;

static int
sixel_encoder_path_has_extension(char const *path, char const *extension)
{
    char const *basename;
    char const *dot;

    basename = NULL;
    dot = NULL;
    if (path == NULL || extension == NULL || extension[0] == '\0') {
        return 0;
    }

    basename = strrchr(path, '/');
#if defined(_WIN32)
    {
        char const *backslash;

        backslash = strrchr(path, '\\');
        if (backslash != NULL && (basename == NULL || backslash > basename)) {
            basename = backslash;
        }
    }
#endif
    if (basename == NULL) {
        basename = path;
    } else {
        ++basename;
    }
    if (basename[0] == '\0') {
        return 0;
    }

    dot = strrchr(basename, '.');
    if (dot == NULL) {
        return 0;
    }

    return sixel_compat_strcasecmp(dot + 1, extension) == 0;
}

static int
sixel_encoder_should_use_psd_trace_only(char const *path)
{
    if (path == NULL) {
        return 0;
    }
    if (!sixel_diagnostics_psd_trace_is_enabled()) {
        return 0;
    }
    if (!sixel_trace_topic_is_enabled("psd_decode")) {
        return 0;
    }
    return sixel_encoder_path_has_extension(path, "psd") ||
           sixel_encoder_path_has_extension(path, "psb");
}

static void
sixel_encoder_emit_contract_code(FILE *stream,
                                 int *first,
                                 char const *code)
{
    if (stream == NULL || first == NULL || code == NULL || code[0] == '\0') {
        return;
    }
    if (*first == 0) {
        fprintf(stream, ",");
    }
    fprintf(stream, "%s", code);
    *first = 0;
}

static void
sixel_encoder_update_diagnostic_dither(sixel_encoder_t *encoder,
                                       sixel_dither_t *dither)
{
    if (encoder == NULL) {
        return;
    }

    if (encoder->diagnostic_dither != NULL) {
        sixel_dither_unref((sixel_dither_t *)encoder->diagnostic_dither);
        encoder->diagnostic_dither = NULL;
    }
    if (dither != NULL) {
        encoder->diagnostic_dither = dither;
        sixel_dither_ref(dither);
    }
}

/* Construction policy must not remove a native CPU application route.
 * Resolve the encoder's persistent option, not another worker's TLS scope. */
static int
sixel_encoder_gpu_kmeans(sixel_encoder_t const *encoder)
{
    int backend;

    if (encoder->quantize_model != SIXEL_QUANTIZE_MODEL_KMEANS) {
        return 0;
    }
    backend = SIXEL_PALETTE_KMEANS_BACKEND_CPU;
    if (encoder->quantize_model_kmeans_backend_override) {
        backend = encoder->quantize_model_kmeans_backend;
    } else {
        (void)sixel_option_resolve_registered_int_binding(
            SIXEL_OPTION_SCHEMA_QUANTIZE_MODEL, "kmeans",
            SIXEL_SUBOPTION_BINDING_ID_2(quantize_model_kmeans_backend,
                quantize_model_kmeans_backend_override), &backend);
    }
    return backend != SIXEL_PALETTE_KMEANS_BACKEND_CPU;
}

#if defined(HAVE_METAL)
static int
sixel_encoder_workspace_metal_fhedt(sixel_encoder_t const *encoder)
{
    sixel_lookup_policy_prepare_request_t request;
    sixel_lookup_policy_configuration_t config;

    memset(&request, 0, sizeof(request));
    request.pixelformat = sixel_pixelformat_for_colorspace(
        encoder->working->space, 1);
    request.fhedt_resolution = encoder->lut_policy_fhedt_resolution;
    request.fhedt_resolution_override =
        encoder->lut_policy_fhedt_resolution_override;
    request.fhedt_refine = encoder->lut_policy_fhedt_refine;
    request.fhedt_refine_override = encoder->lut_policy_fhedt_refine_override;
    request.fhedt_use_dist2 = encoder->lut_policy_fhedt_use_dist2;
    request.fhedt_use_dist2_override =
        encoder->lut_policy_fhedt_use_dist2_override;
    request.fhedt_use_cache = encoder->lut_policy_fhedt_use_cache;
    request.fhedt_use_cache_override =
        encoder->lut_policy_fhedt_use_cache_override;
    memcpy(request.fhedt_weights, encoder->lut_policy_fhedt_weights,
        sizeof(request.fhedt_weights));
    request.fhedt_weights_override = encoder->lut_policy_fhedt_weights_override;
    return sixel_lookup_policy_fhedt_resolve_configuration(&request, &config)
        == SIXEL_OK && sixel_gpu_retained_metal_float32_workspace_fhedt(
            encoder->working->space, &config);
}
#endif

/* Full-frame Vulkan mapping consumes native coordinates after palette
 * construction. The clustering space need not be the working space. */
static int
sixel_encoder_vulkan_fp32_apply(sixel_encoder_t const *encoder)
{
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    return (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
            encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        encoder->precision_requested != SIXEL_OPTION_PRECISION_8BIT &&
        encoder->prefer_float32 && !encoder->gamut_mapper &&
        !encoder->working_icc && !encoder->clustering_icc &&
        !encoder->output_icc && (!encoder->sixdelta_enabled ||
            (encoder->playback_attached && !encoder->residual_enabled &&
             encoder->palette_type != SIXEL_PALETTETYPE_HLS)) &&
        encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
        encoder->output_colorspace == SIXEL_COLORSPACE_SRGB &&
        sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
            encoder->method_for_diffuse == SIXEL_DIFFUSE_AUTO ?
                SIXEL_DIFFUSE_FS : encoder->method_for_diffuse);
#else
    (void)encoder;
    return 0;
#endif
}

static int
sixel_encoder_workspace_metal_apply(sixel_encoder_t const *encoder)
{
#if defined(HAVE_METAL)
    /* Named workspaces promote AUTO to FP32. Retained updates require a
     * playback owner. Full frames use the same Metal palette provider. */
    if ((encoder->sixdelta_enabled && !encoder->playback_attached) ||
            (!encoder->sixdelta_enabled &&
             (encoder->ormode || encoder->fdrcs || encoder->fuse_macro ||
              encoder->macro_number >= 0 || encoder->output_is_png)) ||
            encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
            !encoder->prefer_float32 ||
            encoder->working_icc != NULL || encoder->clustering_icc != NULL ||
            encoder->output_icc != NULL ||
            encoder->residual_enabled || encoder->gamut_mapper != NULL ||
            encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY ||
            encoder->output_colorspace != SIXEL_COLORSPACE_SRGB ||
            encoder->palette_type == SIXEL_PALETTETYPE_HLS ||
            encoder->color_option == SIXEL_COLOR_OPTION_MONOCHROME ||
            encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR ||
            !sixel_gpu_retained_metal_float32_supports_workspace(
                encoder->working->space, encoder->lut_policy,
                encoder->method_for_diffuse)) {
        return 0;
    }
    return encoder->lut_policy != SIXEL_LUT_POLICY_FHEDT ||
        sixel_encoder_workspace_metal_fhedt(encoder);
#else
    (void)encoder;
    return 0;
#endif
}

static int
sixel_encoder_native_delta_cpu_lookup(sixel_encoder_t const *encoder)
{
    return encoder->sixdelta_enabled &&
        encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32 &&
        !sixel_encoder_workspace_metal_apply(encoder) &&
        !sixel_encoder_vulkan_fp32_apply(encoder) &&
        (encoder->working->space != SIXEL_COLORSPACE_SRGB ||
         encoder->working_icc != NULL || encoder->output_icc != NULL ||
         encoder->clustering_icc != NULL);
}

static int
sixel_encoder_gpu_apply_policy(sixel_encoder_t const *encoder, int native)
{
    if (native && sixel_encoder_gpu_kmeans(encoder)) {
        /* FORCE applies to construction. A second, independent mapping
         * attempt must still allow CPU application for a masked frame. */
        return sixel_encoder_vulkan_fp32_apply(encoder)
            ? SIXEL_GPU_POLICY_OFFLOAD : SIXEL_GPU_POLICY_OFF;
    }
    if (native && sixel_encoder_native_delta_cpu_lookup(encoder)) {
        /* Retained GPU application expects gamma sRGB coordinates. The
         * native CPU path compares wire colors and restores the retained
         * samples in the requested working space. */
        return SIXEL_GPU_POLICY_OFF;
    }
    return encoder->gpu_policy;
}

SIXEL_INTERNAL_API int
sixel_encoder_effective_diffuse(sixel_encoder_t const *encoder)
{
    return encoder->method_for_diffuse;
}

/* The byte cost needs a diffusion METHOD that repays kept errors. Without
 * one, or while progressive repair owns the update, it has no effect. A zero
 * threshold limit asks for an exact update, so it also suspends the cost,
 * just as it caps an ordinary threshold. */
static int
sixel_encoder_byte_weight_active(sixel_encoder_t const *encoder, int method)
{
    return encoder->sixdelta_enabled && encoder->byte_weight != 0u &&
        encoder->sixdelta_threshold_limit != 0u &&
        !encoder->progressive_enabled &&
        encoder->progressive_context == NULL &&
        sixel_dither_cost_supported(method);
}

static int
sixel_encoder_byte_weight_on_gpu(void)
{
#if defined(HAVE_METAL)
    sixel_gpu_device_interface_t *device;
    char const *format;
    int metal;

    device = NULL;
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK) return 0;
    format = device->vtbl->program_format(device);
    metal = format != NULL && strcmp(format, "metal.lookup-rgb8.v1") == 0;
    device->vtbl->unref(device);
    return metal;
#else
    return 0;
#endif
}

static int
sixel_encoder_gpu_diffusion_eligible(sixel_encoder_t const *encoder,
                                    int method)
{
    /* Among GPU components only Metal charges the byte cost. Otherwise the
     * CPU serves it, unless FORCE asks for the GPU, which then ignores it. */
    if (sixel_encoder_byte_weight_active(encoder, method) &&
            encoder->gpu_policy != SIXEL_GPU_POLICY_FORCE &&
            !sixel_encoder_byte_weight_on_gpu()) {
        return 0;
    }
    switch (method) {
    case SIXEL_DIFFUSE_LSO2:
        /* The LSO2 GPU coefficients assume serpentine order. */
        if (encoder->method_for_scan == SIXEL_SCAN_RASTER) return 0;
        break;
    case SIXEL_DIFFUSE_FS:
        break;
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
    case SIXEL_DIFFUSE_SIERRA3:
        /* These components implement fixed taps and bounded carry. */
        if (encoder->diffusion_perturb != 0.0f ||
                encoder->clamp_policy == SIXEL_DITHER_CLAMP_NONE) {
            return 0;
        }
        break;
    default:
        return 0;
    }
    /* The indexed GPU path emits normal gamma output. Keep the CPU dither
     * available for other writers under AUTO. FORCE reports their refusal. */
    return encoder->gpu_policy != SIXEL_GPU_POLICY_OFF &&
        (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         (!encoder->ormode &&
          encoder->output_colorspace == SIXEL_COLORSPACE_SRGB)) &&
        encoder->precision_requested != SIXEL_OPTION_PRECISION_FLOAT32 &&
        !encoder->prefer_float32 &&
        encoder->working->space == SIXEL_COLORSPACE_SRGB &&
        encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR;
}

static int
sixel_encoder_gpu_diffusion_lookup_available(sixel_encoder_t const *encoder,
                                             int kind)
{
    sixel_gpu_device_interface_t *device;
    int served;

    device = NULL;
    if (sixel_gpu_device_acquire(&device) != SIXEL_OK) {
        return 0;
    }
    /* GPU diffusion queries the lookup the dither preparer selects: ORDERED
     * for AUTO, or CERTLUT for a byte cost on Metal, which has both. Without
     * that policy's program on the device, the automatic policy keeps the CPU
     * component, which a declined frame falls back to; FORCE keeps the GPU
     * component and reports the refusal. */
    if (kind == SIXEL_LUT_POLICY_AUTO) {
        kind = SIXEL_LUT_POLICY_ORDERED;
    }
    served = encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
        sixel_gpu_lookup_has_program(kind,
            device->vtbl->program_format(device));
    device->vtbl->unref(device);
    return served;
}

static void
sixel_encoder_target_color_axes(sixel_encoder_t const *encoder,
                                sixel_target_color_axes_t *axes);

SIXEL_INTERNAL_API int
sixel_encoder_diffuse_on_gpu(sixel_encoder_t const *encoder)
{
    sixel_target_color_axes_t axes;

    /* Before the palette is known, AUTO is only a planning estimate.
     * Aim offsets are a CPU float feedback input; GPU kernels and the RGB8
     * component path do not carry them. */
    sixel_encoder_target_color_axes(encoder, &axes);
    if (axes.aim != SIXEL_TARGET_COLOR_AIM_SOURCE) {
        return 0;
    }
    return sixel_encoder_gpu_diffusion_eligible(encoder,
        encoder->method_for_diffuse) &&
        sixel_encoder_gpu_diffusion_lookup_available(encoder,
            encoder->lut_policy);
}

/* The palette stage may resolve another lookup than the encoder option (a
 * speed profile can replace AUTO). Ask again with the configuration the
 * dither preparer will select, since a dither bound to GPU diffusion drops
 * its CPU component. */
static int
sixel_encoder_dither_lookup_on_gpu(sixel_encoder_t const *encoder,
    sixel_dither_t const *dither)
{
    sixel_lookup_policy_configuration_t configuration;

    if (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE) {
        return sixel_encoder_gpu_diffusion_lookup_available(encoder,
            dither->lut_policy);
    }
    if (sixel_dither_get_lookup_configuration(dither,
            SIXEL_PIXELFORMAT_RGB888, &configuration) != SIXEL_OK) {
        return 0;
    }
    return sixel_encoder_gpu_diffusion_lookup_available(encoder,
        configuration.kind);
}

/* Keep the trace independent of numeric diffusion ABI values. */
static char const *
sixel_encoder_dither_diffuse_name(int method_for_diffuse)
{
    switch (method_for_diffuse) {
    case SIXEL_DIFFUSE_AUTO:
        return "auto";
    case SIXEL_DIFFUSE_NONE:
        return "none";
    case SIXEL_DIFFUSE_ATKINSON:
        return "atkinson";
    case SIXEL_DIFFUSE_FS:
        return "fs";
    case SIXEL_DIFFUSE_JAJUNI:
        return "jajuni";
    case SIXEL_DIFFUSE_STUCKI:
        return "stucki";
    case SIXEL_DIFFUSE_BURKES:
        return "burkes";
    case SIXEL_DIFFUSE_A_DITHER:
        return "a_dither";
    case SIXEL_DIFFUSE_X_DITHER:
        return "x_dither";
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return "bluenoise";
    case SIXEL_DIFFUSE_LSO2:
        return "lso2";
    case SIXEL_DIFFUSE_SIERRA1:
        return "sierra1";
    case SIXEL_DIFFUSE_SIERRA2:
        return "sierra2";
    case SIXEL_DIFFUSE_SIERRA3:
        return "sierra3";
    default:
        return "unknown";
    }
}

/* Report the effective scan order stored on the dither object. */
static char const *
sixel_encoder_dither_scan_name(int method_for_scan)
{
    if (method_for_scan == SIXEL_SCAN_RASTER) {
        return "raster";
    }
    if (method_for_scan == SIXEL_SCAN_SERPENTINE) {
        return "serpentine";
    }

    return "auto";
}

static void
sixel_encoder_emit_dither_contract(sixel_encoder_t const *encoder,
                                   SIXELSTATUS status)
{
    sixel_dither_t const *dither;
    int first;
    unsigned int threads_max;
    int threads_max_set;
    sixel_threading_policy_options_t threading;
    sixel_target_color_options_t target;
    sixel_target_color_axes_t target_axes;

    dither = NULL;
    first = 1;
    memset(&target, 0, sizeof(target));
    threads_max = 0u;
    threads_max_set = 0;
    memset(&threading, 0, sizeof(threading));
    if (encoder == NULL) {
        return;
    }
    if (!sixel_trace_topic_is_enabled("dither_contract")) {
        return;
    }

    dither = (sixel_dither_t const *)encoder->dither_cache;
    if (dither == NULL) {
        dither = (sixel_dither_t const *)encoder->diagnostic_dither;
    }
    if (dither == NULL) {
        return;
    }
    threads_max_set = sixel_threading_policy_stage_threads(
        SIXEL_THREADING_STAGE_DITHER, &threads_max);
    sixel_threading_policy_load(&threading);
    sixel_target_color_get_options(dither->target_color, &target);
    sixel_target_color_get_axes(dither->target_color, &target_axes);

    fprintf(stderr,
            "LSXDTH1|rc=%d|diffuse=%s|scan=%s|shared=%d|"
            "shared_override=%d|apply=%lu|apply_ok=%lu|a_strength=%.9g|"
            "a_strength_override=%d|x_strength=%.9g|"
            "x_strength_override=%d|band_height=%d|band_overlap=%d|"
            "band_overwrap=%u|band_overwrap_override=%d|"
            "band_width=%u|band_width_override=%d|dither_threads=%d|"
            "encode_threads=%d|threads_max=%u|threads_max_override=%d|"
            "pin_threads=%d|pin_threads_override=%d|"
            "gpu_threshold=%" SIXEL_PRI_SIZE "|"
            "gpu_threshold_override=%d|perturb=%.9g|perturb_override=%d|"
            "perturb_seed=%d|perturb_seed_override=%d|"
            "deadzone=%.9g|deadzone_override=%d|"
            "clamp_requested=%d|clamp_effective=%d|"
            "clamp_threshold=%.9g|rgb101=%d|diffuse_on_gpu=%d|"
            "gamut_diffusion=%d|gamut_samples=%d|gamut_aim_method=%d|"
            "gamut_aim_offset=%d|allocation_mode=%s|codes=",
            status,
            sixel_encoder_dither_diffuse_name(dither->method_for_diffuse),
            sixel_encoder_dither_scan_name(dither->method_for_scan),
            dither->lut_policy_shared_instance,
            dither->lut_policy_shared_instance_override,
            dither->apply_count,
            dither->apply_success_count,
            (double)dither->a_dither_strength,
            dither->a_dither_strength_override,
            (double)dither->x_dither_strength,
            dither->x_dither_strength_override,
            dither->pipeline_last_band_height,
            dither->pipeline_last_band_overlap,
            dither->dither_parallel_band_overwrap,
            dither->dither_parallel_band_overwrap_override,
            dither->dither_parallel_band_width,
            dither->dither_parallel_band_width_override,
            dither->pipeline_last_dither_threads,
            dither->pipeline_last_encode_threads,
            threads_max,
            threads_max_set,
            dither->pipeline_pin_threads,
            threading.pin_override,
            SIXEL_PRINTF_SIZE(dither->gpu_palette_threshold),
            encoder->gpu_palette_threshold_override,
            (double)dither->diffusion_perturb,
            dither->diffusion_perturb_override,
            dither->diffusion_perturb_seed,
            dither->diffusion_perturb_seed_override,
            dither->diffusion_deadzone,
            dither->diffusion_deadzone_override,
            dither->clamp_policy,
            dither->clamp_policy == SIXEL_DITHER_CLAMP_AUTO
                ? SIXEL_DITHER_CLAMP_SOFT : dither->clamp_policy,
            dither->clamp_threshold, dither->use_rgb101_palette,
            dither->diffuse_on_gpu,
            target_axes.aim, target_axes.cluster, target.method,
            dither->pipeline_last_target_offset,
            dither->pipeline_last_mode == SIXEL_DITHER_ENCODE_PIPELINE
                ? "pipeline" : dither->pipeline_last_mode ==
                    SIXEL_DITHER_ENCODE_STAGED ? "staged" : "serial");
    if (first != 0) {
        fprintf(stderr, "DTH_OK");
    }
    fprintf(stderr, "\n");
}

static char const *
sixel_encoder_palette_model_name(int quantize_model)
{
    if (quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        return "heckbert";
    }
    if (quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS) {
        return "kmeans";
    }
    if (quantize_model == SIXEL_QUANTIZE_MODEL_KMEDOIDS) {
        return "medoids";
    }
    if (quantize_model == SIXEL_QUANTIZE_MODEL_KCENTER) {
        return "center";
    }
    return "auto";
}

static char const *
sixel_encoder_palette_merge_name(int merge_mode)
{
    if (merge_mode == SIXEL_FINAL_MERGE_NONE) {
        return "none";
    }
    if (merge_mode == SIXEL_FINAL_MERGE_WARD) {
        return "ward";
    }

    return "auto";
}

static char const *
sixel_encoder_palette_lut_name(int lut_policy)
{
    if (lut_policy == SIXEL_LUT_POLICY_5BIT) {
        return "5bit";
    }
    if (lut_policy == SIXEL_LUT_POLICY_6BIT) {
        return "6bit";
    }
    if (lut_policy == SIXEL_LUT_POLICY_NONE) {
        return "none";
    }
    if (lut_policy == SIXEL_LUT_POLICY_CERTLUT) {
        return "certlut";
    }
    if (lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        return "fhedt";
    }
    if (lut_policy == SIXEL_LUT_POLICY_EYTZINGER) {
        return "eytzinger";
    }
    if (lut_policy == SIXEL_LUT_POLICY_VPTREE) {
        return "vptree";
    }
    if (lut_policy == SIXEL_LUT_POLICY_RBC) {
        return "rbc";
    }
    if (lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS) {
        return "mahalanobis";
    }
    if (lut_policy == SIXEL_LUT_POLICY_DELAUNAY) {
        return "delaunay";
    }
    if (lut_policy == SIXEL_LUT_POLICY_ORDERED) {
        return "ordered";
    }
    if (lut_policy == SIXEL_LUT_POLICY_GRIDLUT) {
        return "gridlut";
    }
    if (lut_policy == SIXEL_LUT_POLICY_BLOCKCULL) {
        return "blockcull";
    }

    return "auto";
}

static double
sixel_encoder_heckbert_quality_oversplit_factor(int reqcolors)
{
    unsigned int count;

    count = reqcolors > 0 ? (unsigned int)reqcolors : 256u;
    if (count <= 32u) {
        return 2.0;
    }
    if (count <= 64u) {
        return 1.8;
    }
    if (count <= 128u) {
        return 1.6;
    }

    return 1.4;
}

/*
 * Quality profile uses a larger oversplit budget for small palettes so Ward
 * merge can recover local color islands.  Large palettes keep the factor
 * closer to 1.0 to cap merge cost.
 */
static void
sixel_encoder_apply_heckbert_profile_defaults(sixel_encoder_t *encoder)
{
    int profile;

    if (encoder == NULL) {
        return;
    }
    if (encoder->quantize_model != SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        return;
    }

    /*
     * Explicit suboptions still win: only fill fields whose override flag is
     * not set so `-F` keeps the explicit merge choice, and `-f` keeps the
     * explicit split-axis choice.
     */
    profile = encoder->quantize_model_heckbert_profile;
    switch (profile) {
    case SIXEL_HECKBERT_PROFILE_SPEED:
        if (encoder->merge_policy_override == 0) {
            encoder->final_merge_mode = SIXEL_FINAL_MERGE_NONE;
        }
        if (encoder->merge_policy_lloyd_override == 0) {
            encoder->merge_policy_lloyd = 3u;
        }
        if (encoder->method_for_largest_override == 0) {
            encoder->method_for_largest = SIXEL_LARGE_NORM;
        }
        break;
    case SIXEL_HECKBERT_PROFILE_QUALITY:
        if (encoder->merge_policy_override == 0) {
            encoder->final_merge_mode = SIXEL_FINAL_MERGE_WARD;
        }
        if (encoder->merge_policy_lloyd_override == 0) {
            encoder->merge_policy_lloyd = 2u;
        }
        if (encoder->method_for_largest_override == 0) {
            encoder->method_for_largest = SIXEL_LARGE_PCA;
        }
        break;
    case SIXEL_HECKBERT_PROFILE_COMPAT:
    default:
        if (encoder->merge_policy_override == 0) {
            encoder->final_merge_mode = SIXEL_FINAL_MERGE_AUTO;
        }
        if (encoder->merge_policy_lloyd_override == 0) {
            encoder->merge_policy_lloyd = 3u;
        }
        if (encoder->method_for_largest_override == 0) {
            encoder->method_for_largest = SIXEL_LARGE_AUTO;
        }
        break;
    }
}

static void
sixel_encoder_emit_palette_contract(sixel_encoder_t const *encoder,
                                    SIXELSTATUS status)
{
    int first;
    int kmeans_seed_set;
    unsigned int kmeans_seed;

    first = 1;
    kmeans_seed_set = 0;
    kmeans_seed = 0u;
    if (encoder == NULL) {
        return;
    }
    if (!sixel_trace_topic_is_enabled("palette_contract")) {
        return;
    }
    if (encoder->quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS
            && encoder->quantize_model_kmeans_seed_override != 0) {
        kmeans_seed_set = 1;
        kmeans_seed = encoder->quantize_model_kmeans_seed;
    }

    fprintf(stderr,
            "LSXPAL1|rc=%d|model=%s|merge=%s|lut=%s|work=%d|cluster=%d|"
            "kseed_set=%d|kseed=%u|codes=",
            status,
            sixel_encoder_palette_model_name(encoder->quantize_model),
            sixel_encoder_palette_merge_name(encoder->final_merge_mode),
            sixel_encoder_palette_lut_name(encoder->lut_policy),
            encoder->working->space,
            sixel_encoder_cluster_space(encoder),
            kmeans_seed_set,
            kmeans_seed);
    if (encoder->quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        sixel_encoder_emit_contract_code(stderr, &first, "MODEL_HECKBERT");
    } else if (encoder->quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS) {
        sixel_encoder_emit_contract_code(stderr, &first, "MODEL_KMEANS");
    } else if (encoder->quantize_model == SIXEL_QUANTIZE_MODEL_KMEDOIDS) {
        sixel_encoder_emit_contract_code(stderr, &first, "MODEL_MEDOIDS");
    } else if (encoder->quantize_model == SIXEL_QUANTIZE_MODEL_KCENTER) {
        sixel_encoder_emit_contract_code(stderr, &first, "MODEL_CENTER");
    } else {
        sixel_encoder_emit_contract_code(stderr, &first, "MODEL_AUTO");
    }
    if (encoder->final_merge_mode == SIXEL_FINAL_MERGE_WARD) {
        sixel_encoder_emit_contract_code(stderr, &first, "MERGE_WARD");
    } else if (encoder->final_merge_mode == SIXEL_FINAL_MERGE_NONE) {
        sixel_encoder_emit_contract_code(stderr, &first, "MERGE_NONE");
    } else {
        sixel_encoder_emit_contract_code(stderr, &first, "MERGE_AUTO");
    }
    if (encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_FHEDT");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_VPTREE) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_VPTREE");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_DELAUNAY) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_DELAUNAY");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_ORDERED) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_ORDERED");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_GRIDLUT) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_GRIDLUT");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_BLOCKCULL");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_EYTZINGER) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_EYTZINGER");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_NONE) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_NONE");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_CERTLUT) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_CERTLUT");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_5BIT) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_5BIT");
    } else if (encoder->lut_policy == SIXEL_LUT_POLICY_6BIT) {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_6BIT");
    } else {
        sixel_encoder_emit_contract_code(stderr, &first, "LUT_AUTO");
    }
    if (encoder->working_override != NULL) {
        sixel_encoder_emit_contract_code(stderr, &first, "WORKING_SET");
    }
    if (encoder->clustering_override != NULL) {
        sixel_encoder_emit_contract_code(stderr, &first, "CLUSTER_SET");
    }
    if (kmeans_seed_set != 0) {
        sixel_encoder_emit_contract_code(stderr, &first, "KMEANS_SEED_SET");
    }
    if (first != 0) {
        fprintf(stderr, "PAL_OK");
    }
    fprintf(stderr, "\n");
}

static char const *
sixel_encoder_handoff_mode_name(sixel_encoder_handoff_mode_t mode)
{
    switch (mode) {
    case SIXEL_ENCODER_HANDOFF_UNDECIDED:
        return "undecided";
    case SIXEL_ENCODER_HANDOFF_SERIAL:
        return "serial";
    case SIXEL_ENCODER_HANDOFF_PIPELINE:
        return "pipeline";
    default:
        return "unknown";
    }
}

static char const *
sixel_encoder_handoff_trace_reason_name(
    sixel_encoder_handoff_trace_reason_t reason)
{
    switch (reason) {
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE:
        return "none";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_CALLBACK_CANCEL:
        return "callback_cancel";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_PLANNER_DISALLOW:
        return "planner_disallow";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_THREAD_CREATE_FAILED:
        return "thread_create_failed";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_BEFORE_LOCK:
        return "enqueue_cancel_before_lock";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_PREWAIT:
        return "enqueue_cancel_prewait";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_WAIT:
        return "enqueue_cancel_wait";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_CLONE_FAILED:
        return "worker_clone_failed";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR:
        return "worker_error";
    case SIXEL_ENCODER_HANDOFF_TRACE_REASON_FINISH_CANCEL:
        return "finish_cancel";
    default:
        return "unknown";
    }
}

static char const *
sixel_encoder_handoff_trace_event_name(
    sixel_encoder_handoff_trace_event_t event)
{
    switch (event) {
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENTER:
        return "callback_enter";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_PLANNER:
        return "callback_planner";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_HANDOFF_DECIDE:
        return "callback_handoff_decide";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_DISPATCH_START:
        return "callback_dispatch_start";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENQUEUE_REQUEST:
        return "callback_enqueue_request";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENQUEUE_RESULT:
        return "callback_enqueue_result";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_SERIAL_START:
        return "callback_serial_start";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_SERIAL_RESULT:
        return "callback_serial_result";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_PIPELINE_STOP:
        return "pipeline_stop";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_BY_REF:
        return "enqueue_by_ref";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_CLONE_FAILED:
        return "enqueue_clone_failed";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_WAIT:
        return "enqueue_wait";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_ABORT:
        return "enqueue_abort";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_OK:
        return "enqueue_ok";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_START:
        return "worker_start";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_WAIT:
        return "worker_wait";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_BREAK:
        return "worker_break";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_POP:
        return "worker_pop";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_CLONE_FALLBACK_ENABLED:
        return "worker_clone_fallback_enabled";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_ENCODED:
        return "worker_encoded";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_EXIT:
        return "worker_exit";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_BEGIN:
        return "finish_begin";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_JOIN_WAIT:
        return "finish_join_wait";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_JOIN_DONE:
        return "finish_join_done";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_END:
        return "finish_end";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_LOADER_RESULT:
        return "encode_loader_result";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_PIPELINE_FINISH_BEGIN:
        return "encode_pipeline_finish_begin";
    case SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_PIPELINE_FINISH_END:
        return "encode_pipeline_finish_end";
    default:
        return "unknown";
    }
}

static int
sixel_encoder_handoff_trace_minimal_enabled(void)
{
    return sixel_diagnostics_handoff_trace_is_enabled();
}

/* The synchronization hook needs to signal a host process by PID. */
#if SIXEL_HAVE_ENCODER_SIGINT_SYNC
static void
sixel_encoder_test_sigint_sync_notify_dispatch_start(void)
{
    static int sync_state = -1;
    static pid_t sync_pid = (pid_t)0;
    static int sync_fd = -1;
    char const *sync_event;
    char const *sync_pid_text;
    char const *sync_fd_text;
    unsigned long parsed_pid;
    unsigned long parsed_fd;
    char *sync_end;
    char *sync_fd_end;
    int notify_result;
    ssize_t fd_write_result;
    char notify_token;

    sync_event = NULL;
    sync_pid_text = NULL;
    sync_fd_text = NULL;
    parsed_pid = 0uL;
    parsed_fd = 0uL;
    sync_end = NULL;
    sync_fd_end = NULL;
    notify_result = -1;
    fd_write_result = (ssize_t)-1;
    notify_token = '1';

    sync_event = sixel_compat_getenv(
        SIXEL_ENCODER_SIGINT_SYNC_EVENT_ENVVAR);
    sync_fd_text = sixel_compat_getenv(
        SIXEL_ENCODER_SIGINT_SYNC_FD_ENVVAR);
    sync_pid_text = sixel_compat_getenv(
        SIXEL_ENCODER_SIGINT_SYNC_PID_ENVVAR);

    if ((sync_event == NULL || sync_event[0] == '\0') &&
            (sync_fd_text == NULL || sync_fd_text[0] == '\0') &&
            (sync_pid_text == NULL || sync_pid_text[0] == '\0')) {
        return;
    }
    if (sync_event != NULL
            && sync_event[0] != '\0'
            && strcmp(sync_event,
                      SIXEL_ENCODER_SIGINT_SYNC_EVENT_DISPATCH_START)
               != 0) {
        return;
    }
    if (sync_state == 0 || sync_state == 2) {
        return;
    }

    if (sync_state < 0) {
        sync_state = 0;
        if (sync_fd_text != NULL && sync_fd_text[0] != '\0') {
            errno = 0;
            parsed_fd = strtoul(sync_fd_text, &sync_fd_end, 10);
            if (errno == 0
                    && sync_fd_end != sync_fd_text
                    && *sync_fd_end == '\0'
                    && parsed_fd > 0uL
                    && parsed_fd <= (unsigned long)INT_MAX) {
                sync_fd = (int)parsed_fd;
            }
        }

        if (sync_pid_text != NULL && sync_pid_text[0] != '\0') {
            errno = 0;
            parsed_pid = strtoul(sync_pid_text, &sync_end, 10);
            if (errno == 0
                    && sync_end != sync_pid_text
                    && *sync_end == '\0'
                    && parsed_pid != 0uL
                    && parsed_pid <= (unsigned long)LONG_MAX) {
                sync_pid = (pid_t)parsed_pid;
            }
        }

        if (sync_fd >= 0 || sync_pid > (pid_t)0) {
            sync_state = 1;
        }
    }

    if (sync_fd < 0 && sync_pid <= (pid_t)0) {
        return;
    }

    if (sync_fd >= 0) {
        do {
            fd_write_result = write(sync_fd, &notify_token, 1u);
        } while (fd_write_result < (ssize_t)0 && errno == EINTR);
        if (fd_write_result == (ssize_t)1 || errno != EINTR) {
            (void)close(sync_fd);
            sync_fd = -1;
        }
    }

    if (sync_pid > (pid_t)0) {
        notify_result = kill(sync_pid, SIGUSR1);
        if (notify_result == 0 || errno != EINTR) {
            sync_pid = (pid_t)0;
        }
    }

    if (sync_fd < 0 && sync_pid <= (pid_t)0) {
        /*
         * Emit only once per process and keep retries only for EINTR.
         */
        sync_state = 2;
    }
}
#else
static void
sixel_encoder_test_sigint_sync_notify_dispatch_start(void)
{
}
#endif

static int
sixel_encoder_test_sigint_sync_wait_enabled(void)
{
    int wait_enabled;
    char const *sync_event;
    char const *sync_pid_text;
    char const *sync_fd_text;

    wait_enabled = 0;
    sync_event = NULL;
    sync_pid_text = NULL;
    sync_fd_text = NULL;

    sync_event = sixel_compat_getenv(SIXEL_ENCODER_SIGINT_SYNC_EVENT_ENVVAR);
    if (sync_event != NULL
            && sync_event[0] != '\0'
            && strcmp(sync_event,
                      SIXEL_ENCODER_SIGINT_SYNC_EVENT_DISPATCH_START)
                   != 0) {
        return wait_enabled;
    }

    sync_pid_text = sixel_compat_getenv(SIXEL_ENCODER_SIGINT_SYNC_PID_ENVVAR);
    sync_fd_text = sixel_compat_getenv(SIXEL_ENCODER_SIGINT_SYNC_FD_ENVVAR);
    if ((sync_pid_text != NULL && sync_pid_text[0] != '\0')
            || (sync_fd_text != NULL && sync_fd_text[0] != '\0')) {
        wait_enabled = 1;
    }

    return wait_enabled;
}

static void
sixel_encoder_handoff_trace_emit(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_handoff_trace_event_t event,
    int frame_no,
    int loop_no,
    SIXELSTATUS status,
    sixel_encoder_handoff_trace_reason_t reason)
{
    char const *handoff_name;
    int minimal_enabled;

    handoff_name = "none";
    minimal_enabled = 0;
    if (pipeline != NULL) {
        handoff_name = sixel_encoder_handoff_mode_name(
            pipeline->handoff_mode);
    }
    minimal_enabled = sixel_encoder_handoff_trace_minimal_enabled();
    if (minimal_enabled != 0
            && event !=
                   SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_HANDOFF_DECIDE
            && event !=
                   SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_DISPATCH_START
            && event != SIXEL_ENCODER_HANDOFF_TRACE_EVENT_PIPELINE_STOP) {
        return;
    }
    sixel_trace_topic_message(
        SIXEL_TRACE_TOPIC_ENCODE_HANDOFF,
        "event=%s handoff=%s frame_no=%d loop_no=%d status=%d reason=%s",
        sixel_encoder_handoff_trace_event_name(event),
        handoff_name,
        frame_no,
        loop_no,
        status,
        sixel_encoder_handoff_trace_reason_name(reason));
}

#define SIXEL_ENCODER_FILTER_PLAN_MAX 16

typedef struct sixel_filter_plan_node {
    sixel_filter_t *filter;
    sixel_filter_kind_t kind;
    int linear_resize_allocation;
} sixel_filter_plan_node_t;

typedef struct sixel_filter_plan {
    sixel_filter_plan_node_t nodes[SIXEL_ENCODER_FILTER_PLAN_MAX];
    int count;
} sixel_filter_plan_t;

static SIXELSTATUS sixel_encoder_palette_job_init(
    sixel_palette_async_job_t *job,
    sixel_allocator_t *allocator);
static SIXELSTATUS sixel_encoder_palette_job_build(
    sixel_palette_async_job_t *job,
    sixel_dither_t **dither_out);
static SIXELSTATUS sixel_encoder_sample_frame(
    sixel_encoder_t *encoder,
    sixel_frame_t *frame,
    sixel_allocator_t *allocator,
    sixel_palette_sampling_policy_t policy,
    sixel_palette_sampling_source_t source,
    sixel_sample_stream_t *samples, sixel_palette_source_t *palette_source);
static SIXELSTATUS sixel_encoder_apply_palette_filter(
    sixel_encoder_t *encoder,
    sixel_sample_stream_t *samples,
    sixel_palette_frame_state_t *palette_state,
    int allow_cache,
    sixel_dither_t **dither_out,
    sixel_palette_job_failure_stage_t *failure_stage,
    sixel_frame_t *metal_work);
static void sixel_encoder_palette_job_dispose(sixel_palette_async_job_t *job);
static SIXELSTATUS sixel_encoder_palette_job_launch(
    sixel_palette_async_job_t *job,
    sixel_frame_t *frame,
    sixel_encoder_t *encoder,
    sixel_palette_frame_state_t *palette_state,
    sixel_palette_sampling_policy_t policy,
    sixel_palette_sampling_source_t source,
    sixel_palette_source_t *palette_source);
static SIXELSTATUS sixel_encoder_palette_job_wait(
    sixel_palette_async_job_t *job,
    sixel_dither_t **dither_out);
static SIXELSTATUS sixel_encoder_frame_pipeline_init(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_t *encoder,
    sixel_output_t *output, int playback);
static void sixel_encoder_frame_pipeline_dispose(
    sixel_encoder_frame_pipeline_t *pipeline);
static SIXELSTATUS sixel_encoder_frame_pipeline_enqueue(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_frame_t *frame);
static SIXELSTATUS sixel_encoder_frame_pipeline_finish(
    sixel_encoder_frame_pipeline_t *pipeline);
static int sixel_encoder_frame_pipeline_worker(void *priv);
static char const *sixel_encoder_handoff_trace_reason_name(
    sixel_encoder_handoff_trace_reason_t reason);
static char const *sixel_encoder_handoff_trace_event_name(
    sixel_encoder_handoff_trace_event_t event);
static void sixel_encoder_handoff_trace_emit(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_handoff_trace_event_t event,
    int frame_no,
    int loop_no,
    SIXELSTATUS status,
    sixel_encoder_handoff_trace_reason_t reason);
static void sixel_encoder_test_sigint_sync_wait_for_cancel(
    sixel_encoder_t *encoder);
static void sixel_encoder_frame_pipeline_request_stop_locked(
    sixel_encoder_frame_pipeline_t *pipeline,
    SIXELSTATUS status,
    sixel_encoder_handoff_trace_reason_t reason);
static void sixel_encoder_frame_pipeline_request_stop(
    sixel_encoder_frame_pipeline_t *pipeline,
    SIXELSTATUS status,
    sixel_encoder_handoff_trace_reason_t reason);
static SIXELSTATUS sixel_encoder_load_callback_resolve_handoff(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoding_planner_t *planner,
    sixel_encoder_t *encoder,
    sixel_frame_t *frame);
static SIXELSTATUS sixel_encoder_load_callback_dispatch(
    sixel_encoder_load_context_t *context,
    sixel_frame_t *frame);
static int sixel_encoder_handoff_needs_preplan_clone(
    sixel_encoder_t *encoder,
    sixel_frame_t *frame);
static void sixel_encoder_filter_plan_init(sixel_filter_plan_t *plan);
static void sixel_encoder_filter_plan_teardown(sixel_filter_plan_t *plan);
static SIXELSTATUS sixel_encoder_filter_plan_append(
    sixel_filter_plan_t *plan,
    sixel_filter_kind_t kind,
    const void *config,
    sixel_frame_t **slot,
    int input_pixelformat,
    int input_colorspace,
    int output_pixelformat,
    int output_colorspace,
    int total_units);
static SIXELSTATUS sixel_encoder_filter_plan_run(
    sixel_filter_plan_t *plan,
    sixel_allocator_t *allocator,
    sixel_timeline_logger_t *logger);
static void sixel_debug_print_palette(sixel_dither_t *dither);
static SIXELSTATUS sixel_encoder_output_without_macro(
    sixel_frame_t *frame,
    sixel_dither_t *dither,
    sixel_output_t *output,
    sixel_encoder_t *encoder,
    int frame_no,
    int loop_no,
    int delay,
    sixel_encoding_planner_t const *planner);
static SIXELSTATUS sixel_encoder_output_with_macro(
    sixel_frame_t *frame,
    sixel_dither_t *dither,
    sixel_output_t *output,
    sixel_encoder_t *encoder,
    int frame_no,
    int loop_no,
    int delay,
    sixel_encoding_planner_t const *planner);

#if defined(_WIN32)
# if !defined(UNICODE)
#  define UNICODE
# endif
# if !defined(_UNICODE)
#  define _UNICODE
# endif
# if !defined(WIN32_LEAN_AND_MEAN)
#  define WIN32_LEAN_AND_MEAN
# endif
# include <windows.h>
# if defined(_MSC_VER) || defined(__MINGW32__) || defined(__MINGW64__)
#  include <io.h>
# endif
# if defined(_MSC_VER)
#   include <time.h>
# endif

#endif /* _WIN32 */

#define SIXEL_ENCODER_DELAY_POLL_SLICE_USEC 10000u

static unsigned int
sixel_encoder_compute_remaining_delay_usec(
    sixel_output_t *output,
    int delay_cs,
    int *elapsed_usec_out,
    unsigned int *target_usec_out)
{
    sixel_output_frame_delay_t delay;
    SIXELSTATUS status;

    if (elapsed_usec_out != NULL) {
        *elapsed_usec_out = 0;
    }
    if (target_usec_out != NULL) {
        *target_usec_out = 0u;
    }
    if (output == NULL || delay_cs <= 0) {
        return 0u;
    }

    status = sixel_output_compute_frame_delay(output, delay_cs, &delay);
    if (SIXEL_FAILED(status)) {
        return 0u;
    }

    if (target_usec_out != NULL) {
        *target_usec_out = delay.target_usec;
    }
    if (elapsed_usec_out != NULL) {
        *elapsed_usec_out = delay.elapsed_usec;
    }

    return delay.remaining_usec;
}

static SIXELSTATUS
sixel_encoder_set_encoder_core_format(sixel_output_t *output,
                                 int pixelformat,
                                 int source_colorspace,
                                 int colorspace)
{
    return sixel_output_set_encoder_format(output,
                                           pixelformat,
                                           source_colorspace,
                                           colorspace);
}

int
sixel_encoder_is_cancel_requested(sixel_encoder_t const *encoder)
{
    sixel_encoder_t *mutable_encoder;
    sixel_encoder_callback_scope_t scope;
    sixel_encoder_callback_scope_t **link;
    int result;

    if (encoder == NULL) {
        return 0;
    }
    if (encoder->cancel_function == NULL) {
        return encoder->cancel_flag != NULL && *encoder->cancel_flag != 0;
    }
    mutable_encoder = (sixel_encoder_t *)encoder;
    scope.thread = sixel_thread_identity_current();
    sixel_encoder_operation_lock(mutable_encoder);
    scope.next = mutable_encoder->active_callbacks;
    mutable_encoder->active_callbacks = &scope;
    sixel_encoder_operation_unlock(mutable_encoder);
    result = encoder->cancel_function(encoder->cancel_context) != 0;
    sixel_encoder_operation_lock(mutable_encoder);
    for (link = &mutable_encoder->active_callbacks; *link != &scope;
            link = &(*link)->next) {
        /* Concurrent callbacks can finish in a different stack order. */
    }
    *link = scope.next;
    sixel_encoder_operation_unlock(mutable_encoder);
    return result ||
        (encoder->cancel_flag != NULL && *encoder->cancel_flag != 0);
}

static int
sixel_encoder_loader_cancel(void *context)
{
    return sixel_encoder_is_cancel_requested(context);
}


static void
sixel_encoder_test_sigint_sync_wait_for_cancel(sixel_encoder_t *encoder)
{
    int sync_wait_enabled;

    sync_wait_enabled = 0;
    if (encoder == NULL) {
        return;
    }

    sync_wait_enabled = sixel_encoder_test_sigint_sync_wait_enabled();
    if (sync_wait_enabled == 0) {
        return;
    }

    /*
     * Keep callback dispatch at a deterministic synchronization point while
     * running --sigint-run-until. The host sends SIGINT after observing the
     * dispatch marker; waiting here prevents tiny inputs from finishing before
     * cancel delivery can be observed by the loader callback.
     */
    while (sixel_encoder_is_cancel_requested(encoder) == 0) {
        sixel_sleep(1000u);
    }
}

static SIXELSTATUS
sixel_encoder_wait_delay_with_cancel(sixel_encoder_t *encoder,
                                     unsigned int delay_usec)
{
    unsigned int remaining_usec;
    unsigned int sleep_slice_usec;

    remaining_usec = 0u;
    sleep_slice_usec = 0u;

    if (encoder == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (delay_usec == 0u) {
        return SIXEL_OK;
    }

    /*
     * Process-level signals typically land on the main thread. Poll the
     * registered cancel source in short slices so worker-thread delay sleeps
     * can stop promptly after Ctrl-C.
     */
    remaining_usec = delay_usec;
    while (remaining_usec > 0u) {
        if (sixel_encoder_is_cancel_requested(encoder) != 0) {
            return SIXEL_INTERRUPTED;
        }
        sleep_slice_usec = remaining_usec;
        if (sleep_slice_usec > SIXEL_ENCODER_DELAY_POLL_SLICE_USEC) {
            sleep_slice_usec = SIXEL_ENCODER_DELAY_POLL_SLICE_USEC;
        }
        sixel_sleep(sleep_slice_usec);
        remaining_usec -= sleep_slice_usec;
    }

    if (sixel_encoder_is_cancel_requested(encoder) != 0) {
        return SIXEL_INTERRUPTED;
    }

    return SIXEL_OK;
}


static sixel_option_choice_t const g_option_choices_builtin_palette[] = {
    { "xterm16", SIXEL_BUILTIN_XTERM16 },
    { "xterm256", SIXEL_BUILTIN_XTERM256 },
    { "vt340mono", SIXEL_BUILTIN_VT340_MONO },
    { "vt340color", SIXEL_BUILTIN_VT340_COLOR },
    { "gray1", SIXEL_BUILTIN_G1 },
    { "gray2", SIXEL_BUILTIN_G2 },
    { "gray4", SIXEL_BUILTIN_G4 },
    { "gray8", SIXEL_BUILTIN_G8 },
    { "oklch-lattice256", SIXEL_BUILTIN_OKLCH_LATTICE256 }
};

static sixel_option_choice_t const g_option_choices_find_largest[] = {
    { "auto", SIXEL_LARGE_AUTO },
    { "norm", SIXEL_LARGE_NORM },
    { "lum", SIXEL_LARGE_LUM },
    { "pca", SIXEL_LARGE_PCA }
};

static sixel_option_choice_t const g_option_choices_select_color[] = {
    { "auto", SIXEL_REP_AUTO },
    { "center", SIXEL_REP_CENTER_BOX },
    { "average", SIXEL_REP_AVERAGE_COLORS },
    { "histogram", SIXEL_REP_AVERAGE_PIXELS }
};

static sixel_option_choice_t const g_option_choices_resampling[] = {
    { "nearest", SIXEL_RES_NEAREST },
    { "gaussian", SIXEL_RES_GAUSSIAN },
    { "hanning", SIXEL_RES_HANNING },
    { "hamming", SIXEL_RES_HAMMING },
    { "bilinear", SIXEL_RES_BILINEAR },
    { "welsh", SIXEL_RES_WELSH },
    { "bicubic", SIXEL_RES_BICUBIC },
    { "lanczos2", SIXEL_RES_LANCZOS2 },
    { "lanczos3", SIXEL_RES_LANCZOS3 },
    { "lanczos4", SIXEL_RES_LANCZOS4 }
};

static sixel_option_choice_t const g_option_choices_quality[] = {
    { "auto", SIXEL_QUALITY_AUTO },
    { "high", SIXEL_QUALITY_HIGH },
    { "low", SIXEL_QUALITY_LOW },
    { "full", SIXEL_QUALITY_FULL }
};

static sixel_option_choice_t const g_option_choices_loopmode[] = {
    { "auto", SIXEL_LOOP_AUTO },
    { "force", SIXEL_LOOP_FORCE },
    { "disable", SIXEL_LOOP_DISABLE }
};

static sixel_option_choice_t const g_option_choices_palette_type[] = {
    { "auto", SIXEL_PALETTETYPE_AUTO },
    { "hls", SIXEL_PALETTETYPE_HLS },
    { "rgb", SIXEL_PALETTETYPE_RGB }
};

static sixel_option_choice_t const g_option_choices_encode_policy[] = {
    { "auto", SIXEL_ENCODEPOLICY_AUTO },
    { "fast", SIXEL_ENCODEPOLICY_FAST },
    { "size", SIXEL_ENCODEPOLICY_SIZE }
};

static char *
arg_strdup(
    char const          /* in */ *s,          /* source buffer */
    sixel_allocator_t   /* in */ *allocator)  /* allocator object for
                                                 destination buffer */
{
    char *p;
    size_t len;

    len = strlen(s);

    p = (char *)sixel_allocator_malloc(allocator, len + 1);
    if (p) {
        (void)sixel_compat_strcpy(p, len + 1, s);
    }
    return p;
}

static SIXELSTATUS
sixel_encoder_parse_loader_order(
    sixel_allocator_t /* in */ *allocator,
    char const        /* in */ *value,
    char              /* out */ **order_out)
{
    SIXELSTATUS status;
    char match_detail[128];
    char *output;
    sixel_option_argument_list_resolution_t parsed;

    status = SIXEL_OK;
    match_detail[0] = '\0';
    output = NULL;
    sixel_option_init_argument_list_resolution(&parsed);

    if (order_out != NULL) {
        *order_out = NULL;
    }

    if (value == NULL || value[0] == '\0') {
        return SIXEL_OK;
    }

    status = sixel_loader_order_parse_and_validate(
        value,
        &parsed,
        match_detail,
        sizeof(match_detail));
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }

    output = arg_strdup(parsed.canonical_argument, allocator);
    if (output == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_parse_loader_order: "
            "sixel_allocator_malloc() failed.");
        status = SIXEL_BAD_ALLOCATION;
        goto cleanup;
    }

    if (order_out != NULL) {
        *order_out = output;
        output = NULL;
    }

cleanup:
    sixel_option_free_argument_list_resolution(&parsed);
    if (output != NULL) {
        sixel_allocator_free(allocator, output);
    }

    return status;
}

/*
 * Shared handoff frames can be touched by the loader while worker threads run.
 * Build a per-call planner snapshot so the decision stays thread-safe without
 * reading/writing encoder->planner from multiple threads.
 */
static int
sixel_encoder_handoff_needs_preplan_clone(
    sixel_encoder_t *encoder,
    sixel_frame_t *frame)
{
    sixel_encoding_planner_t planner_snapshot;

    if (encoder == NULL || frame == NULL) {
        return 1;
    }

    sixel_encoding_planner_init(&planner_snapshot);
    sixel_encoding_planner_reset_for_frame(&planner_snapshot);
    sixel_encoding_planner_analyze(&planner_snapshot, encoder, frame);

    if (planner_snapshot.clip_active != 0
        || planner_snapshot.scale_active != 0
        || planner_snapshot.colorspace_active != 0) {
        return 1;
    }

    return 0;
}

/*
 * Keep encoder-side frame access on IFrame.  The legacy public frame APIs
 * still exist for source compatibility, but storage-only helpers must stay
 * private to frame.c.
 */
static SIXELSTATUS
sixel_encoder_frame_get_pixels_view(sixel_frame_t const *frame,
                                    sixel_frame_pixels_view_t *view)
{
    sixel_frame_interface_t *frame_if;

    frame_if = NULL;
    if (frame == NULL || view == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    frame_if = sixel_frame_as_interface(frame);
    if (frame_if->vtbl == NULL || frame_if->vtbl->get_pixels == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    return sixel_frame_get_work_pixels(frame_if, view);
}

static SIXELSTATUS
sixel_encoder_frame_get_transparency(
    sixel_frame_t const *frame,
    sixel_frame_transparency_t *transparency)
{
    sixel_frame_interface_t *frame_if;

    frame_if = NULL;
    if (frame == NULL || transparency == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    frame_if = sixel_frame_as_interface(frame);
    if (frame_if->vtbl == NULL ||
        frame_if->vtbl->get_transparency == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    return frame_if->vtbl->get_transparency(frame_if, transparency);
}

static SIXELSTATUS
sixel_encoder_frame_clone(sixel_frame_t const *frame,
                          sixel_allocator_t *allocator,
                          sixel_frame_t **frame_out)
{
    SIXELSTATUS status;
    sixel_frame_interface_t *frame_if;
    sixel_frame_interface_t *clone_if;

    status = SIXEL_BAD_ARGUMENT;
    frame_if = NULL;
    clone_if = NULL;
    if (frame == NULL || frame_out == NULL) {
        return status;
    }
    *frame_out = NULL;

    frame_if = sixel_frame_as_interface(frame);
    if (frame_if->vtbl == NULL || frame_if->vtbl->clone == NULL) {
        return status;
    }

    status = frame_if->vtbl->clone(frame_if, allocator, &clone_if);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (clone_if == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }

    *frame_out = (sixel_frame_t *)clone_if;
    return SIXEL_OK;
}

static int
sixel_encoder_frame_get_handoff_shareable(sixel_frame_t const *frame)
{
    SIXELSTATUS status;
    sixel_frame_interface_t *frame_if;
    sixel_frame_timeline_t timeline;

    status = SIXEL_FALSE;
    frame_if = NULL;
    memset(&timeline, 0, sizeof(timeline));
    if (frame == NULL) {
        return 0;
    }

    frame_if = sixel_frame_as_interface(frame);
    if (frame_if->vtbl == NULL || frame_if->vtbl->get_timeline == NULL) {
        return 0;
    }

    status = frame_if->vtbl->get_timeline(frame_if, &timeline);
    if (SIXEL_FAILED(status)) {
        return 0;
    }

    return timeline.handoff_shareable != 0 ? 1 : 0;
}

static int
sixel_encoder_frame_get_transparent_mask_pixels(
    sixel_frame_t const *frame,
    size_t *pixel_count_out)
{
    SIXELSTATUS status;
    sixel_frame_pixels_view_t view;
    sixel_frame_transparency_t transparency;
    size_t pixel_count;

    status = SIXEL_FALSE;
    memset(&view, 0, sizeof(view));
    pixel_count = 0u;
    memset(&transparency, 0, sizeof(transparency));
    if (pixel_count_out != NULL) {
        *pixel_count_out = 0u;
    }
    if (frame == NULL) {
        return 0;
    }
    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (SIXEL_FAILED(status)) {
        return 0;
    }
    if (transparency.transparent_mask == NULL ||
        transparency.transparent_mask_size == 0u) {
        return 0;
    }
    status = sixel_encoder_frame_get_pixels_view(frame, &view);
    if (SIXEL_FAILED(status)) {
        return 0;
    }
    if (view.width <= 0 || view.height <= 0) {
        return 0;
    }
    if ((size_t)view.width > SIZE_MAX / (size_t)view.height) {
        return 0;
    }
    pixel_count = (size_t)view.width * (size_t)view.height;
    if (transparency.transparent_mask_size < pixel_count) {
        return 0;
    }
    if (pixel_count_out != NULL) {
        *pixel_count_out = pixel_count;
    }

    return 1;
}

static int
sixel_encoder_frame_has_transparent_mask(sixel_frame_t const *frame)
{
    return sixel_encoder_frame_get_transparent_mask_pixels(frame, NULL);
}

static int
sixel_encoder_frame_preserves_alpha_key(sixel_frame_t const *frame)
{
    SIXELSTATUS status;
    sixel_frame_pixels_view_t view;
    sixel_frame_transparency_t transparency;

    status = SIXEL_FALSE;
    memset(&view, 0, sizeof(view));
    memset(&transparency, 0, sizeof(transparency));

    if (frame == NULL) {
        return 0;
    }
    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (SIXEL_FAILED(status) ||
        transparency.alpha_zero_is_transparent == 0) {
        return 0;
    }
    status = sixel_encoder_frame_get_pixels_view(frame, &view);
    if (SIXEL_FAILED(status)) {
        return 0;
    }
    if (sixel_encoder_pixelformat_has_alpha(view.pixelformat)
            || sixel_encoder_frame_has_transparent_mask(frame)) {
        return 1;
    }

    return 0;
}

static SIXELSTATUS
sixel_encoder_compute_rgb888_buffer_bytes(int width,
                                          int height,
                                          size_t *size_out)
{
    size_t pixel_count;

    pixel_count = 0u;
    if (size_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *size_out = 0u;
    if (width <= 0 || height <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    if ((size_t)width > SIZE_MAX / (size_t)height) {
        return SIXEL_BAD_ARGUMENT;
    }
    pixel_count = (size_t)width * (size_t)height;
    if (pixel_count > SIZE_MAX / 3u) {
        return SIXEL_BAD_ARGUMENT;
    }
    *size_out = pixel_count * 3u;

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_normalize_pixels_to_rgb888(
    sixel_allocator_t *allocator,
    unsigned char const *pixels,
    int width,
    int height,
    int pixelformat,
    unsigned char **rgb_out,
    size_t *rgb_size_out)
{
    SIXELSTATUS status;
    unsigned char *rgb;
    size_t rgb_size;
    int normalized_pixelformat;

    status = SIXEL_FALSE;
    rgb = NULL;
    rgb_size = 0u;
    normalized_pixelformat = 0;
    if (rgb_out == NULL || rgb_size_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *rgb_out = NULL;
    *rgb_size_out = 0u;
    if (pixels == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_encoder_compute_rgb888_buffer_bytes(width,
                                                       height,
                                                       &rgb_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    rgb = (unsigned char *)sixel_allocator_malloc(allocator, rgb_size);
    if (rgb == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_normalize_pixels_to_rgb888: "
            "sixel_allocator_malloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    status = sixel_helper_normalize_pixelformat(rgb,
                                                &normalized_pixelformat,
                                                pixels,
                                                pixelformat,
                                                width,
                                                height);
    if (SIXEL_FAILED(status)) {
        goto fail;
    }
    if (normalized_pixelformat != SIXEL_PIXELFORMAT_RGB888) {
        sixel_helper_set_additional_message(
            "sixel_encoder_normalize_pixels_to_rgb888: "
            "unsupported palette-only accumulation pixelformat.");
        status = SIXEL_BAD_ARGUMENT;
        goto fail;
    }

    *rgb_out = rgb;
    *rgb_size_out = rgb_size;
    return SIXEL_OK;

fail:
    sixel_allocator_free(allocator, rgb);
    return status;
}

static int
sixel_encoder_pixel_alpha_is_zero(unsigned char const *pixels,
                                  int pixelformat,
                                  size_t index)
{
    unsigned char const *pixel;
    size_t offset;
    int depth;

    depth = sixel_helper_compute_depth(pixelformat);
    if (pixels == NULL || depth <= 0) {
        return 0;
    }
    offset = index * (size_t)depth;
    pixel = pixels + offset;

    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
        return pixel[3] == 0u ? 1 : 0;
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
        return pixel[0] == 0u ? 1 : 0;
    case SIXEL_PIXELFORMAT_GA88:
        return pixel[1] == 0u ? 1 : 0;
    case SIXEL_PIXELFORMAT_AG88:
        return pixel[0] == 0u ? 1 : 0;
    default:
        return 0;
    }
}

static int
sixel_encoder_6delta_accumulation_requested(
    sixel_encoder_t const *encoder)
{
    if (encoder == NULL) {
        return 0;
    }
    if (encoder->sixdelta_enabled == 0) {
        return 0;
    }

    return sixel_encoder_resolve_transparent_policy(encoder)
        == SIXEL_ALPHA_POLICY_KEEP ? 1 : 0;
}

static int
sixel_encoder_6delta_accumulation_active(sixel_encoder_t const *encoder)
{
    if (sixel_encoder_6delta_accumulation_requested(encoder) == 0) {
        return 0;
    }

    return encoder->accumulation_valid != 0 &&
        encoder->accumulation_color_definition ==
            encoder->output_color_definition &&
        encoder->accumulation_colorspace == encoder->output_colorspace;
}

/* Configuration remains a request: resolve auto after all environment and
 * explicit assignments so suffix order cannot change the metric. */
static int
sixel_encoder_delta_metric(sixel_encoder_t const *encoder)
{
    return encoder->sixdelta_metric == SIXEL_DELTA_METRIC_AUTO
        ? (encoder->residual_enabled ? SIXEL_DELTA_METRIC_RGB241
                                    : SIXEL_DELTA_METRIC_MAX)
        : encoder->sixdelta_metric;
}

static void
sixel_encoder_residual_defaults(sixel_encoder_t *encoder)
{
    encoder->residual_enabled = 0;
    encoder->residual_override = 0;
    encoder->sixdelta_metric = SIXEL_DELTA_METRIC_AUTO;
    encoder->sixdelta_metric_override = 0;
    encoder->sixdelta_compare = SIXEL_DELTA_COMPARE_TARGET;
    encoder->sixdelta_compare_override = 0;
    encoder->byte_weight = 0u;
    encoder->byte_weight_override = 0;
    encoder->residual_threshold = 1.5;
    encoder->residual_threshold_override = 0;
    encoder->residual_keep_threshold = 0u;
    encoder->residual_keep_override = 0;
    encoder->residual_frames = 3u;
    encoder->residual_frames_override = 0;
    encoder->refresh_frames = 0u;
    encoder->refresh_frames_override = 0;
    encoder->refresh_mask = SIXEL_REFRESH_MASK_BLUENOISE;
    encoder->refresh_mask_override = 0;
    memset(encoder->refresh_periods, 0, sizeof(encoder->refresh_periods));
    encoder->refresh_floor = 0u;
    encoder->refresh_floor_override = 0;
    encoder->refresh_curve = 0u;
    encoder->refresh_curve_override = 0;
    encoder->refresh_spatial = 0u;
    encoder->refresh_spatial_override = 0;
}

static int
sixel_encoder_refresh_enabled(sixel_encoder_t const *encoder)
{
    return encoder->refresh_frames != 0u || encoder->refresh_periods[3] != 0u;
}

/* The staged Vulkan path compacts borrowed coordinates before submission.
 * Metal requires shared storage to pass the original frame to the device. */
static int
sixel_encoder_can_share_samples(sixel_frame_t *frame, void const *pixels)
{
#if defined(HAVE_VULKAN) && !defined(HAVE_METAL)
    return pixels && pixels == sixel_frame_get_pixels(frame);
#else
    return sixel_frame_metal_pixels(frame, pixels) != NULL;
#endif
}

/* The ordinary masked CPU writer can consume this frame directly.
 * Keep retained output and gamut-aimed application on their own paths. */
static int
sixel_encoder_shared_masked_kmeans(sixel_encoder_t const *encoder)
{
    int cluster_space;

    cluster_space = sixel_encoder_cluster_space(encoder);
    return (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
            encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        (encoder->working->space == SIXEL_COLORSPACE_SRGB ||
         (encoder->working->space == SIXEL_COLORSPACE_SRGB_LINEAR &&
          (encoder->working_icc != NULL || encoder->clustering_icc != NULL))) &&
        (cluster_space == SIXEL_COLORSPACE_SRGB ||
         (cluster_space == SIXEL_COLORSPACE_SRGB_LINEAR &&
          (encoder->clustering_icc != NULL || encoder->working_icc != NULL))) &&
        encoder->gamut_mapper == NULL &&
        encoder->output_gamut_diffusion == SIXEL_TARGET_COLOR_AIM_SOURCE &&
        encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
        encoder->lut_policy == SIXEL_LUT_POLICY_NONE &&
        encoder->palette_binning_override &&
        encoder->palette_binning_policy == SIXEL_PALETTE_BINNING_SOFT &&
        !encoder->sixdelta_enabled && !encoder->residual_enabled &&
        !sixel_encoder_refresh_enabled(encoder) &&
        !encoder->fdrcs && !encoder->ormode && !encoder->output_is_png &&
        sixel_encoder_gpu_kmeans(encoder);
}

/* Spatial analysis measures the target in the legacy sRGB output domain. */
static int
sixel_encoder_float_refresh_supported(sixel_encoder_t const *encoder)
{
    return sixel_encoder_refresh_enabled(encoder) &&
        !encoder->residual_enabled &&
        (!encoder->refresh_spatial ||
         (sixel_color_geometry(encoder->working->space) != NULL &&
          encoder->working_icc == NULL &&
          encoder->output_colorspace == SIXEL_COLORSPACE_SRGB &&
          encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
          encoder->output_icc == NULL)) &&
        sixel_encoder_delta_metric(encoder) != SIXEL_DELTA_METRIC_RGB241 &&
        !encoder->ormode;
}

static SIXELSTATUS
sixel_encoder_validate_residual(sixel_encoder_t const *encoder,
    int attached_repair)
{
    int diffuse;
    int dither_limited;
    int spatial_supported;
    int needs_float;

#if SIXEL_ENABLE_THREADS
    spatial_supported = encoder->refresh_floor == 4u &&
        (encoder->refresh_curve == 1u || encoder->refresh_periods[3] != 0u);
#else
    spatial_supported = 0;
#endif
    if (encoder->refresh_mask == SIXEL_REFRESH_MASK_HORIZONTAL8 &&
            sixel_encoder_refresh_enabled(encoder) &&
            (encoder->refresh_curve > 1u ||
             encoder->refresh_periods[3] != 0u)) {
        sixel_helper_set_additional_message(
            "refresh_mask=horizontal8 requires A0/A1 and "
            "option-selected periods.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->refresh_spatial && sixel_encoder_refresh_enabled(encoder) &&
            !spatial_supported) {
        sixel_helper_set_additional_message(
            "spatial refresh requires threads and refresh_floor=4. "
            "Use refresh_curve=1 for a fixed frame period.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (!encoder->residual_enabled && !sixel_encoder_refresh_enabled(encoder) &&
            sixel_encoder_delta_metric(encoder) != SIXEL_DELTA_METRIC_RGB241) {
        return SIXEL_OK;
    }
    /* Refresh thresholds are supported by all RGB8 dither routes.
     * R1 and rgb241 keep their narrower application set.
     * The GPU policy can be admitted after this option. Accept requested
     * LSO2 here; the frame check rejects it if it resolves to the CPU. */
    dither_limited = encoder->residual_enabled ||
        sixel_encoder_delta_metric(encoder) == SIXEL_DELTA_METRIC_RGB241;
    diffuse = encoder->method_for_diffuse;
    needs_float = encoder->precision_requested ==
            SIXEL_OPTION_PRECISION_FLOAT32 ||
        encoder->working->space != SIXEL_COLORSPACE_SRGB ||
        encoder->output_colorspace != SIXEL_COLORSPACE_SRGB ||
        encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY;
    if (encoder->update_policy != SIXEL_UPDATE_POLICY_DELTA ||
            encoder->palette_type == SIXEL_PALETTETYPE_HLS ||
            (dither_limited && (needs_float ||
             (diffuse != SIXEL_DIFFUSE_AUTO &&
              diffuse != SIXEL_DIFFUSE_NONE &&
              diffuse != SIXEL_DIFFUSE_A_DITHER &&
              diffuse != SIXEL_DIFFUSE_X_DITHER &&
              diffuse != SIXEL_DIFFUSE_BLUENOISE_DITHER &&
              diffuse != SIXEL_DIFFUSE_LSO2)))) {
        sixel_helper_set_additional_message(
            "delta residual/rgb241 requires gamma RGB8, RGB output "
            "and none, a_dither, x_dither, bluenoise or GPU lso2 dither.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (needs_float &&
            (encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
             !sixel_encoder_float_refresh_supported(encoder))) {
        sixel_helper_set_additional_message(
            "FP32 delta refresh requires the max metric and RGB SIXEL. "
            "Spatial refresh requires a named workspace and legacy sRGB.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (sixel_encoder_refresh_enabled(encoder) &&
            (encoder->residual_enabled || encoder->progressive_enabled ||
             attached_repair)) {
        sixel_helper_set_additional_message(
            "delta refresh cannot combine with residual/progressive.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->residual_enabled &&
            (sixel_encoder_delta_metric(encoder) != SIXEL_DELTA_METRIC_RGB241 ||
             encoder->progressive_enabled || attached_repair)) {
        sixel_helper_set_additional_message(
            "delta residual requires rgb241 and no progressive context.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static int
sixel_encoder_resolve_6delta_plane(sixel_encoder_t const *encoder,
    int view_width, int view_height, int *plane_width_out,
    int *plane_height_out, int *origin_x_out, int *origin_y_out);

/* Analyze the preprocessed target before output can write a cursor prefix.
 * Palette construction and lookup do not participate in this measurement. */
static SIXELSTATUS
sixel_encoder_prepare_residual(sixel_encoder_t *encoder,
    sixel_frame_t *frame, sixel_dither_t const *dither)
{
    sixel_frame_transparency_t transparency;
    unsigned char const *target;
    unsigned char const *acc;
    unsigned char const *valid;
    unsigned int threshold, period;
    unsigned int const *periods;
    size_t i, count;
    int width, height, plane_width, plane_height, origin_x, origin_y;
    int history_valid;
    SIXELSTATUS status;

    if (!encoder->residual_enabled && !sixel_encoder_refresh_enabled(encoder) &&
            sixel_encoder_delta_metric(encoder) != SIXEL_DELTA_METRIC_RGB241) {
        return SIXEL_OK;
    }
    status = sixel_encoder_validate_residual(encoder,
        encoder->progressive_context != NULL);
    if (status != SIXEL_OK) return status;
    width = sixel_frame_get_width(frame);
    height = sixel_frame_get_height(frame);
    if (width <= 0 || height <= 0 ||
            (!(sixel_frame_format(frame) == SIXEL_PIXELFORMAT_RGB888 &&
               sixel_frame_get_colorspace(frame) == SIXEL_COLORSPACE_SRGB &&
               !dither->use_rgb101_palette) &&
             !(SIXEL_WORKFORMAT_IS_FLOAT32(sixel_frame_format(frame)) &&
               sixel_encoder_float_refresh_supported(encoder) &&
               dither->use_rgb101_palette)) ||
            ((encoder->residual_enabled ||
              sixel_encoder_delta_metric(encoder) ==
                  SIXEL_DELTA_METRIC_RGB241) &&
             dither->method_for_diffuse != SIXEL_DIFFUSE_NONE &&
             dither->method_for_diffuse != SIXEL_DIFFUSE_A_DITHER &&
             dither->method_for_diffuse != SIXEL_DIFFUSE_X_DITHER &&
             dither->method_for_diffuse != SIXEL_DIFFUSE_BLUENOISE_DITHER &&
             !(dither->method_for_diffuse == SIXEL_DIFFUSE_LSO2 &&
               dither->diffuse_on_gpu))) {
        sixel_helper_set_additional_message(
            "delta residual/rgb241 needs an RGB8 target and "
            "none, a_dither, x_dither, bluenoise or GPU lso2 application.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (!encoder->residual_enabled && !sixel_encoder_refresh_enabled(encoder))
        return SIXEL_OK;
    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (status != SIXEL_OK) return status;
    count = (size_t)width * height;
    if (transparency.transparent_mask != NULL) {
        if (transparency.transparent_mask_size < count) return SIXEL_BAD_INPUT;
        for (i = 0; i < count; ++i) {
            if (transparency.transparent_mask[i]) {
                sixel_helper_set_additional_message(
                    "delta residual requires an opaque target.");
                return SIXEL_BAD_ARGUMENT;
            }
        }
    }
    if (sixel_encoder_refresh_enabled(encoder)) {
        /* Base refresh needs no color analysis; optional spatial adaptation
         * adds an independent producer. Keep the clock local to the last
         * successfully presented rectangle; switching regions reevaluates
         * the new region at T0 without erasing the rest of the retained plane.
         * This bounded state deliberately favors correctness over reusing
         * clocks across alternating or overlapping damage rectangles. */
        if (!sixel_encoder_resolve_6delta_plane(encoder, width, height,
                &plane_width, &plane_height, &origin_x, &origin_y)) {
            sixel_helper_set_additional_message(
                "delta refresh rectangle does not fit the retained plane.");
            return SIXEL_BAD_ARGUMENT;
        }
        history_valid = sixel_encoder_6delta_accumulation_active(encoder) &&
            encoder->accumulation_width == plane_width &&
            encoder->accumulation_height == plane_height;
        periods = encoder->refresh_periods[3] ?
            encoder->refresh_periods : NULL;
        period = periods != NULL ? periods[3] : encoder->refresh_frames;
        encoder->residual_state.refresh_mask = encoder->refresh_mask;
        sixel_delta_refresh_prepare(&encoder->residual_state,
            width, height, origin_x, origin_y, period, history_valid);
        sixel_delta_refresh_adapt(&encoder->residual_state,
            origin_x, origin_y, period, encoder->refresh_floor,
            encoder->refresh_curve, periods);
        if (encoder->refresh_spatial) {
            status = sixel_refresh_spatial_prepare_frame(
                &encoder->refresh_spatial_state, encoder->allocator, frame,
                encoder->gpu_policy, &encoder->residual_state,
                period, encoder->refresh_spatial, periods);
            if (status != SIXEL_OK) return status;
        }
        sixel_trace_topic_message("delta_refresh",
            "LSXREF1|frame=%llu|period=%u|selected=%lu|pixels=%lu",
            (unsigned long long)
                encoder->residual_state.refresh_next_frame,
            period, (unsigned long)encoder->residual_state.selected_pixels,
            (unsigned long)count);
        return SIXEL_OK;
    }
    if (encoder->sixdelta_origin_x || encoder->sixdelta_origin_y ||
            (encoder->sixdelta_plane_width &&
             (encoder->sixdelta_plane_width != width ||
              encoder->sixdelta_plane_height != height))) {
        sixel_helper_set_additional_message(
            "delta residual requires a full-plane frame at origin zero.");
        return SIXEL_BAD_ARGUMENT;
    }
    threshold = encoder->sixdelta_threshold < encoder->sixdelta_threshold_limit
        ? encoder->sixdelta_threshold : encoder->sixdelta_threshold_limit;
    target = sixel_frame_get_pixels(frame);
    acc = NULL;
    valid = NULL;
    if (threshold && sixel_encoder_6delta_accumulation_active(encoder) &&
            encoder->accumulation_width == width &&
            encoder->accumulation_height == height &&
            encoder->accumulation_pixels_size >= count * 3u &&
            encoder->accumulation_valid_mask_size >= count) {
        acc = encoder->accumulation_pixels;
        valid = encoder->accumulation_valid_mask;
    }
    sixel_delta_residual_prepare(&encoder->residual_state, target, acc, valid,
        width, height, encoder->residual_threshold, encoder->residual_frames,
        encoder->residual_keep_threshold);
    if (encoder->verbose) {
        fprintf(stderr,
            "delta: residual=1 metric=rgb241 T=%u H=%g K=%u F=%u "
            "selected=%lu/%lu\n", threshold, encoder->residual_threshold,
            encoder->residual_keep_threshold, encoder->residual_frames,
            (unsigned long)encoder->residual_state.selected_pixels,
            (unsigned long)count);
    }
    return SIXEL_OK;
}

static int
sixel_encoder_6delta_reserves_alpha_key(
    sixel_encoder_t const *encoder)
{
    return sixel_encoder_6delta_accumulation_active(encoder);
}

/*
 * Palette construction for a frame prepared ahead of the previous frame's
 * output cannot read the retained history the output is still updating; the
 * frame state then carries the decision the caller predicted.
 */
static int
sixel_encoder_6delta_reserves_alpha_key_for(
    sixel_encoder_t const *encoder,
    sixel_palette_frame_state_t const *palette_state)
{
    if (palette_state != NULL && palette_state->delta_alpha_key >= 0) {
        return palette_state->delta_alpha_key;
    }

    return sixel_encoder_6delta_reserves_alpha_key(encoder);
}

static SIXELSTATUS
sixel_encoder_ensure_accumulation_mask(sixel_encoder_t *encoder,
                                       size_t pixel_count)
{
    unsigned char *resized;

    resized = NULL;
    if (encoder == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (pixel_count == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->accumulation_mask != NULL &&
        encoder->accumulation_mask_size >= pixel_count) {
        return SIXEL_OK;
    }

    resized = (unsigned char *)sixel_allocator_realloc(
        encoder->allocator,
        encoder->accumulation_mask,
        pixel_count);
    if (resized == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_ensure_accumulation_mask: "
            "sixel_allocator_realloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    encoder->accumulation_mask = resized;
    encoder->accumulation_mask_size = pixel_count;

    return SIXEL_OK;
}


static int
sixel_encoder_frame_mask_covers_pixel(
    sixel_frame_transparency_t const *transparency,
    size_t pixel_count,
    size_t index)
{
    if (transparency == NULL ||
        transparency->transparent_mask == NULL ||
        transparency->transparent_mask_size < pixel_count) {
        return 0;
    }

    return transparency->transparent_mask[index] != 0u ? 1 : 0;
}

static int
sixel_encoder_frame_alpha_covers_pixel(
    sixel_frame_transparency_t const *transparency,
    sixel_frame_pixels_view_t const *view,
    size_t index)
{
    if (transparency == NULL || view == NULL ||
        transparency->alpha_zero_is_transparent == 0) {
        return 0;
    }

    return sixel_encoder_pixel_alpha_is_zero(view->pixels,
                                             view->pixelformat,
                                             index);
}

/*
 * Resolve the retained plane geometry for a frame of VIEW_WIDTH x VIEW_HEIGHT.
 * Callers that never declare a plane keep the historical behaviour, where the
 * plane is exactly the frame and the origin is the top-left corner.  Returns 0
 * when the declared plane cannot host the frame at the requested origin; the
 * caller then encodes the frame without any 6delta keep rather than comparing
 * against unrelated plane pixels.
 */
static int
sixel_encoder_resolve_6delta_plane(
    sixel_encoder_t const *encoder,
    int view_width,
    int view_height,
    int *plane_width_out,
    int *plane_height_out,
    int *origin_x_out,
    int *origin_y_out)
{
    int plane_width;
    int plane_height;
    int origin_x;
    int origin_y;

    if (encoder == NULL || view_width <= 0 || view_height <= 0) {
        return 0;
    }
    plane_width = encoder->sixdelta_plane_width;
    plane_height = encoder->sixdelta_plane_height;
    origin_x = encoder->sixdelta_origin_x;
    origin_y = encoder->sixdelta_origin_y;
    if (plane_width <= 0 || plane_height <= 0) {
        plane_width = view_width;
        plane_height = view_height;
        origin_x = 0;
        origin_y = 0;
    }
    if (origin_x < 0 || origin_y < 0) {
        return 0;
    }
    if (origin_x >= plane_width || origin_y >= plane_height) {
        return 0;
    }
    if (view_width > plane_width - origin_x ||
        view_height > plane_height - origin_y) {
        return 0;
    }
    if (plane_width_out != NULL) {
        *plane_width_out = plane_width;
    }
    if (plane_height_out != NULL) {
        *plane_height_out = plane_height;
    }
    if (origin_x_out != NULL) {
        *origin_x_out = origin_x;
    }
    if (origin_y_out != NULL) {
        *origin_y_out = origin_y;
    }

    return 1;
}

/* Byte length of an RGB888 plane, or 0 when the extents overflow. */
static size_t
sixel_encoder_6delta_plane_rgb_bytes(int plane_width, int plane_height)
{
    size_t pixel_count;

    if (plane_width <= 0 || plane_height <= 0) {
        return 0u;
    }
    if ((size_t)plane_width > SIZE_MAX / (size_t)plane_height) {
        return 0u;
    }
    pixel_count = (size_t)plane_width * (size_t)plane_height;
    if (pixel_count > SIZE_MAX / 3u) {
        return 0u;
    }

    return pixel_count * 3u;
}

static SIXELSTATUS
sixel_encoder_bind_transparent_mask(
    sixel_encoder_t *encoder,
    sixel_dither_t *dither,
    sixel_frame_t const *frame)
{
    SIXELSTATUS status;
    sixel_frame_pixels_view_t view;
    sixel_frame_transparency_t transparency;
    size_t pixel_count;
    size_t plane_rgb_size;
    size_t plane_pixel_count;
    size_t index;
    int plane_width;
    int plane_height;
    int origin_x;
    int origin_y;
    int sixdelta_active;
    int alpha_covers;
    int frame_mask_covers;
    int mask_has_hit;
    int omission_index;

    status = SIXEL_FALSE;
    memset(&view, 0, sizeof(view));
    memset(&transparency, 0, sizeof(transparency));
    pixel_count = 0u;
    plane_rgb_size = 0u;
    plane_pixel_count = 0u;
    index = 0u;
    plane_width = 0;
    plane_height = 0;
    origin_x = 0;
    origin_y = 0;
    sixdelta_active = 0;
    alpha_covers = 0;
    frame_mask_covers = 0;
    mask_has_hit = 0;
    if (dither == NULL) {
        return SIXEL_OK;
    }
    sixel_dither_clear_pipeline_transparent_mask_hint(dither);
    sixel_dither_clear_pipeline_accumulation_buffer_hint(dither);
    sixel_dither_set_pipeline_accumulation_result_enabled(
        dither,
        sixel_encoder_6delta_accumulation_requested(encoder));
#if defined(HAVE_METAL)
    /* Resolve keeps in the working space and commit the selected wire
     * colors on Metal. Profile transforms need no shader representation
     * for this stage because the palette already carries their result. */
    dither->pipeline_accumulation_metal =
        dither->pipeline_accumulation_result_enabled &&
        dither->use_rgb101_palette && encoder->presentation == NULL &&
        (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        sixel_encoder_native_delta_cpu_lookup(encoder);
#endif

    /*
     * Reuse frame-owned masks unless accumulation mode needs a combined mask.
     * The dither object owns only a borrowed mask pointer, so encoder-owned
     * storage keeps the synthetic accumulation mask alive for the encode call.
     */
    if (frame == NULL || (dither->keycolor < 0 &&
            encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR &&
            !(!encoder->ormode &&
              (dither->pixelformat & SIXEL_FORMATTYPE_PALETTE) &&
              sixel_encoder_frame_has_transparent_mask(frame)) &&
            !(dither->use_rgb101_palette &&
              (encoder->color_option == SIXEL_COLOR_OPTION_MAPFILE ||
               encoder->color_option == SIXEL_COLOR_OPTION_BUILTIN))) ||
            dither->keycolor >= SIXEL_PALETTE_MAX) {
        return SIXEL_OK;
    }
    /* Fixed native tables omit by a separate mask, not by removing a color.
     * Index zero is only a placeholder for omitted pixels; keycolor remains
     * negative so all fixed entries participate in ordinary lookup. */
    omission_index = dither->keycolor < 0 ? 0 : dither->keycolor;
    status = sixel_encoder_frame_get_pixels_view(frame, &view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (view.width <= 0 || view.height <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    if ((size_t)view.width > SIZE_MAX / (size_t)view.height) {
        return SIXEL_BAD_ARGUMENT;
    }
    pixel_count = (size_t)view.width * (size_t)view.height;
    if (pixel_count > SIZE_MAX / 3u) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR) {
        /* High-color already reserves register 255 for omitted cells. Keep
         * source coverage separate from its changing paint palette; never
         * allocate another transparent color or manufacture delta history. */
        if (transparency.transparent_mask != NULL) {
            if (transparency.transparent_mask_size < pixel_count) {
                sixel_helper_set_additional_message(
                    "high-color source mask does not cover the frame.");
                return SIXEL_BAD_INPUT;
            }
            sixel_dither_set_pipeline_transparent_mask_hint(dither,
                transparency.transparent_mask, pixel_count, 255);
        }
        return SIXEL_OK;
    }

    /*
     * The retained plane is compared by plane geometry, not by frame geometry:
     * a smaller damage rectangle placed inside a declared plane is a valid
     * 6delta frame as long as it fits.
     */
    sixdelta_active =
        sixel_encoder_6delta_accumulation_active(encoder) &&
        sixel_encoder_resolve_6delta_plane(encoder,
                                           view.width,
                                           view.height,
                                           &plane_width,
                                           &plane_height,
                                           &origin_x,
                                           &origin_y);
    if (sixdelta_active) {
        plane_rgb_size = sixel_encoder_6delta_plane_rgb_bytes(plane_width,
                                                              plane_height);
        plane_pixel_count = plane_rgb_size / 3u;
        sixdelta_active =
            plane_rgb_size != 0u &&
            encoder->accumulation_width == plane_width &&
            encoder->accumulation_height == plane_height &&
            encoder->accumulation_pixels != NULL &&
            encoder->accumulation_pixels_size >= plane_rgb_size &&
            encoder->accumulation_valid_mask != NULL &&
            encoder->accumulation_valid_mask_size >= plane_pixel_count;
    }

    if (!sixdelta_active) {
        if (sixel_encoder_frame_get_transparent_mask_pixels(frame,
                                                            &pixel_count)) {
            sixel_dither_set_pipeline_transparent_mask_hint(
                dither,
                transparency.transparent_mask,
                pixel_count,
                /* Fixed palettes have no spare slot. Masked samples receive
                 * a placeholder; the body writer omits them by source mask,
                 * while visible samples can still select every palette entry.
                 */
                omission_index);
        }
        return SIXEL_OK;
    }

    if (transparency.transparent_mask == NULL &&
        transparency.alpha_zero_is_transparent == 0) {
        sixel_dither_set_pipeline_accumulation_buffer_hint(
            dither,
            encoder->accumulation_pixels,
            encoder->accumulation_pixels_size,
            encoder->accumulation_valid_mask,
            encoder->accumulation_valid_mask_size,
            plane_width,
            plane_height,
            origin_x,
            origin_y,
            view.width,
            view.height,
            omission_index,
            encoder->sixdelta_enabled,
            encoder->sixdelta_threshold < encoder->sixdelta_threshold_limit
                ? encoder->sixdelta_threshold
                : encoder->sixdelta_threshold_limit,
            encoder->sixdelta_error_mode);
        return SIXEL_OK;
    }
    status = sixel_encoder_ensure_accumulation_mask(encoder, pixel_count);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    for (index = 0u; index < pixel_count; ++index) {
        frame_mask_covers = sixel_encoder_frame_mask_covers_pixel(
            &transparency,
            pixel_count,
            index);
        alpha_covers = sixel_encoder_frame_alpha_covers_pixel(
            &transparency,
            &view,
            index);
        encoder->accumulation_mask[index] =
            (unsigned char)((frame_mask_covers != 0 ||
                             alpha_covers != 0) ? 1 : 0);
        if (encoder->accumulation_mask[index] != 0u) {
            mask_has_hit = 1;
        }
    }

    if (mask_has_hit != 0) {
        sixel_dither_set_pipeline_transparent_mask_hint(
            dither,
            encoder->accumulation_mask,
            pixel_count,
            omission_index);
    }
    sixel_dither_set_pipeline_accumulation_buffer_hint(
        dither,
        encoder->accumulation_pixels,
        encoder->accumulation_pixels_size,
        encoder->accumulation_valid_mask,
        encoder->accumulation_valid_mask_size,
        plane_width,
        plane_height,
        origin_x,
        origin_y,
        view.width,
        view.height,
        omission_index,
        encoder->sixdelta_enabled,
        encoder->sixdelta_threshold < encoder->sixdelta_threshold_limit
            ? encoder->sixdelta_threshold : encoder->sixdelta_threshold_limit,
        encoder->sixdelta_error_mode);
    status = SIXEL_OK;
    return status;
}

/*
 * Grow or reset the retained plane so it matches PLANE_WIDTH x PLANE_HEIGHT.
 * A fresh plane starts fully invalid: pixels the terminal has never been sent
 * must not be kept, and only the frames encoded afterwards mark them valid.
 */
static SIXELSTATUS
sixel_encoder_reset_6delta_plane(sixel_encoder_t *encoder,
    int plane_width, int plane_height)
{
    sixel_retained_plane_description_t description;
    void *object;
    SIXELSTATUS status;

    if (encoder == NULL || plane_width <= 0 || plane_height <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->retained_plane == NULL) {
        object = NULL;
        status = sixel_retained_plane_factory_new(encoder->allocator, &object);
        if (SIXEL_FAILED(status)) return status;
        encoder->retained_plane = object;
    }
    description.width = plane_width;
    description.height = plane_height;
    description.color_definition = encoder->output_color_definition;
    description.colorspace = encoder->output_colorspace;
    status = encoder->retained_plane->vtbl->configure(encoder->retained_plane,
        &description);
    if (SIXEL_FAILED(status)) return status;
    status = encoder->retained_plane->vtbl->invalidate(encoder->retained_plane,
        SIXEL_RETAINED_GEOMETRY);
    if (SIXEL_FAILED(status)) return status;
    /* Rebind synchronous legacy aliases without an allocation after the
     * component's atomic configure. Only the component owns these buffers. */
    status = sixel_retained_plane_legacy_map(encoder->retained_plane,
        &encoder->accumulation_pixels, &encoder->accumulation_valid_mask);
    if (SIXEL_FAILED(status)) return status;
    encoder->accumulation_pixels_size =
        (size_t)plane_width * (size_t)plane_height * 3;
    encoder->accumulation_valid_mask_size =
        (size_t)plane_width * (size_t)plane_height;
    encoder->accumulation_width = plane_width;
    encoder->accumulation_height = plane_height;
    encoder->accumulation_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    encoder->accumulation_color_definition = encoder->output_color_definition;
    encoder->accumulation_colorspace = encoder->output_colorspace;
    sixel_retained_plane_legacy_unmap(encoder->retained_plane);
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_update_accumulation_from_frame(
    sixel_encoder_t *encoder,
    sixel_frame_t const *frame,
    sixel_dither_t *dither)
{
#if defined(HAVE_METAL)
    sixel_indexed_frame_description_t description;
    sixel_retained_update_stats_t stats;
#endif
    SIXELSTATUS status;
    unsigned char *current_rgb;
    unsigned char const *encoded_mask;
    unsigned char const *encoded_rgb;
    sixel_frame_pixels_view_t view;
    sixel_frame_transparency_t transparency;
    size_t current_size;
    size_t pixel_count;
    size_t plane_rgb_size;
    size_t plane_pixel_count;
    size_t encoded_mask_size;
    size_t encoded_rgb_size;
    size_t index;
    size_t plane_index;
    size_t plane_row_base;
    size_t painted_pixels;
    int plane_width;
    int plane_height;
    int origin_x;
    int origin_y;
    int row;
    int column;
    int plane_matches;
    int keep_previous;
    int indexed_update;
    int approximate;
    unsigned char const *keep_mask;
    unsigned char const *covered_mask;
    unsigned char *paint_marks;
    int alpha_test;

    approximate = 0;
    painted_pixels = 0u;
    keep_mask = NULL;
    covered_mask = NULL;
    paint_marks = NULL;
    alpha_test = 0;
    status = SIXEL_FALSE;
    current_rgb = NULL;
    encoded_mask = NULL;
    encoded_rgb = NULL;
    memset(&view, 0, sizeof(view));
    memset(&transparency, 0, sizeof(transparency));
    current_size = 0u;
    pixel_count = 0u;
    plane_rgb_size = 0u;
    plane_pixel_count = 0u;
    encoded_mask_size = 0u;
    encoded_rgb_size = 0u;
    index = 0u;
    plane_index = 0u;
    plane_row_base = 0u;
    plane_width = 0;
    plane_height = 0;
    origin_x = 0;
    origin_y = 0;
    row = 0;
    column = 0;
    plane_matches = 0;
    keep_previous = 0;
    indexed_update = 0;

    /*
     * The RGB retained plane exists only for 6delta.  Plain P2=1
     * transparency is a terminal-side composition rule: it needs a keycolor
     * in the emitted frame, but it does not need libsixel to remember the
     * previously displayed RGB plane.
     */
    if (encoder == NULL || frame == NULL ||
        sixel_encoder_6delta_accumulation_requested(encoder) == 0) {
        return SIXEL_OK;
    }

    status = sixel_encoder_frame_get_pixels_view(frame, &view);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_encoder_compute_rgb888_buffer_bytes(view.width,
                                                       view.height,
                                                       &current_size);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    pixel_count = current_size / 3u;
    if (pixel_count == 0u) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    if (encoder->presentation != NULL && encoder->presentation->video_pair) {
        status = sixel_presentation_capture_owned(encoder->presentation,
            view.width, view.height);
        if (status != SIXEL_OK) goto end;
    }

    /*
     * A frame that does not fit the declared plane cannot describe what the
     * terminal shows, so drop the whole plane rather than recording a
     * misaligned update that later frames would keep against.
     */
    if (!sixel_encoder_resolve_6delta_plane(encoder,
                                            view.width,
                                            view.height,
                                            &plane_width,
                                            &plane_height,
                                            &origin_x,
                                            &origin_y)) {
        sixel_encoder_invalidate_6delta_plane_owned(encoder);
        status = SIXEL_OK;
        goto end;
    }
    plane_rgb_size = sixel_encoder_6delta_plane_rgb_bytes(plane_width,
                                                          plane_height);
    if (plane_rgb_size == 0u) {
        sixel_encoder_invalidate_6delta_plane_owned(encoder);
        status = SIXEL_OK;
        goto end;
    }
    plane_pixel_count = plane_rgb_size / 3u;

    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    encoded_mask = sixel_dither_get_pipeline_accumulation_result_mask(
        dither,
        &encoded_mask_size);
    encoded_rgb = sixel_dither_get_pipeline_accumulation_result_rgb(
        dither,
        &encoded_rgb_size);
    /* Only Metal can publish a retained update from palette indexes. */
#if defined(HAVE_METAL)
    indexed_update = dither != NULL &&
        dither->pipeline_accumulation_result_rgb != NULL &&
        dither->pipeline_accumulation_index_count == pixel_count;
#endif
    if (!indexed_update &&
            (encoded_rgb == NULL || encoded_rgb_size < current_size)) {
        goto missing_emitted_colors;
    }

    plane_matches =
        encoder->accumulation_pixels != NULL &&
        encoder->accumulation_valid != 0 &&
        encoder->accumulation_color_definition ==
            encoder->output_color_definition &&
        encoder->accumulation_colorspace == encoder->output_colorspace &&
        encoder->accumulation_width == plane_width &&
        encoder->accumulation_height == plane_height &&
        encoder->accumulation_pixels_size == plane_rgb_size;

    if (!plane_matches) {
        status = sixel_encoder_reset_6delta_plane(encoder,
                                                  plane_width,
                                                  plane_height);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    /*
     * Keep the reset helper's allocation contract explicit at the use site.
     * Besides guarding future helper changes, this lets static analyzers prove
     * that the retained plane below is large enough for every frame update.
     */
    if (encoder->accumulation_pixels == NULL ||
        encoder->accumulation_pixels_size < plane_rgb_size) {
        sixel_helper_set_additional_message(
            "sixel_encoder_update_accumulation_from_frame: "
            "accumulation plane is unavailable.");
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    if (encoder->accumulation_valid_mask == NULL ||
            encoder->accumulation_valid_mask_size < plane_pixel_count) {
        status = SIXEL_LOGIC_ERROR;
        goto end;
    }

    /*
     * Retained accumulation must describe the image plane that a P2=1
     * terminal will actually show after this frame.  The dither stage may
     * add transparent pixels after palette lookup, so prefer its final
     * mask when it is available.  Painted pixels must advance to the
     * quantized palette RGB that was emitted, not the pre-quantized source
     * RGB, otherwise the next frame compares against a color the terminal
     * never displayed.  Pixels outside this frame keep whatever the plane
     * already holds.
     */
    /* The per-pixel keep tests below only read these frame-wide facts. */
    keep_mask = encoded_mask != NULL && encoded_mask_size >= pixel_count
        ? encoded_mask : NULL;
    covered_mask = transparency.transparent_mask != NULL &&
        transparency.transparent_mask_size >= pixel_count
        ? transparency.transparent_mask : NULL;
    alpha_test = transparency.alpha_zero_is_transparent != 0;
    paint_marks = encoder->presentation != NULL &&
        encoder->presentation->video_pair
        ? encoder->presentation->ordinary_paint : NULL;
#if defined(HAVE_METAL)
    if (indexed_update) {
        memset(&description, 0, sizeof(description));
        description.width = view.width;
        description.height = view.height;
        description.origin_x = origin_x;
        description.origin_y = origin_y;
        if (covered_mask == NULL && !alpha_test && paint_marks == NULL &&
                sixel_retained_plane_legacy_metal(encoder->retained_plane,
                    &description, dither->pipeline_accumulation_result_rgb,
                    keep_mask, dither->pipeline_accumulation_wire,
                    &stats) == SIXEL_OK) {
            status = sixel_retained_plane_legacy_rebind(
                encoder->retained_plane, &encoder->accumulation_pixels,
                &encoder->accumulation_valid_mask);
            if (status != SIXEL_OK) goto end;
            approximate = stats.refinement_needed;
            painted_pixels = stats.painted_pixels;
            goto published;
        }
        /* Expand the indexes in place before falling back to the CPU copy. */
        sixel_dither_expand_pipeline_accumulation_indexes(dither);
        encoded_rgb = sixel_dither_get_pipeline_accumulation_result_rgb(
            dither, &encoded_rgb_size);
    }
    if (encoded_rgb == NULL || encoded_rgb_size < current_size) {
        goto missing_emitted_colors;
    }
#endif
    status = sixel_retained_plane_legacy_map(encoder->retained_plane,
        &encoder->accumulation_pixels, &encoder->accumulation_valid_mask);
    if (SIXEL_FAILED(status)) goto end;
    for (row = 0; row < view.height; ++row) {
        plane_row_base = (size_t)(origin_y + row) * (size_t)plane_width
            + (size_t)origin_x;
        for (column = 0; column < view.width; ++column) {
            index = (size_t)row * (size_t)view.width + (size_t)column;
            plane_index = plane_row_base + (size_t)column;
            keep_previous =
                (keep_mask != NULL && keep_mask[index] != 0u) ||
                (covered_mask != NULL && covered_mask[index] != 0u) ||
                (alpha_test && sixel_encoder_pixel_alpha_is_zero(
                    view.pixels, view.pixelformat, index));
            if (keep_previous != 0) {
                if (encoded_mask != NULL && encoded_mask_size > index &&
                        (encoded_mask[index] & 2u) != 0u) {
                    approximate = 1;
                }
                continue;
            }
            if (paint_marks != NULL) {
                paint_marks[index] = 1;
            }
            ++painted_pixels;
            memcpy(encoder->accumulation_pixels + plane_index * 3u,
                   encoded_rgb + index * 3u,
                   3u);
            encoder->accumulation_valid_mask[plane_index] = 1u;
        }
    }
    sixel_retained_plane_legacy_unmap(encoder->retained_plane);
#if defined(HAVE_METAL)
published:
#endif
    encoder->accumulation_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    encoder->accumulation_color_definition =
        encoder->output_color_definition;
    encoder->accumulation_colorspace = encoder->output_colorspace;
    encoder->accumulation_valid = 1;
    /* Small animated regions must not hide approximate keeps elsewhere. */
    encoder->sixdelta_refinement_needed = approximate;
    encoder->sixdelta_painted_pixels = painted_pixels;
    status = SIXEL_OK;
    goto end;

missing_emitted_colors:
    /* Invalidate the plane when the emitted colors are unavailable. Seeding
     * it from source RGB could keep everything and freeze a stale frame. */
    sixel_encoder_invalidate_6delta_plane_owned(encoder);
    status = SIXEL_OK;

end:
    sixel_allocator_free(encoder->allocator, current_rgb);
    return status;
}

/*
 * Promote PAL8 frames with transparent key indices before geometry filters.
 * Clip/resize work on RGB payloads, so the transparent key is converted to a
 * side mask to keep transparency aligned with transformed pixels.
 */
static SIXELSTATUS
sixel_encoder_promote_pal8_transparent_for_geometry(
    sixel_encoder_t *encoder,
    sixel_frame_t *frame)
{
    SIXELSTATUS status;
    int clip_active;
    int scale_active;
    int transparent_index;

    clip_active = (encoder->clipwidth > 0 && encoder->clipheight > 0)
        ? 1
        : 0;
    scale_active = (encoder->pixelwidth >= 0
                    || encoder->pixelheight >= 0
                    || encoder->percentwidth >= 0
                    || encoder->percentheight >= 0)
        ? 1
        : 0;
    if (clip_active == 0 && scale_active == 0) {
        return SIXEL_OK;
    }

    if (sixel_frame_format(frame) != SIXEL_PIXELFORMAT_PAL8) {
        return SIXEL_OK;
    }

    transparent_index = sixel_frame_get_transparent(frame);
    if (transparent_index < 0 || transparent_index >= SIXEL_PALETTE_MAX) {
        return SIXEL_OK;
    }

    status = sixel_frame_convert_workformat(frame, SIXEL_PIXELFORMAT_RGB888);
    if (SIXEL_SUCCEEDED(status)) {
        sixel_frame_set_ncolors(frame, -1);
    }
    return status;
}

/* Collect the -U gamut target options. */
static void
sixel_encoder_target_color_options(sixel_encoder_t const *encoder,
                                   sixel_target_color_options_t *options)
{
    options->aim = encoder->output_gamut_diffusion;
    options->cluster = encoder->output_gamut_samples;
    options->method = encoder->output_gamut_aim_method;
    options->lut_size = SIXEL_TARGET_COLOR_LUT_SIZE_DEFAULT;
    options->tolerance = SIXEL_TARGET_COLOR_TOLERANCE_DEFAULT;
}

static void
sixel_encoder_target_color_axes(sixel_encoder_t const *encoder,
                                sixel_target_color_axes_t *axes)
{
    axes->aim = encoder->output_gamut_diffusion;
    axes->cluster = encoder->output_gamut_samples;
}

/* Build the gamut target evaluator for the current -U endpoint. With
 * diffusion=input and samples=mapped none is needed, so *out stays NULL
 * and every consumer keeps its existing arithmetic. */
static SIXELSTATUS
sixel_encoder_new_target_color(sixel_encoder_t const *encoder,
                               sixel_target_color_t **out)
{
    sixel_target_color_options_t options;

    *out = NULL;
    sixel_encoder_target_color_options(encoder, &options);
    if (options.aim == SIXEL_TARGET_COLOR_AIM_SOURCE &&
            options.cluster == SIXEL_TARGET_COLOR_CLUSTER_SOURCE) {
        return SIXEL_OK;
    }
    return sixel_target_color_new(out, &options,
        encoder->output_color_definition, encoder->output_colorspace,
        encoder->output_icc, encoder->gamut_mapper, encoder->allocator);
}

/* Rebuild the dither's evaluator from the current options on every bind:
 * a cached dither can outlive a later -U change. */
static SIXELSTATUS
sixel_encoder_bind_target_color(sixel_encoder_t const *encoder,
                                sixel_dither_t *dither)
{
    sixel_target_color_t *target;
    SIXELSTATUS status;

    if (dither == NULL) {
        return SIXEL_OK;
    }
    status = sixel_encoder_new_target_color(encoder, &target);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    sixel_dither_set_target_color(dither, target);
    return SIXEL_OK;
}

/* Map only source/sample planes owned by this encode. Error-adjusted
 * diffusion candidates never enter this operation. Hidden pixels retain
 * their original storage and cannot fail a visible-color conversion. */
static SIXELSTATUS
sixel_encoder_map_gamut(sixel_gamut_t const *mapper, sixel_frame_t *frame)
{
    sixel_filter_gamut_config_t config;
    sixel_filter_t *filter;
    SIXELSTATUS status;
    int format, colorspace;

    if (mapper == NULL) {
        return SIXEL_OK;
    }
    config.mapper = mapper;
    filter = NULL;
    status = sixel_filter_factory_create_by_kind(SIXEL_FILTER_KIND_GAMUT,
        &config, &filter);
    if (SIXEL_SUCCEEDED(status)) {
        format = sixel_frame_format(frame);
        colorspace = sixel_frame_get_colorspace(frame);
        sixel_filter_bind_input(filter, &frame, format, colorspace);
        sixel_filter_bind_output(filter, &frame, format, colorspace);
        status = sixel_filter_run(filter, NULL, NULL);
    }
    sixel_filter_free(filter);
    return status;
}

/* Map packed RGB888/RGBA8888 samples through a float staging copy. The
 * alpha-key clustering path keeps the source byte layout; alpha==0 pixels
 * are hidden like masked pixels, and targets are rounded back into the
 * byte cube of the frame colorspace. */
static SIXELSTATUS
sixel_encoder_map_target_bytes(sixel_target_color_t *target,
                               unsigned char *pixels, size_t count,
                               int depth, int colorspace,
                               sixel_frame_transparency_t const *mask,
                               sixel_allocator_t *allocator)
{
    SIXELSTATUS status;
    float *staged;
    unsigned char *hidden;
    double value;
    size_t i;
    int c;

    if (count > SIZE_MAX / (3u * sizeof(float))) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    staged = sixel_allocator_malloc(allocator, count * 3u * sizeof(float));
    hidden = sixel_allocator_calloc(allocator, count, 1u);
    if (staged == NULL || hidden == NULL) {
        sixel_allocator_free(allocator, staged);
        sixel_allocator_free(allocator, hidden);
        return SIXEL_BAD_ALLOCATION;
    }
    for (i = 0; i < count; ++i) {
        for (c = 0; c < 3; ++c) {
            staged[i * 3u + (size_t)c] =
                (float)pixels[i * (size_t)depth + (size_t)c] / 255.0f;
        }
        if ((depth == 4 && pixels[i * 4u + 3u] == 0u) ||
                (mask->transparent_mask != NULL &&
                 i < mask->transparent_mask_size &&
                 mask->transparent_mask[i] != 0u)) {
            hidden[i] = 1u;
        }
    }
    status = sixel_target_color_map_rgbf32(target, staged, count,
                                           colorspace, hidden, count);
    if (SIXEL_SUCCEEDED(status)) {
        for (i = 0; i < count; ++i) {
            if (hidden[i] != 0u) {
                continue;
            }
            for (c = 0; c < 3; ++c) {
                value = (double)staged[i * 3u + (size_t)c] * 255.0 + 0.5;
                pixels[i * (size_t)depth + (size_t)c] = (unsigned char)
                    (value <= 0.0 ? 0.0 : value >= 255.0 ? 255.0 : value);
            }
        }
    }
    sixel_allocator_free(allocator, staged);
    sixel_allocator_free(allocator, hidden);
    return status;
}

/* Replace owned clustering samples by their -U gamut aims. The samples are
 * already in -X (or staged linear sRGB before a -X ICC transform), so the
 * target is the -U reproduction expressed in the clustering geometry. */
static SIXELSTATUS
sixel_encoder_map_target_samples(sixel_target_color_t *target,
                                 sixel_frame_t *frame,
                                 sixel_allocator_t *allocator)
{
    sixel_frame_transparency_t transparency;
    SIXELSTATUS status;
    void *pixels;
    size_t count;
    int format;
    int width;
    int height;

    if (target == NULL) {
        return SIXEL_OK;
    }
    format = sixel_frame_format(frame);
    width = sixel_frame_get_width(frame);
    height = sixel_frame_get_height(frame);
    if (width <= 0 || height <= 0) {
        return SIXEL_OK;
    }
    if ((size_t)width > SIZE_MAX / (size_t)height) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    count = (size_t)width * (size_t)height;
    memset(&transparency, 0, sizeof(transparency));
    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    pixels = sixel_frame_get_pixels(frame);
    if (pixels == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (format == SIXEL_PIXELFORMAT_RGB888 ||
            format == SIXEL_PIXELFORMAT_RGBA8888) {
        return sixel_encoder_map_target_bytes(target,
            (unsigned char *)pixels, count,
            format == SIXEL_PIXELFORMAT_RGBA8888 ? 4 : 3,
            sixel_frame_get_colorspace(frame), &transparency, allocator);
    }
    if (!SIXEL_WORKFORMAT_IS_FLOAT32(format) ||
            sixel_helper_compute_depth(format) != (int)(3u * sizeof(float))) {
        sixel_helper_set_additional_message(
            "-U samples=shown requires RGB clustering samples.");
        return SIXEL_BAD_ARGUMENT;
    }
    return sixel_target_color_map_rgbf32(target, (float *)pixels, count,
        sixel_frame_get_colorspace(frame), transparency.transparent_mask,
        transparency.transparent_mask_size);
}

/*
 * Recolor the generated palette into the working colorspace so dithering and
 * LUT builders share the same color interpretation. Legacy serialization
 * converts a copy to output coordinates. The extended path keeps a separate
 * wire cache, preserving working values through this intermediate conversion.
 */
static SIXELSTATUS
sixel_encoder_convert_palette_colorspace(sixel_palette_t *palette,
    int source_colorspace, int target_colorspace,
    sixel_palette_build_request_t const *request)
{
    SIXELSTATUS status;
    float triplet[3];
    size_t palette_count;
    size_t palette_channels;
    size_t palette_bytes;
    size_t palette_float_bytes;
    size_t index;
    int channel;
    int float_pixelformat;
    sixel_palette_entries_view_t entries_view;
    sixel_palette_float32_entries_view_t float32_view;

    if (palette == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (source_colorspace == target_colorspace && request == NULL) {
        return SIXEL_OK;
    }

    memset(&entries_view, 0, sizeof(entries_view));
    memset(&float32_view, 0, sizeof(float32_view));
    if (palette->vtbl == NULL || palette->vtbl->get_entries == NULL ||
        palette->vtbl->get_entries_float32 == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = palette->vtbl->get_entries(palette, &entries_view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = palette->vtbl->get_entries_float32(palette, &float32_view);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    palette_count = entries_view.entry_count;
    if (palette_count == 0u) {
        palette_count = float32_view.entry_count;
    }
    if (palette_count == 0u) {
        return SIXEL_OK;
    }

    palette_channels = palette_count * 3u;
    if (palette_channels / 3u != palette_count) {
        return SIXEL_BAD_INPUT;
    }

    if (float32_view.entries != NULL && float32_view.depth > 0) {
        palette_float_bytes =
            palette_count * (size_t)float32_view.depth;
        if ((size_t)float32_view.depth == 0u
                || palette_float_bytes / (size_t)float32_view.depth
                    != palette_count) {
            return SIXEL_BAD_INPUT;
        }
        /* Float coordinates have one arithmetic contract, independently
         * of output preparation, snap timing or palette solver selection. */
        if (request != NULL) {
            status = sixel_palette_convert_icc_rgbf32(float32_view.entries,
                palette_count, request->clustering_icc, request->linear_srgb);
            if (SIXEL_FAILED(status)) {
                return status;
            }
        }
        status = sixel_color_convert_rgbf32(float32_view.entries,
            palette_count, source_colorspace, target_colorspace);
        if (SIXEL_FAILED(status)) {
            return status;
        }

        if (entries_view.entries == NULL || entries_view.depth < 3) {
            return SIXEL_OK;
        }

        float_pixelformat =
            sixel_pixelformat_for_colorspace(target_colorspace, 1);
        for (index = 0u; index < palette_channels; ++index) {
            channel = (int)(index % 3u);
            entries_view.entries[index] =
                sixel_pixelformat_float_channel_to_byte(
                    float_pixelformat,
                    channel,
                    float32_view.entries[index]);
        }

        return SIXEL_OK;
    }

    if (entries_view.entries == NULL || entries_view.depth < 3) {
        return SIXEL_OK;
    }

    if (request != NULL) {
        float_pixelformat = sixel_pixelformat_for_colorspace(target_colorspace,
                                                             1);
        for (index = 0; index < palette_channels; index += 3) {
            for (channel = 0; channel < 3; ++channel) {
                triplet[channel] = entries_view.entries[index + channel]
                    / 255.0f;
            }
            status = sixel_palette_convert_icc_rgbf32(triplet, 1,
                request->clustering_icc, request->linear_srgb);
            if (SIXEL_SUCCEEDED(status)) {
                status = sixel_color_convert_rgbf32(triplet, 1,
                    SIXEL_COLORSPACE_SRGB_LINEAR, target_colorspace);
            }
            if (SIXEL_FAILED(status)) {
                return status;
            }
            for (channel = 0; channel < 3; ++channel) {
                entries_view.entries[index + channel] =
                    sixel_pixelformat_float_channel_to_byte(float_pixelformat,
                        channel, triplet[channel]);
            }
        }
        return SIXEL_OK;
    }
    palette_bytes = palette_channels;
    status = sixel_helper_convert_colorspace(entries_view.entries,
                                             palette_bytes,
                                             SIXEL_PIXELFORMAT_RGB888,
                                             source_colorspace,
                                             target_colorspace);
    return status;
}

static SIXELSTATUS
sixel_encoder_set_output_color(sixel_encoder_t *encoder, char const *value);

static void
sixel_encoder_update_precision(sixel_encoder_t *encoder)
{
    /* Output requirements affect the effective format, never the request. */
    encoder->prefer_float32 = encoder->precision_prefer_float32 ||
        (encoder->working_override != NULL &&
         encoder->working_override->space != SIXEL_COLORSPACE_SRGB) ||
        encoder->gamut_mapper != NULL ||
        encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY;
}

static SIXELSTATUS
sixel_encoder_apply_precision_override(
    sixel_encoder_t *encoder,
    sixel_option_precision_mode_t mode)
{
    if (mode == SIXEL_OPTION_PRECISION_FLOAT32) {
        encoder->precision_prefer_float32 = 1;
    } else if (mode == SIXEL_OPTION_PRECISION_8BIT ||
            mode == SIXEL_OPTION_PRECISION_AUTO) {
        encoder->precision_prefer_float32 = 0;
    } else {
        sixel_helper_set_additional_message(
            "sixel_encoder_setopt: invalid precision override.");
        return SIXEL_BAD_ARGUMENT;
    }

    /*
     * Precision preference and colorspace requirements are independent.
     * Keeping both states makes repeated -W and --precision-policy options
     * resolve identically regardless of their order.
     */
    encoder->precision_requested = mode;
    if (mode == SIXEL_OPTION_PRECISION_8BIT &&
            encoder->working_override == NULL) {
        /* An encoder reused after float input must not validate against
         * that input's resolved space before the next frame is available. */
        encoder->working = sixel_color_geometry(SIXEL_COLORSPACE_SRGB);
    }
    sixel_encoder_update_precision(encoder);

    return SIXEL_OK;
}


/*
 * Parse background colors with the same grammar used for OSC11 responses.
 * The encoder keeps ownership of the parsed color via allocator memory.
 */
static SIXELSTATUS
sixel_parse_x_colorspec(
    unsigned char       /* out */ **bgcolor,     /* destination buffer */
    char const          /* in */  *s,            /* source buffer */
    sixel_allocator_t   /* in */  *allocator)    /* allocator object for
                                                    destination buffer */
{
    SIXELSTATUS status;
    unsigned char parsed[3];
    unsigned char *allocated;

    status = SIXEL_FALSE;
    parsed[0] = 0u;
    parsed[1] = 0u;
    parsed[2] = 0u;
    allocated = NULL;

    if (bgcolor == NULL || s == NULL || allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_tty_parse_colorspec(parsed, s);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    allocated = (unsigned char *)sixel_allocator_malloc(allocator, 3u);
    if (allocated == NULL) {
        sixel_helper_set_additional_message(
            "sixel_parse_x_colorspec: sixel_allocator_malloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    allocated[0] = parsed[0];
    allocated[1] = parsed[1];
    allocated[2] = parsed[2];
    *bgcolor = allocated;

    return SIXEL_OK;
}


static void
sixel_encoder_filter_plan_init(sixel_filter_plan_t *plan)
{
    int index;

    if (plan == NULL) {
        return;
    }

    plan->count = 0;
    for (index = 0; index < SIXEL_ENCODER_FILTER_PLAN_MAX; ++index) {
        plan->nodes[index].filter = NULL;
        plan->nodes[index].kind = SIXEL_FILTER_KIND_GENERIC;
        plan->nodes[index].linear_resize_allocation = 0;
    }
}


static void
sixel_encoder_filter_plan_teardown(sixel_filter_plan_t *plan)
{
    int index;

    if (plan == NULL) {
        return;
    }

    for (index = 0; index < plan->count; ++index) {
        if (plan->nodes[index].filter != NULL) {
            sixel_filter_free(plan->nodes[index].filter);
            plan->nodes[index].filter = NULL;
        }
        plan->nodes[index].kind = SIXEL_FILTER_KIND_GENERIC;
        plan->nodes[index].linear_resize_allocation = 0;
    }
    plan->count = 0;
}


static SIXELSTATUS
sixel_encoder_filter_plan_append(
    sixel_filter_plan_t *plan,
    sixel_filter_kind_t kind,
    const void *config,
    sixel_frame_t **slot,
    int input_pixelformat,
    int input_colorspace,
    int output_pixelformat,
    int output_colorspace,
    int total_units)
{
    SIXELSTATUS status;
    sixel_filter_t *filter;

    status = SIXEL_FALSE;
    filter = NULL;

    if (plan == NULL || slot == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (plan->count >= SIXEL_ENCODER_FILTER_PLAN_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_filter_factory_create_by_kind(kind, config, &filter);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    sixel_filter_bind_input(filter,
                            slot,
                            input_pixelformat,
                            input_colorspace);
    sixel_filter_bind_output(filter,
                             slot,
                             output_pixelformat,
                             output_colorspace);

    if (total_units > 0) {
        sixel_filter_set_progress(filter, NULL, NULL, total_units);
    }

    plan->nodes[plan->count].filter = filter;
    plan->nodes[plan->count].kind = filter->kind;
    plan->nodes[plan->count].linear_resize_allocation = 0;
    plan->count++;

    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_filter_plan_run(sixel_filter_plan_t *plan,
                              sixel_allocator_t *allocator,
                              sixel_timeline_logger_t *logger)
{
    SIXELSTATUS status;
    char detail_copy[256];
    char message[640];
    char const *detail;
    int index;
    int nwrite;

    status = SIXEL_FALSE;
    detail_copy[0] = '\0';
    message[0] = '\0';
    detail = NULL;
    nwrite = 0;

    if (plan == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    for (index = 0; index < plan->count; ++index) {
        status = SIXEL_FALSE;
        if (index + 1 < plan->count &&
                plan->nodes[index].kind == SIXEL_FILTER_KIND_COLORS &&
                plan->nodes[index + 1].kind == SIXEL_FILTER_KIND_GAMUT) {
            status = sixel_filter_pipeline_run(plan->nodes[index].filter,
                plan->nodes[index + 1].filter, allocator, logger);
            if (status != SIXEL_FALSE) {
                ++index;
            }
        }
        if (status == SIXEL_FALSE) {
            status = sixel_filter_run(plan->nodes[index].filter,
                allocator, logger);
        }
        if (SIXEL_FAILED(status)) {
            if (status == SIXEL_BAD_ALLOCATION
                && plan->nodes[index].linear_resize_allocation != 0) {
                detail = sixel_helper_get_additional_message();
                if (detail != NULL && detail[0] != '\0') {
                    (void)snprintf(detail_copy,
                                   sizeof(detail_copy),
                                   "%s ",
                                   detail);
                }
                nwrite = snprintf(
                    message,
                    sizeof(message),
                    "Linear RGB float32 resizing could not allocate memory. "
                    "%sRetry with -j auto:resize_precision=preserve to use "
                    "the lower-memory integer resize path; this can reduce "
                    "resampling accuracy.",
                    detail_copy);
                if (nwrite > 0) {
                    sixel_helper_set_additional_message(message);
                }
            }
            return status;
        }
    }

    return SIXEL_OK;
}


/* generic writer function for output writer initialization */
static int
sixel_write_callback(char *data, int size, void *priv)
{
    int result;

    result = (int)sixel_compat_write(*(int *)priv,
                                     data,
                                     (size_t)size);

    return result;
}

static int
sixel_encoder_core_write_callback(char *data, int size, void *priv)
{
    sixel_output_t *output;
    SIXELSTATUS status;

    output = (sixel_output_t *)priv;
    if (output == NULL) {
#if HAVE_ERRNO_H
        errno = EINVAL;
#endif
        return (-1);
    }

    status = sixel_output_write_bytes(output, data, size);
    if (SIXEL_FAILED(status)) {
#if HAVE_ERRNO_H
        if ((status & SIXEL_LIBC_ERROR) == SIXEL_LIBC_ERROR &&
            (status & 0xff) != 0) {
            errno = (status & 0xff);
        } else {
            errno = EINVAL;
        }
#endif
        return (-1);
    }

    return size;
}


/* the writer function with hex-encoding for output writer initialization */
static int
sixel_hex_write_callback(
    char    /* in */ *data,
    int     /* in */ size,
    void    /* in */ *priv)
{
    char hex[512];
    unsigned char ch;
    int chunk;
    int pos;
    int i;
    int j;
    int result;
    int total;

    total = 0;
    i = 0;
    while (i < size) {
        chunk = size - i;
        if (chunk > (int)(sizeof(hex) / 2)) {
            chunk = (int)(sizeof(hex) / 2);
        }
        pos = 0;
        for (j = 0; j < chunk; ++j) {
            ch = (unsigned char)data[i + j];
            hex[pos] = (char)((ch >> 4) & 0x0f);
            hex[pos] += (char)(hex[pos] < 10 ? '0' : ('a' - 10));
            ++pos;
            hex[pos] = (char)(ch & 0x0f);
            hex[pos] += (char)(hex[pos] < 10 ? '0' : ('a' - 10));
            ++pos;
        }

        result = (int)sixel_compat_write(*(int *)priv,
                                         hex,
                                         (size_t)pos);
        if (result <= 0) {
            return (total > 0 ? total : result);
        }
        total += result;
        if (result < pos) {
            return total;
        }
        i += chunk;
    }

    return total;
}

static void
sixel_encoder_log_stage(sixel_encoder_t *encoder,
                        sixel_frame_t *frame,
                        char const *worker,
                        char const *role,
                        char const *event,
                        char const *fmt,
                        ...)
{
    sixel_timeline_logger_t *logger;
    int job_id;
    int height;
    char message[256];
    va_list args;

    logger = NULL;
    if (encoder != NULL) {
        logger = encoder->logger;
    }
    if (logger == NULL) {
        return;
    }

    job_id = -1;
    height = 0;
    if (frame != NULL) {
        job_id = sixel_frame_get_frame_no(frame);
        height = sixel_frame_get_height(frame);
    }

    message[0] = '\0';
#if HAVE_DIAGNOSTIC_FORMAT_NONLITERAL
# if defined(__clang__)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wformat-nonliteral"
# elif defined(__GNUC__) && !defined(__PCC__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wformat-nonliteral"
# endif
#endif
    va_start(args, fmt);
    if (fmt != NULL) {
        (void)vsnprintf(message, sizeof(message), fmt, args);
    }
    va_end(args);
#if HAVE_DIAGNOSTIC_FORMAT_NONLITERAL
# if defined(__clang__)
#  pragma clang diagnostic pop
# elif defined(__GNUC__) && !defined(__PCC__)
#  pragma GCC diagnostic pop
# endif
#endif

    sixel_timeline_logger_logf(logger,
                      role,
                      worker,
                      event,
                      job_id,
                      -1,
                      0,
                      height,
                      0,
                      height,
                      "%s",
                      message);
}

static SIXELSTATUS
sixel_encoder_ensure_cell_size(sixel_encoder_t *encoder)
{
#if defined(TIOCGWINSZ) && !defined(__EMSCRIPTEN__)
    struct winsize ws;
    int result;
    int fd = 0;

    if (encoder->cell_width > 0 && encoder->cell_height > 0) {
        return SIXEL_OK;
    }

    fd = sixel_compat_open("/dev/tty", O_RDONLY);
    if (fd >= 0) {
        result = ioctl(fd, TIOCGWINSZ, &ws);
        (void)sixel_compat_close(fd);
    } else {
        sixel_helper_set_additional_message(
            "failed to open /dev/tty");
        return (SIXEL_LIBC_ERROR | (errno & 0xff));
    }
    if (result != 0) {
        sixel_helper_set_additional_message(
            "failed to query terminal geometry with ioctl().");
        return (SIXEL_LIBC_ERROR | (errno & 0xff));
    }

    if (ws.ws_col == 0 || ws.ws_row == 0 ||
        ws.ws_xpixel <= ws.ws_col || ws.ws_ypixel <= ws.ws_row) {
        sixel_helper_set_additional_message(
            "terminal does not report pixel cell size for drcs option.");
        return SIXEL_BAD_ARGUMENT;
    }

    encoder->cell_width = ws.ws_xpixel / ws.ws_col;
    encoder->cell_height = ws.ws_ypixel / ws.ws_row;
    if (encoder->cell_width <= 0 || encoder->cell_height <= 0) {
        sixel_helper_set_additional_message(
            "terminal cell size reported zero via ioctl().");
        return SIXEL_BAD_ARGUMENT;
    }

    return SIXEL_OK;
#else
    (void) encoder;
    sixel_helper_set_additional_message(
        "drcs option is not supported on this platform.");
    return SIXEL_NOT_IMPLEMENTED;
#endif
}


/* returns monochrome dithering context object */
static SIXELSTATUS
sixel_prepare_monochrome_palette(
    sixel_dither_t  /* out */ **dither,
     int            /* in */  finvert)
{
    SIXELSTATUS status = SIXEL_FALSE;

    if (finvert) {
        *dither = sixel_dither_get(SIXEL_BUILTIN_MONO_LIGHT);
    } else {
        *dither = sixel_dither_get(SIXEL_BUILTIN_MONO_DARK);
    }
    if (*dither == NULL) {
        sixel_helper_set_additional_message(
            "sixel_prepare_monochrome_palette: sixel_dither_get() failed.");
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }

    status = SIXEL_OK;

end:
    return status;
}

static void
sixel_encoder_update_dither_frame_context(sixel_dither_t *dither,
                                          int frame_no,
                                          int loop_no,
                                          int multiframe)
{
    if (dither == NULL) {
        return;
    }

    sixel_dither_set_frame_context(dither,
                                   frame_no,
                                   loop_no,
                                   multiframe);
}


static SIXELSTATUS
sixel_encoder_capture_palette(
    sixel_encoder_t *encoder,
    sixel_dither_t *dither,
    int source_colorspace)
{
    SIXELSTATUS status;
    sixel_palette_t *palette_obj;
    sixel_palette_entries_view_t palette_view;
    size_t palette_count;
    size_t palette_bytes;
    unsigned char *new_palette;
    int ncolors;
    sixel_palette_float32_entries_view_t float_view;
    size_t index;
    int channel;
    int source_format;
    int use_float;
    unsigned char const *export_bytes;
    float const *export_floats;
    float triplet[3];

    status = SIXEL_OK;
    palette_obj = NULL;
    memset(&palette_view, 0, sizeof(palette_view));
    palette_count = 0u;
    palette_bytes = 0u;
    new_palette = NULL;
    ncolors = 0;
    if (encoder == NULL || dither == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_capture_palette: "
            "invalid capture request.");
        return SIXEL_BAD_ARGUMENT;
    }
    /* An export owns only its sRGB8 entries, never a dummy image. Keep
     * failed captures invalid even when a previous input succeeded. */
    encoder->capture_valid = 0;

    palette_obj = dither->palette;
    if (palette_obj == NULL || palette_obj->vtbl == NULL ||
            palette_obj->vtbl->get_entries == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_capture_palette: "
            "palette unavailable.");
        return SIXEL_RUNTIME_ERROR;
    }
    status = palette_obj->vtbl->get_entries(palette_obj, &palette_view);
    if (SIXEL_FAILED(status) || palette_view.entries == NULL ||
            palette_view.entry_count == 0u || palette_view.depth != 3) {
        sixel_helper_set_additional_message(
            "sixel_encoder_capture_palette: "
            "failed to copy palette.");
        return SIXEL_RUNTIME_ERROR;
    }
    palette_count = palette_view.entry_count;
    if (palette_count > (size_t)INT_MAX) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    palette_bytes = palette_count * 3u;
    ncolors = (int)palette_count;
    if (encoder->capture_palette == NULL ||
        encoder->capture_palette_size < palette_bytes) {
        new_palette = (unsigned char *)sixel_allocator_malloc(
            encoder->allocator,
            palette_bytes);
        if (new_palette == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_capture_palette: "
                "sixel_allocator_malloc() failed.");
            return SIXEL_BAD_ALLOCATION;
        }
        sixel_allocator_free(encoder->allocator, encoder->capture_palette);
        encoder->capture_palette = new_palette;
        encoder->capture_palette_size = palette_bytes;
    }
    export_bytes = palette_view.entries;
    export_floats = NULL;
    (void)sixel_palette_get_icc_source(palette_obj, &export_bytes,
                                      &export_floats);
    memcpy(encoder->capture_palette, export_bytes, palette_bytes);
    /*
     * Legacy palette formats have no color metadata: their bytes are sRGB.
     * Export is independent of the wire output space and of its final snap.
     * Explicit ICC keeps an original working view beside its wire colors.
     */
    if (source_colorspace != SIXEL_COLORSPACE_SRGB) {
        memset(&float_view, 0, sizeof(float_view));
        status = palette_obj->vtbl->get_entries_float32(palette_obj,
                                                        &float_view);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        source_format = sixel_pixelformat_for_colorspace(
            source_colorspace, 1);
        use_float = float_view.entries != NULL
            && float_view.entry_count == palette_count
            && float_view.depth == (int)(3u * sizeof(float));
        if (export_floats == NULL) {
            export_floats = float_view.entries;
        }
        /* Match the wire path: a changed byte palette invalidates its view. */
        for (index = 0u; use_float && index < palette_bytes; ++index) {
            channel = (int)(index % 3u);
            if (export_bytes[index]
                    != sixel_pixelformat_float_channel_to_byte(
                        source_format, channel, export_floats[index])) {
                use_float = 0;
            }
        }
        if (use_float) {
            /* Keep extended coordinates until the sRGB8 file boundary. */
            for (index = 0u; index < palette_count; ++index) {
                memcpy(triplet, export_floats + index * 3u,
                       sizeof(triplet));
                status = sixel_color_convert_rgbf32(triplet, 1u,
                    source_colorspace, SIXEL_COLORSPACE_SRGB);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                for (channel = 0; channel < 3; ++channel) {
                    encoder->capture_palette[index * 3u + (size_t)channel]
                        = sixel_pixelformat_float_channel_to_byte(
                            SIXEL_PIXELFORMAT_RGBFLOAT32,
                            channel, triplet[channel]);
                }
            }
        } else {
            status = sixel_helper_convert_colorspace(
                encoder->capture_palette,
                palette_bytes,
                SIXEL_PIXELFORMAT_RGB888,
                source_colorspace,
                SIXEL_COLORSPACE_SRGB);
        }
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_encoder_capture_palette: "
                "palette colorspace conversion failed.");
            return status;
        }
    }

    encoder->capture_ncolors = ncolors;
    encoder->capture_valid = 1;

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_prepare_builtin_palette(
    sixel_dither_t /* out */ **dither,
    int            /* in */  builtin_palette)
{
    SIXELSTATUS status = SIXEL_FALSE;

    *dither = sixel_dither_get(builtin_palette);
    if (*dither == NULL) {
        sixel_helper_set_additional_message(
            "sixel_prepare_builtin_palette: sixel_dither_get() failed.");
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }

    status = SIXEL_OK;

end:
    return status;
}

static void
sixel_encoder_clear_dither_cache(sixel_encoder_t *encoder)
{
    if (encoder == NULL) {
        return;
    }

    if (encoder->option_staging) {
        encoder->option_clear_cache = 1;
        return;
    }

    sixel_dither_unref((sixel_dither_t *)encoder->dither_cache);
    encoder->dither_cache = NULL;
    sixel_dither_unref((sixel_dither_t *)encoder->fixed_palette_source);
    encoder->fixed_palette_source = NULL;
}

/* The byte GPU components accept gamma RGB888. Resolve an automatic
 * working space and precision for byte application under force and
 * offload, preserving explicit native output, colorspaces and GPU K-means
 * construction. */
int
sixel_encoder_force_byte_apply(sixel_encoder_t const *encoder)
{
    return (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
            encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        !encoder->prefer_float32 &&
        encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
        encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
        (encoder->working_override == NULL ||
         encoder->working_override->space == SIXEL_COLORSPACE_SRGB) &&
        (!encoder->clustering_override ||
         sixel_encoder_cluster_space(encoder) == SIXEL_COLORSPACE_SRGB) &&
        (encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
         !sixel_encoder_gpu_kmeans(encoder));
}

/* AUTO follows the typed source coordinates, independently of the previous
 * frame's resolved settings. Loader-side planner snapshots use this pure
 * query while an output worker may still be encoding the preceding frame.
 * Profile-defined RGB and SMPTE-C need conversion to linear sRGB before
 * clustering and palette lookup can use their coordinates. */
sixel_color_geometry_t const *
sixel_encoder_frame_working_geometry(sixel_encoder_t const *encoder,
                                    sixel_frame_t const *frame)
{
    int colorspace;

    if (encoder->working_override != NULL) {
        return encoder->working_override;
    }
    /* Explicit byte application only supports gamma coordinates. AUTO
     * satisfies that requested boundary; an explicit non-gamma -W still
     * reports its existing conflict instead of silently changing space. */
    if (encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
            sixel_encoder_force_byte_apply(encoder)) {
        return sixel_color_geometry(SIXEL_COLORSPACE_SRGB);
    }
    colorspace = sixel_frame_get_colorspace((sixel_frame_t *)frame);
    if (colorspace == SIXEL_FRAME_COLORSPACE_PROFILE_RGB ||
        colorspace == SIXEL_COLORSPACE_SMPTEC) {
        colorspace = SIXEL_COLORSPACE_SRGB_LINEAR;
    }
    return sixel_color_geometry(colorspace);
}

/* Resolve only at a frame boundary. Prepare-ahead leaves a different AUTO
 * workspace to the serial owner; equal spaces must not write shared state.
 * Palette requests snapshot these resolved coordinates before async work. */
static SIXELSTATUS
sixel_encoder_resolve_working_geometry(sixel_encoder_t *encoder,
                                       sixel_frame_t const *frame)
{
    sixel_color_geometry_t const *working;

    working = sixel_encoder_frame_working_geometry(encoder, frame);
    if (working == NULL) {
        sixel_helper_set_additional_message("Unsupported frame colorspace.");
        return SIXEL_BAD_INPUT;
    }
    if (working == encoder->working) {
        return SIXEL_OK;
    }
    /* Keep the source palette: stdin/mapfile input may be non-rewindable.
     * Only its working-space application is invalidated at this boundary. */
    sixel_dither_unref((sixel_dither_t *)encoder->dither_cache);
    encoder->dither_cache = NULL;
    memset(&encoder->residual_state, 0, sizeof(encoder->residual_state));
    encoder->working = working;
    sixel_encoder_revision_advance(encoder, &encoder->configuration_revision);
    return SIXEL_OK;
}

static int
sixel_encoder_thumbnail_hint(sixel_encoder_t *encoder)
{
    int width_hint;
    int height_hint;
    long base;
    long size;

    width_hint = 0;
    height_hint = 0;
    base = 0;
    size = 0;

    if (encoder == NULL) {
        return 0;
    }

    width_hint = encoder->pixelwidth;
    height_hint = encoder->pixelheight;

    /* Request extra resolution for downscaling to preserve detail. */
    if (width_hint > 0 && height_hint > 0) {
        /* Follow the CLI rule: double the larger axis before doubling
         * again for the final request size. */
        if (width_hint >= height_hint) {
            base = (long)width_hint;
        } else {
            base = (long)height_hint;
        }
        base *= 2L;
    } else if (width_hint > 0) {
        base = (long)width_hint;
    } else if (height_hint > 0) {
        base = (long)height_hint;
    } else {
        return 0;
    }

    size = base * 2L;
    if (size > (long)INT_MAX) {
        size = (long)INT_MAX;
    }
    if (size < 1L) {
        size = 1L;
    }

    return (int)size;
}

static int
sixel_encoder_loader_prefers_float32(sixel_encoder_t const *encoder)
{
    int scale_active;
    int resize_precision;

    scale_active = 0;
    if (encoder == NULL) {
        return 0;
    }

    scale_active = (encoder->pixelwidth >= 0 ||
                    encoder->pixelheight >= 0 ||
                    encoder->percentwidth >= 0 ||
                    encoder->percentheight >= 0)
        ? 1
        : 0;
    if (encoder->prefer_float32 != 0) {
        return 1;
    }
    if (encoder->working->space != SIXEL_COLORSPACE_SRGB) {
        return 1;
    }
    if (encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
        sixel_encoder_cluster_space(encoder) != SIXEL_COLORSPACE_SRGB) {
        return 1;
    }
    /* An explicitly preserved byte resize must not acquire a float source
     * solely because scaling is active. Required float work still wins. */
    resize_precision = sixel_runtime_policy_resize_precision(scale_active
        ? SIXEL_RUNTIME_RESIZE_PRECISION_LINEAR32
        : SIXEL_RUNTIME_RESIZE_PRECISION_PRESERVE);
    if (resize_precision == SIXEL_RUNTIME_RESIZE_PRECISION_FLOAT_WORK ||
        (scale_active &&
         resize_precision != SIXEL_RUNTIME_RESIZE_PRECISION_PRESERVE)) {
        return 1;
    }

    return 0;
}


typedef struct sixel_callback_context_for_mapfile {
    int reqcolors;
    sixel_dither_t *dither;
    sixel_allocator_t *allocator;
    sixel_encoder_t *encoder;
    int working_colorspace;
    int gpu_policy;
    size_t gpu_palette_threshold;
    int prefer_float32;
    int preserve_float_palette;
    int allow_float_palette;
} sixel_callback_context_for_mapfile_t;

static SIXELSTATUS
sixel_encoder_prepare_palette(sixel_encoder_t *encoder, sixel_frame_t *frame,
    sixel_dither_t **dither, sixel_palette_frame_state_t *palette_state,
    int allow_cache, sixel_timeline_logger_t *logger, int from_map_image,
    sixel_frame_t *metal_work);

/* Copy the registry-owned lookup request without re-reading its environment. */
static void
sixel_encoder_copy_lookup_options(sixel_encoder_t const *encoder,
                                  sixel_dither_t *dither)
{
    if (encoder == NULL || dither == NULL) {
        return;
    }

    sixel_dither_set_lut_policy_with_override(
        dither,
        encoder->lut_policy,
        encoder->lut_policy_override);
    /* Every dither route passes here, so the palette-application precision
     * reaches fixed, mapfile and generated palettes alike. */
    dither->apply_8bit =
        encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
        sixel_encoder_force_byte_apply(encoder);
    dither->lut_policy_shared_instance_override =
        encoder->lut_policy_shared_instance_override;
    dither->lut_policy_shared_instance =
        encoder->lut_policy_shared_instance;
    dither->lut_policy_packing_override =
        encoder->lut_policy_packing_override;
    dither->lut_policy_packing = encoder->lut_policy_packing;
    dither->lut_policy_fhedt_resolution_override =
        encoder->lut_policy_fhedt_resolution_override;
    dither->lut_policy_fhedt_resolution =
        encoder->lut_policy_fhedt_resolution;
    dither->lut_policy_fhedt_refine_override =
        encoder->lut_policy_fhedt_refine_override;
    dither->lut_policy_fhedt_refine = encoder->lut_policy_fhedt_refine;
    dither->lut_policy_fhedt_weights_override =
        encoder->lut_policy_fhedt_weights_override;
    memcpy(dither->lut_policy_fhedt_weights,
           encoder->lut_policy_fhedt_weights,
           sizeof(dither->lut_policy_fhedt_weights));
    dither->lut_policy_fhedt_shared_override =
        encoder->lut_policy_fhedt_shared_override;
    dither->lut_policy_fhedt_shared = encoder->lut_policy_fhedt_shared;
    dither->lut_policy_fhedt_use_dist2_override =
        encoder->lut_policy_fhedt_use_dist2_override;
    dither->lut_policy_fhedt_use_dist2 =
        encoder->lut_policy_fhedt_use_dist2;
    dither->lut_policy_fhedt_use_cache_override =
        encoder->lut_policy_fhedt_use_cache_override;
    dither->lut_policy_fhedt_use_cache =
        encoder->lut_policy_fhedt_use_cache;
    dither->lut_policy_fhedt_tile_xy_override =
        encoder->lut_policy_fhedt_tile_xy_override;
    dither->lut_policy_fhedt_tile_xy = encoder->lut_policy_fhedt_tile_xy;
    dither->lut_policy_fhedt_tile_depth_override =
        encoder->lut_policy_fhedt_tile_depth_override;
    dither->lut_policy_fhedt_tile_depth =
        encoder->lut_policy_fhedt_tile_depth;
    dither->lut_policy_fhedt_first_touch_override =
        encoder->lut_policy_fhedt_first_touch_override;
    dither->lut_policy_fhedt_first_touch =
        encoder->lut_policy_fhedt_first_touch;
}


static void
sixel_palette_request_lookup_options(
    sixel_palette_build_request_t const *request,
    sixel_dither_t *dither)
{
    if (request == NULL || dither == NULL) {
        return;
    }

    sixel_dither_set_lut_policy_with_override(
        dither,
        request->lut_policy,
        request->lut_policy_override);
    /* Preserve the frozen application precision on the generated palette;
     * the builder must not consult the encoder again after launch. */
    dither->apply_8bit = request->apply_8bit;
    dither->lut_policy_shared_instance_override =
        request->lut_policy_shared_instance_override;
    dither->lut_policy_shared_instance =
        request->lut_policy_shared_instance;
    dither->lut_policy_packing_override =
        request->lut_policy_packing_override;
    dither->lut_policy_packing = request->lut_policy_packing;
    dither->lut_policy_fhedt_resolution_override =
        request->lut_policy_fhedt_resolution_override;
    dither->lut_policy_fhedt_resolution =
        request->lut_policy_fhedt_resolution;
    dither->lut_policy_fhedt_refine_override =
        request->lut_policy_fhedt_refine_override;
    dither->lut_policy_fhedt_refine = request->lut_policy_fhedt_refine;
    dither->lut_policy_fhedt_weights_override =
        request->lut_policy_fhedt_weights_override;
    memcpy(dither->lut_policy_fhedt_weights,
           request->lut_policy_fhedt_weights,
           sizeof(dither->lut_policy_fhedt_weights));
    dither->lut_policy_fhedt_shared_override =
        request->lut_policy_fhedt_shared_override;
    dither->lut_policy_fhedt_shared = request->lut_policy_fhedt_shared;
    dither->lut_policy_fhedt_use_dist2_override =
        request->lut_policy_fhedt_use_dist2_override;
    dither->lut_policy_fhedt_use_dist2 =
        request->lut_policy_fhedt_use_dist2;
    dither->lut_policy_fhedt_use_cache_override =
        request->lut_policy_fhedt_use_cache_override;
    dither->lut_policy_fhedt_use_cache =
        request->lut_policy_fhedt_use_cache;
    dither->lut_policy_fhedt_tile_xy_override =
        request->lut_policy_fhedt_tile_xy_override;
    dither->lut_policy_fhedt_tile_xy = request->lut_policy_fhedt_tile_xy;
    dither->lut_policy_fhedt_tile_depth_override =
        request->lut_policy_fhedt_tile_depth_override;
    dither->lut_policy_fhedt_tile_depth =
        request->lut_policy_fhedt_tile_depth;
    dither->lut_policy_fhedt_first_touch_override =
        request->lut_policy_fhedt_first_touch_override;
    dither->lut_policy_fhedt_first_touch =
        request->lut_policy_fhedt_first_touch;
}


/* callback function for sixel_helper_load_image_file() */
static SIXELSTATUS
load_image_callback_for_palette(
    sixel_frame_t   /* in */    *frame, /* frame object from image loader */
    void            /* in */    *data)  /* private data */
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_callback_context_for_mapfile_t *callback_context;
    sixel_palette_frame_state_t state;
    sixel_palette_binning_policy_t binning;
    sixel_palette_policy_origin_t origin;

    /* get callback context object from the private data */
    callback_context = (sixel_callback_context_for_mapfile_t *)data;

    /* The map is an independent precision source. Inspect its loader
     * representation and clustering requirement before workspace conversion
     * can narrow it to bytes. Even a byte map needs the native builder for
     * non-gamma clustering, preserving sub-byte and extended centroids when
     * they return to gamma working coordinates. This local promotion changes
     * neither the source image's plan nor the encoder's base preference.
     * Structured palettes never enter this callback and have no -X work. */
    if (callback_context->allow_float_palette &&
            (SIXEL_WORKFORMAT_IS_FLOAT32(
                sixel_frame_format(frame)) ||
             sixel_encoder_cluster_space(callback_context->encoder) !=
                SIXEL_COLORSPACE_SRGB)) {
        callback_context->prefer_float32 = 1;
        callback_context->preserve_float_palette = 1;
    }

    status = sixel_frame_convert_workformat(
        frame,
        sixel_pixelformat_for_colorspace(
            callback_context->working_colorspace,
            callback_context->prefer_float32));
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    if (callback_context->preserve_float_palette) {
        /* Image maps need the same extended float builder as source images.
         * Retain unrounded working coordinates here: the outer fixed-palette
         * boundary captures -M and caches separate RGB101 output codes. */
        sixel_palette_frame_state_init(&state);
        sixel_palette_policy_resolution_init(&state.quantizer,
            callback_context->encoder->quantize_model,
            callback_context->encoder->quantize_model ==
                SIXEL_QUANTIZE_MODEL_AUTO
                ? SIXEL_PALETTE_POLICY_ORIGIN_AUTO
                : SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT);
        status = sixel_encoder_resolve_requested_binning(
            callback_context->encoder, &binning, &origin);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        sixel_palette_binning_state_init(&state.binning, binning, origin);
        return sixel_encoder_prepare_palette(callback_context->encoder,
            frame, &callback_context->dither, &state, 0, NULL, 1, NULL);
    }

    /* Normalization above guarantees RGB888 or a typed float format here.
     * Indexed and grayscale image maps therefore contribute decoded pixels,
     * not their original palette slots or a built-in grayscale table. Keep
     * adaptive reconstruction for jobs outside the native float builder. */
    status = sixel_dither_new(
        &callback_context->dither,
        callback_context->reqcolors,
        callback_context->allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    sixel_encoder_copy_lookup_options(callback_context->encoder,
                                      callback_context->dither);
    callback_context->dither->gpu_policy = sixel_encoder_gpu_apply_policy(
        callback_context->encoder,
        callback_context->dither->use_rgb101_palette);
    callback_context->dither->gpu_palette_threshold =
        callback_context->gpu_palette_threshold;

    /* Keep this excluded image-map route on its compatibility builder;
     * standalone RGBFLOAT32 admission does not override encoder policy. */
    status = sixel_dither_initialize_with_palette_attempt(
                                     callback_context->dither,
                                     sixel_frame_get_pixels(frame),
                                     sixel_frame_get_width(frame),
                                     sixel_frame_get_height(frame),
                                     sixel_frame_format(frame),
                                     SIXEL_LARGE_NORM,
                                     SIXEL_REP_CENTER_BOX,
                                     SIXEL_QUALITY_HIGH,
                                     NULL);
    if (SIXEL_FAILED(status)) {
        sixel_dither_unref(callback_context->dither);
        goto end;
    }

    /* success */
    status = SIXEL_OK;

end:
    return status;
}


static SIXELSTATUS
sixel_encoder_emit_palette_output(sixel_encoder_t *encoder);


SIXEL_INTERNAL_API int
sixel_encoder_should_hide_animation_cursor(
    int is_multiframe,
    int fstatic,
    int outfd_is_tty,
    int enabled)
{
    if (is_multiframe == 0) {
        return 0;
    }
    if (fstatic != 0) {
        return 0;
    }
    if (outfd_is_tty == 0) {
        return 0;
    }
    if (enabled == 0) {
        return 0;
    }

    return 1;
}

static int
sixel_encoder_animation_hide_cursor_enabled(sixel_encoder_t const *encoder)
{
    sixel_suboption_value_t value;

    memset(&value, 0, sizeof(value));
    if (encoder == NULL) {
        return 0;
    }
    if (encoder->animation_hide_cursor_override != 0) {
        return encoder->animation_hide_cursor != 0;
    }
    if (sixel_option_resolve_scalar_environment(
            SIXEL_OPTION_SCHEMA_TERMINAL_POLICY,
            &value,
            NULL,
            0u) == SIXEL_OPTION_ENVIRONMENT_MATCH) {
        return value.int_value != 0;
    }
    return 0;
}


typedef struct sixel_encode_dag_context {
#if defined(HAVE_METAL)
    sixel_metal_float32_kmeans_slot_t *metal_slot;
    int metal_pending;
    int lso2_residual_lease;
    int lso2_byte_residual_lease;
    int fs_residual_lease;
    int fs_byte_residual_lease;
    int atkinson_residual_lease;
    int atkinson_byte_residual_lease;
    int jajuni_residual_lease;
    int jajuni_byte_residual_lease;
    int stucki_residual_lease;
    int stucki_byte_residual_lease;
    int burkes_residual_lease;
    int sierra1_residual_lease;
    int sierra2_residual_lease;
    int sierra3_residual_lease;
    int sierra1_byte_residual_lease;
    int sierra2_byte_residual_lease;
    int sierra3_byte_residual_lease;
    int burkes_byte_residual_lease;
#endif
    sixel_encoder_t *encoder;
    sixel_frame_t *frame;
    sixel_palette_source_t *palette_source;
    sixel_output_t *output;
    SIXELSTATUS status;
    sixel_dither_t *dither;
    int height;
    int is_animation;
    int nwrite;
    sixel_write_function fn_write;
    sixel_write_function write_callback;
    sixel_write_function scroll_callback;
    void *write_priv;
    void *scroll_priv;
    sixel_palette_async_job_t palette_job;
    sixel_dither_t *async_dither;
    int palette_job_started;
    int palette_job_initialized;
    sixel_palette_job_failure_stage_t palette_job_failure_stage;
    SIXELSTATUS palette_job_failure_status;
    int resident_indexed;
    sixel_output_resolved_t resident_body;
    int palette_ready;
    sixel_encoding_planner_t *planner;
    int clip_active;
    sixel_filter_plan_t pre_plan;
    sixel_filter_plan_t post_plan;
    sixel_output_deferred_t deferred;
    sixel_timeline_logger_t *job_logger;
    sixel_filter_resize_config_t resize_config;
    sixel_filter_clip_config_t clip_config;
    sixel_filter_colors_config_t colors_config;
    sixel_filter_gradient_config_t gradient_config;
    sixel_filter_dither_config_t dither_config;
    int current_pixelformat;
    int current_colorspace;
    int frame_no;
    int loop_no;
    int delay;
    int multiframe;
    sixel_palette_frame_state_t palette;
    sixel_sample_stream_t samples;
    sixel_encoder_frame_pipeline_t *pipeline;
    sixel_palette_store_job_t *own_palette;
    sixel_palette_selection_t selected_palette;
    uint64_t sequence;
    uint64_t palette_sequence;
    int latest;
    int independent;
    double own_palette_seconds;
    int auto_eligible;
    double preprocess_done;
    double palette_done;
    double palette_wait;
    double emit_end;
    int own_started;
    int own_sync;
    int own_required;
    uint64_t configuration_revision;
} sixel_encode_dag_context_t;

/*
 * Simple DAG scheduler for the encode pipeline.
 *
 * Nodes declare dependencies with a bitmask; the runner executes ready nodes
 * in dependency order and allows palette work to overlap with the pre-plan.
 */
typedef SIXELSTATUS (*sixel_encode_dag_run_fn)(
    sixel_encode_dag_context_t *context);

typedef struct sixel_encode_dag_node {
    char const *label;
    unsigned int deps;
    unsigned int done;
    sixel_encode_dag_run_fn run;
} sixel_encode_dag_node_t;

enum sixel_encode_dag_node_id {
    SIXEL_DAG_NODE_LOAD = 0,
    SIXEL_DAG_NODE_PALETTE_LAUNCH,
    SIXEL_DAG_NODE_PREPLAN,
    SIXEL_DAG_NODE_PALETTE_COLLECT,
    SIXEL_DAG_NODE_DITHER_PLAN,
    SIXEL_DAG_NODE_OUTPUT,
    SIXEL_DAG_NODE_COUNT
};

/*
 * One frame between the prepare half (palette) and the emit half (lookup,
 * diffusion and output) of the encode DAG.  The planner snapshot lets a
 * later frame be prepared while this one is still being emitted.
 */
typedef struct sixel_encoder_frame_job {
    sixel_encode_dag_context_t context;
    sixel_encode_dag_node_t nodes[SIXEL_DAG_NODE_COUNT];
    sixel_encoding_planner_t planner;
    sixel_frame_t *frame;           /* the caller's frame */
    int active;                     /* finish() must release context */
    int delta_alpha_key;            /* -1 or a predicted key reservation */
#if defined(HAVE_METAL)
    sixel_metal_float32_kmeans_slot_t *metal_slot;
#endif
} sixel_encoder_frame_job_t;

static SIXELSTATUS
sixel_encode_dag_run_nodes(sixel_encode_dag_context_t *context,
                           sixel_encode_dag_node_t *nodes,
                           int node_count)
{
    int index;
    int remaining;
    int progressed;
    unsigned int completed;
    unsigned int satisfied;
    SIXELSTATUS status;

    if (context == NULL || nodes == NULL || node_count <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    completed = 0u;
    remaining = node_count;
    status = SIXEL_OK;
    /* A resumed job retains the completed prefix of its preparation DAG. */
    for (index = 0; index < node_count; ++index) {
        if (nodes[index].done) {
            completed |= 1u << index;
            --remaining;
        }
    }

    while (remaining > 0) {
        progressed = 0;
        for (index = 0; index < node_count; ++index) {
            if (nodes[index].done != 0) {
                continue;
            }
            satisfied = (completed & nodes[index].deps);
            if (satisfied != nodes[index].deps) {
                continue;
            }
            status = nodes[index].run(context);
            if (SIXEL_FAILED(status)) {
                return status;
            }
#if defined(HAVE_METAL)
            if (context->metal_pending)
                return SIXEL_OK;
#endif
            nodes[index].done = 1;
            completed |= (1u << index);
            progressed = 1;
            --remaining;
        }
        if (progressed == 0) {
            return SIXEL_LOGIC_ERROR;
        }
    }

    return status;
}

static SIXELSTATUS
sixel_encode_dag_node_load(sixel_encode_dag_context_t *context)
{
    if (context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

/* Own inputs are admitted at their original sampling boundary. A narrow
 * preparation cap defers launch until Q has returned, retaining the owned
 * sample; W=1 can therefore still overlap P with application. */
static SIXELSTATUS
sixel_encoder_latest_launch(sixel_encode_dag_context_t *context)
{
    sixel_palette_build_request_t *request;
    sixel_frame_t *sample;
    sixel_palette_job_test_hooks_t hooks;
    SIXELSTATUS status;

    request = NULL;
    sample = NULL;
    memset(&hooks, 0, sizeof(hooks));
    status = sixel_palette_build_input_new(&request, &sample,
        context->encoder, context->frame, &context->palette,
        context->planner->working_pixelformat,
        &context->pipeline->palette_scheduler, context->palette_source);
    if (status == SIXEL_OK) {
        if (context->encoder->palette_test_hooks != NULL &&
                context->encoder->palette_test_hooks->build != NULL) {
            context->encoder->palette_test_hooks->build(
                context->encoder->palette_test_hooks->context,
                context->sequence, &hooks);
        }
        status = sixel_palette_store_admit(context->pipeline->palette_store,
            context->sequence, &request, &sample, &hooks,
            &context->own_palette);
    }
    sixel_palette_build_request_free(request);
    sixel_frame_unref(sample);
    if (status != SIXEL_OK) {
        context->palette_job_failure_stage = SIXEL_PALETTE_JOB_FAILURE_SAMPLE;
        context->palette_job_failure_status = status;
        return status;
    }
    if (context->pipeline->palette_scheduler.prepare_limit > 1) {
        status = sixel_palette_store_job_start(context->own_palette,
            &context->pipeline->palette_scheduler);
        context->own_started = status == SIXEL_OK;
        context->own_sync = status != SIXEL_OK && status != SIXEL_FALSE;
    }
    return SIXEL_OK;
}

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
/* Resolve the same positional settings used by staged FP32 palette apply.
 * Adaptive gradients depend on a separate raster and use the staged path. */
static int
sixel_encoder_kmeans_resident_float32_position(sixel_encoder_t const *encoder,
    sixel_resident_float32_request_t *request)
{
    sixel_dither_policy_options_t options = {0};
    sixel_dither_t dither = {0};
    int method;

    method = request->diffuse;
    if (method == SIXEL_DIFFUSE_BLUENOISE_DITHER) {
        dither.ncolors = encoder->reqcolors;
        dither.bluenoise_strength = encoder->bluenoise_strength;
        dither.bluenoise_strength_override =
            encoder->bluenoise_strength_override;
        dither.bluenoise_gradient_factor = encoder->bluenoise_gradient_factor;
        dither.bluenoise_gradient_factor_override =
            encoder->bluenoise_gradient_factor_override;
        dither.bluenoise_phase_x = encoder->bluenoise_phase_x;
        dither.bluenoise_phase_y = encoder->bluenoise_phase_y;
        dither.bluenoise_phase_override = encoder->bluenoise_phase_override;
        dither.bluenoise_size = encoder->bluenoise_size;
        dither.bluenoise_size_override = encoder->bluenoise_size_override;
        dither.bluenoise_seed = encoder->bluenoise_seed;
        dither.bluenoise_seed_override = encoder->bluenoise_seed_override;
        dither.bluenoise_channel_rgb = encoder->bluenoise_channel_rgb;
        dither.bluenoise_channel_override = encoder->bluenoise_channel_override;
        sixel_bluenoise_prepare_options(&dither, &options);
        if (options.bluenoise_gradient_factor != 0.0f)
            return 0;
        request->strength = options.bluenoise_strength;
        request->strength_fixed = encoder->bluenoise_strength_override ||
            sixel_option_resolve_registered_float_binding(
                SIXEL_OPTION_SCHEMA_DIFFUSION, "bluenoise",
                SIXEL_SUBOPTION_BINDING_ID_2(bluenoise_strength,
                    bluenoise_strength_override), &request->strength);
        request->phase_x = (unsigned int)options.bluenoise_phase_x & 63u;
        request->phase_y = (unsigned int)options.bluenoise_phase_y & 63u;
        request->channel_rgb = options.bluenoise_channel_rgb != 0;
    } else if (method == SIXEL_DIFFUSE_A_DITHER) {
        request->strength = encoder->a_dither_strength;
        request->strength_fixed = encoder->a_dither_strength_override;
        if (!encoder->a_dither_strength_override) {
            request->strength = sixel_dither_positional_auto_strength(method,
                encoder->reqcolors);
            request->strength_fixed =
                sixel_option_resolve_registered_float_binding(
                    SIXEL_OPTION_SCHEMA_DIFFUSION, "a_dither",
                    SIXEL_SUBOPTION_BINDING_ID_2(a_dither_strength,
                        a_dither_strength_override), &request->strength);
        }
    } else if (method == SIXEL_DIFFUSE_X_DITHER) {
        request->strength = encoder->x_dither_strength;
        request->strength_fixed = encoder->x_dither_strength_override;
        if (!encoder->x_dither_strength_override) {
            request->strength = sixel_dither_positional_auto_strength(method,
                encoder->reqcolors);
            request->strength_fixed =
                sixel_option_resolve_registered_float_binding(
                    SIXEL_OPTION_SCHEMA_DIFFUSION, "x_dither",
                    SIXEL_SUBOPTION_BINDING_ID_2(x_dither_strength,
                        x_dither_strength_override), &request->strength);
        }
    }
    return isfinite(request->strength);
}

/* The resident solver uses explicit uniform hard bins and PCA seeding.
 * Other initialization and binning models use the staged solver. */
static int
sixel_encoder_kmeans_resident_float32_request(
    sixel_encode_dag_context_t *context,
    sixel_resident_float32_request_t *request)
{
    sixel_encoder_t const *encoder;
    int option_lock, prune, supported, merge_mode;
    double threshold;

    encoder = context->encoder;
    if (context->palette.binning.policy.requested !=
                SIXEL_PALETTE_BINNING_HARD ||
            !encoder->quantize_model_kmeans_backend_override ||
            encoder->quantize_model_kmeans_backend !=
                SIXEL_PALETTE_KMEANS_BACKEND_GPU ||
            !encoder->quantize_model_kmeans_init_override ||
            encoder->quantize_model_kmeans_init_type !=
                SIXEL_PALETTE_KMEANS_INIT_PCA ||
            !encoder->quantize_model_kmeans_binbits_override ||
            encoder->quantize_model_kmeans_binbits < 4u ||
            encoder->quantize_model_kmeans_binbits > 8u ||
            !encoder->quantize_model_kmeans_iter_override)
        return 0;

    option_lock = sixel_encoder_quantize_override_lock_acquire();
    prune = encoder->quantize_model_kmeans_prune_override ?
        encoder->quantize_model_kmeans_prune_policy :
        (int)sixel_get_kmeans_prune_policy();
    supported =
        (encoder->quantize_model_kmeans_mapping_override ?
            encoder->quantize_model_kmeans_mapping_mode :
            (int)sixel_get_kmeans_mapping_mode()) ==
                SIXEL_PALETTE_KMEANS_MAPPING_UNIFORM &&
        (encoder->quantize_model_kmeans_polish_iter_override ?
            encoder->quantize_model_kmeans_polish_iter :
            sixel_get_kmeans_polish_iter()) == 0u &&
        (encoder->quantize_model_kmeans_feedback_override ?
            encoder->quantize_model_kmeans_feedback_mode :
            (int)sixel_get_kmeans_feedback_mode()) ==
                SIXEL_PALETTE_KMEANS_FEEDBACK_OFF &&
        prune != SIXEL_PALETTE_KMEANS_PRUNE_AABB &&
        prune != SIXEL_PALETTE_KMEANS_PRUNE_ELKAN &&
        prune != SIXEL_PALETTE_KMEANS_PRUNE_YINYANG;
    memset(request, 0, sizeof(*request));
    request->colors = (unsigned int)encoder->reqcolors;
    request->binbits = encoder->quantize_model_kmeans_binbits;
    request->restarts = encoder->quantize_model_kmeans_restarts_override ?
        encoder->quantize_model_kmeans_restarts : sixel_get_kmeans_restarts();
    request->seed = encoder->quantize_model_kmeans_seed_override ?
        encoder->quantize_model_kmeans_seed : sixel_get_kmeans_seed();
    request->iterations = encoder->quantize_model_kmeans_iter;
    request->minimum_iterations =
        encoder->quantize_model_kmeans_miniter_override ?
            encoder->quantize_model_kmeans_miniter : sixel_get_kmeans_miniter();
    if (request->minimum_iterations > request->iterations)
        request->minimum_iterations = request->iterations;
    threshold = encoder->quantize_model_kmeans_threshold_override ?
        encoder->quantize_model_kmeans_threshold :
        sixel_palette_kmeans_threshold();
    request->threshold = (float)(threshold / (255.0 * 255.0));
    merge_mode = sixel_resolve_final_merge_mode(encoder->final_merge_mode);
    if (merge_mode == SIXEL_FINAL_MERGE_WARD &&
            request->colors > 0u && request->colors <= SIXEL_PALETTE_MAX) {
        sixel_set_final_merge_target_factor_override(
            encoder->merge_policy_oversplit_override,
            encoder->merge_policy_oversplit);
        sixel_set_final_merge_lloyd_iterations_override(
            encoder->merge_policy_lloyd_override, encoder->merge_policy_lloyd);
        request->ward_colors = sixel_final_merge_target(request->colors,
                                                       merge_mode);
        request->ward_iterations =
            sixel_final_merge_lloyd_iterations(merge_mode);
        sixel_set_final_merge_target_factor_override(0, 0.0);
        sixel_set_final_merge_lloyd_iterations_override(0, 0u);
    }
    sixel_encoder_quantize_override_lock_release(option_lock);
    request->lookup = encoder->lut_policy;
    request->diffuse = encoder->method_for_diffuse;
    return supported &&
        sixel_encoder_kmeans_resident_float32_position(encoder, request);
}

/* Final-only sRGB snap can run before lookup without narrowing the
 * palette. Earlier snap hooks still use the staged path. */
static int
sixel_encoder_resident_float32_snap(sixel_encoder_t const *encoder,
                                    double *rate)
{
    sixel_palette_snap_options_t snap;
    int option_lock, policy, supported;

    memset(&snap, 0, sizeof(snap));
    snap.policy_override = encoder->snap_policy_override;
    snap.policy = encoder->snap_policy;
    snap.timing_override = encoder->snap_policy_timing_override;
    snap.timing = encoder->snap_policy_timing;
    snap.approach_rate_override = encoder->snap_policy_approach_rate_override;
    snap.approach_rate = encoder->snap_policy_approach_rate;
    option_lock = sixel_encoder_quantize_override_lock_acquire();
    sixel_set_palette_snap_override(&snap);
    policy = snap.policy;
    if (!snap.policy_override) {
        policy = SIXEL_PALETTE_SNAP_POLICY_NONE;
        (void)sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_SNAP_POLICY, SIXEL_OPTION_SCOPE_ENCODER,
            &policy);
    }
    if (!sixel_palette_snap_is_enabled())
        policy = SIXEL_PALETTE_SNAP_POLICY_NONE;
    *rate = 1.0;
    if (snap.approach_rate_override)
        *rate = snap.approach_rate;
    else
        (void)sixel_option_resolve_registered_double_binding(
            SIXEL_OPTION_SCHEMA_SNAP_POLICY, NULL,
            SIXEL_SUBOPTION_BINDING_ID_2(snap_policy_approach_rate,
                                        snap_policy_approach_rate_override),
            rate);
    supported = policy == SIXEL_PALETTE_SNAP_POLICY_NONE ||
        (*rate > 0.0 && *rate <= 1.0 &&
         sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_FINAL_OUTPUT) &&
         !sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_SAMPLE) &&
         !sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_INITIAL_SEED) &&
         !sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_QUANTIZER_ITER) &&
         !sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_PRE) &&
         !sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_ITER));
    sixel_set_palette_snap_override(NULL);
    sixel_encoder_quantize_override_lock_release(option_lock);
    return supported ? policy : -1;
}

static int
sixel_encoder_resident_float32_cover(sixel_encoder_t const *encoder,
                                     int *grow, int *soft)
{
    sixel_palette_cover_options_t cover;
    int option_lock;
    unsigned int anchors;

    cover.policy_override = encoder->cover_policy_override;
    cover.policy = encoder->cover_policy;
    cover.grow_override = encoder->cover_policy_grow_override;
    cover.grow = encoder->cover_policy_grow;
    cover.mode_override = encoder->cover_policy_mode_override;
    cover.mode = encoder->cover_policy_mode;
    option_lock = sixel_encoder_quantize_override_lock_acquire();
    sixel_set_palette_cover_override(1, &cover);
    anchors = sixel_palette_cover_float_budget(sixel_palette_cover_policy(),
                                                encoder->reqcolors);
    *soft = anchors != 0u &&
        sixel_palette_cover_mode() == SIXEL_PALETTE_COVER_MODE_SOFT;
    *grow = anchors != 0u && sixel_palette_cover_grow_enabled();
    sixel_set_palette_cover_override(0, NULL);
    sixel_encoder_quantize_override_lock_release(option_lock);
    return (int)anchors;
}

#if defined(HAVE_METAL)
static SIXELSTATUS
sixel_encoder_run_palette_metal_float32(sixel_frame_t *source,
    sixel_filter_sample_grid_t const *grid,
    sixel_resident_float32_request_t *kmeans, unsigned int limit,
    unsigned char *indexes, float *palette, unsigned int *colors, int *retry,
    int average_colors, int snap_policy, double snap_rate,
    unsigned int cover_anchors,
    unsigned int cover_capacity, int cover_grow, int cover_soft,
    sixel_resident_float32_ward_t const *ward,
    sixel_resident_float32_fs_t const *fs,
    int body_gri_limit, sixel_palette_resident_body_t *body)
{
    unsigned char *pixels;
    void *metal_input;
    int format;

    pixels = sixel_frame_get_pixels(source);
    metal_input = sixel_frame_metal_pixels(source, pixels);
    format = sixel_frame_format(source);
    if (kmeans != NULL) {
        kmeans->pixelformat = format;
        kmeans->linear = retry != NULL;
        return sixel_palette_kmeans_metal_float32(kmeans, metal_input, pixels,
            indexes, palette, colors, retry, body);
    }
    return sixel_palette_heckbert_metal_float32(grid, metal_input, pixels,
        format, limit, indexes, palette, colors, retry, average_colors,
        snap_policy, snap_rate, cover_anchors, cover_capacity, cover_grow,
        cover_soft, ward, fs, body_gri_limit, body);
}

#endif
/* Prefer the spelled body when the device can publish it. Keep the
 * original frame for a staged retry or publication through the indexed path. */
static SIXELSTATUS
sixel_encoder_palette_resident_float32(sixel_encode_dag_context_t *context)
{
    sixel_encoder_t *encoder;
    sixel_filter_sample_config_t sampling;
    sixel_filter_sample_grid_t grid;
    sixel_palette_frame_state_t state;
    sixel_palette_resident_body_t body, *body_result;
    sixel_resident_float32_request_t kmeans_request;
    sixel_resident_float32_ward_t ward;
    int option_lock;
    sixel_resident_float32_fs_t fs;
    sixel_resident_float32_fs_t const *fs_options;
#if defined(HAVE_METAL)
    sixel_gpu_lookup_rgbf32_program_view_t lookup, small_lookup;
    sixel_factory_t *factory;
    void *factory_service;
    void *metal_input;
    int retry_conversion;
    static char const backend[] = "metal";
#else
    static char const backend[] = "vulkan";
#endif
    sixel_frame_interface_t *indexed_if;
    sixel_frame_t *indexed;
    sixel_frame_t *gamma;
    sixel_frame_t *source;
    sixel_dither_t *dither;
    sixel_frame_pixels_request_t storage;
    sixel_frame_timeline_t timeline;
    sixel_palette_float32_entries_request_t float_entries;
    sixel_frame_interface_t *source_if;
    sixel_frame_alpha_t alpha;
    unsigned char *indexes;
    unsigned char *bytes;
    float palette[SIXEL_PALETTE_MAX * 3];
    sixel_target_color_axes_t axes;
    unsigned int colors;
    unsigned int i;
    int width, height;
    int kmeans, average_colors, merge_mode, body_gri_limit, snap_policy;
    int cover_anchors, cover_grow, cover_soft;
    double snap_rate;
    unsigned int cover_capacity;
    SIXELSTATUS status;

    encoder = context->encoder;
#if !defined(HAVE_METAL)
    if (!sixel_encoding_planner_resident_float32_eligible(context->planner,
            encoder))
        return SIXEL_FALSE;
#endif
    merge_mode = sixel_resolve_final_merge_mode(encoder->final_merge_mode);
    kmeans = encoder->quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS;
    if ((!kmeans && ((encoder->heckbert_cut_override &&
                      !encoder->heckbert_cut) ||
            (encoder->heckbert_order_override && !encoder->heckbert_order) ||
            encoder->heckbert_weights_override ||
            (encoder->method_for_largest != SIXEL_LARGE_AUTO &&
             encoder->method_for_largest != SIXEL_LARGE_NORM) ||
            (merge_mode != SIXEL_FINAL_MERGE_WARD &&
             encoder->method_for_rep != SIXEL_REP_AUTO &&
             encoder->method_for_rep != SIXEL_REP_AVERAGE_PIXELS &&
             (encoder->method_for_rep != SIXEL_REP_AVERAGE_COLORS ||
              encoder->method_for_diffuse != SIXEL_DIFFUSE_FS)))) ||
            (merge_mode != SIXEL_FINAL_MERGE_NONE &&
             merge_mode != SIXEL_FINAL_MERGE_WARD) ||
            (!kmeans && merge_mode == SIXEL_FINAL_MERGE_WARD &&
             encoder->quantize_model_heckbert_profile ==
                SIXEL_HECKBERT_PROFILE_QUALITY) ||
            context->latest || context->palette_source != NULL ||
            context->palette.sampling.phase != SIXEL_PALETTE_POLICY_RESOLVED ||
            context->palette.sampling.effective !=
                SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID ||
            context->palette.sampling_source !=
                SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME ||
            (context->current_pixelformat != SIXEL_PIXELFORMAT_RGB888 &&
             context->current_pixelformat != SIXEL_PIXELFORMAT_RGBFLOAT32) ||
            (context->current_colorspace != SIXEL_COLORSPACE_SRGB &&
             !sixel_frame_has_metal_linear_srgb(context->frame)) ||
            encoder->working->space != SIXEL_COLORSPACE_SRGB ||
            sixel_encoder_cluster_space(encoder) != SIXEL_COLORSPACE_SRGB ||
            encoder->output_colorspace != SIXEL_COLORSPACE_SRGB ||
            encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY ||
            encoder->working_icc != NULL ||
            encoder->clustering_icc != NULL || encoder->output_icc != NULL ||
            encoder->gamut_mapper != NULL ||
            encoder->palette_sample_solid || encoder->force_palette ||
            encoder->reserved_palette_count || encoder->palette_output ||
            encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT ||
            encoder->sixdelta_enabled || encoder->presentation ||
            encoder->progressive_context || encoder->fdrcs ||
            encoder->fuse_macro || encoder->macro_number >= 0 ||
            encoder->ormode || encoder->output_is_png ||
            (!kmeans && context->palette.binning.policy.requested !=
                SIXEL_PALETTE_BINNING_AUTO &&
             context->palette.binning.policy.requested !=
                SIXEL_PALETTE_BINNING_NONE) ||
            sixel_frame_get_transparent(context->frame) >= 0 ||
            sixel_encoder_frame_has_transparent_mask(context->frame)) {
        return SIXEL_FALSE;
    }
    snap_policy = sixel_encoder_resident_float32_snap(encoder, &snap_rate);
    cover_anchors = sixel_encoder_resident_float32_cover(encoder, &cover_grow,
                                                        &cover_soft);
    if (snap_policy < 0)
        return SIXEL_FALSE;
    cover_capacity = (unsigned int)encoder->reqcolors;
    if (cover_grow) {
        cover_capacity += (unsigned int)cover_anchors;
        if (cover_capacity > SIXEL_PALETTE_MAX)
            cover_capacity = SIXEL_PALETTE_MAX;
        if (!kmeans && encoder->method_for_diffuse != SIXEL_DIFFUSE_NONE)
            return SIXEL_FALSE;
    }
    if (kmeans) {
        if (!sixel_encoder_kmeans_resident_float32_request(context,
                &kmeans_request))
            return SIXEL_FALSE;
#if defined(HAVE_METAL)
        if (!sixel_encoding_planner_resident_kmeans_point(encoder->lut_policy,
                encoder->method_for_diffuse))
            return SIXEL_FALSE;
        if (encoder->lut_policy != SIXEL_LUT_POLICY_NONE) {
            status = sixel_factory_get_default(&factory_service);
            if (status != SIXEL_OK)
                return SIXEL_FALSE;
            factory = factory_service;
            status = sixel_gpu_palette_describe_rgbf32_lookup(factory,
                encoder->allocator, encoder->lut_policy, cover_capacity,
                &lookup);
            if (status == SIXEL_OK && cover_capacity > 32) {
                status = sixel_gpu_palette_describe_rgbf32_lookup(factory,
                    encoder->allocator, encoder->lut_policy, 32,
                    &small_lookup);
            } else if (status == SIXEL_OK) {
                small_lookup = lookup;
            }
            factory->vtbl->unref(factory);
            if (status != SIXEL_OK)
                return SIXEL_FALSE;
            kmeans_request.program = &lookup;
            kmeans_request.small_build_groups = small_lookup.build_groups;
        }
#endif
    }
    sixel_encoder_target_color_axes(encoder, &axes);
    if (axes.aim != SIXEL_TARGET_COLOR_AIM_SOURCE ||
            axes.cluster != SIXEL_TARGET_COLOR_CLUSTER_SOURCE)
        return SIXEL_FALSE;

    fs_options = NULL;
    if (encoder->method_for_diffuse == SIXEL_DIFFUSE_FS) {
        if (kmeans) return SIXEL_FALSE;
        fs = (sixel_resident_float32_fs_t){
            .scan = encoder->method_for_scan, .clamp = encoder->clamp_policy,
            .threshold = encoder->clamp_threshold,
            .deadzone = encoder->diffusion_deadzone,
            .perturb = encoder->diffusion_perturb,
            .perturb_seed = (uint32_t)encoder->diffusion_perturb_seed,
            .color_limit = (unsigned int)encoder->reqcolors
        };
        if (encoder->lut_policy != SIXEL_LUT_POLICY_NONE) {
            if (encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT ||
                    !sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                                                      SIXEL_DIFFUSE_FS))
                return SIXEL_FALSE;
#if defined(HAVE_METAL)
            status = sixel_factory_get_default(&factory_service);
            if (status != SIXEL_OK)
                return SIXEL_FALSE;
            factory = factory_service;
            status = sixel_gpu_palette_describe_rgbf32_lookup(factory,
                encoder->allocator, encoder->lut_policy, encoder->reqcolors,
                &lookup);
            factory->vtbl->unref(factory);
            if (status != SIXEL_OK)
                return SIXEL_FALSE;
            fs.lookup = &lookup;
            fs.cell = sixel_gpu_palette_rgbf32_cell_lookup(encoder->lut_policy);
#else
            if (encoder->lut_policy == SIXEL_LUT_POLICY_AUTO)
                return SIXEL_FALSE;
#endif
        }
        fs_options = &fs;
    }

    average_colors = encoder->method_for_rep == SIXEL_REP_AVERAGE_COLORS ||
        (encoder->method_for_rep == SIXEL_REP_AUTO &&
         encoder->method_for_diffuse == SIXEL_DIFFUSE_FS);

    width = sixel_frame_get_width(context->frame);
    height = sixel_frame_get_height(context->frame);
    if (width <= 0 || height <= 0 ||
            (unsigned int)width > UINT_MAX / 12u / (unsigned int)height ||
            encoder->reqcolors <= 0 || encoder->reqcolors > SIXEL_PALETTE_MAX ||
            (encoder->palette_sample_override &&
             !encoder->palette_sample_target))
        return SIXEL_FALSE;
    if (sixel_encoder_is_cancel_requested(encoder))
        return SIXEL_INTERRUPTED;
    source_if = sixel_frame_as_interface(context->frame);
    status = source_if->vtbl->get_alpha(source_if, &alpha);
    if (status != SIXEL_OK || alpha.values != NULL)
        return SIXEL_FALSE;
#if defined(HAVE_METAL)
    if (!context->metal_pending &&
            !sixel_encoding_planner_select_metal_float32_palette(
                context->planner, encoder))
        return SIXEL_FALSE;

#endif
    memset(&ward, 0, sizeof(ward));
    if (!kmeans && merge_mode == SIXEL_FINAL_MERGE_WARD) {
        option_lock = sixel_encoder_quantize_override_lock_acquire();
        sixel_set_final_merge_target_factor_override(
            encoder->merge_policy_oversplit_override,
            encoder->merge_policy_oversplit);
        sixel_set_final_merge_lloyd_iterations_override(
            encoder->merge_policy_lloyd_override, encoder->merge_policy_lloyd);
        ward.oversplit = sixel_final_merge_target(
            (unsigned int)encoder->reqcolors, merge_mode);
        ward.lloyd = sixel_final_merge_lloyd_iterations(merge_mode);
        sixel_set_final_merge_target_factor_override(0, 0.0);
        sixel_set_final_merge_lloyd_iterations_override(0, 0u);
        sixel_encoder_quantize_override_lock_release(option_lock);
        ward.representative = encoder->method_for_rep;
        if (ward.representative == SIXEL_REP_AUTO) {
            ward.representative =
                encoder->method_for_diffuse == SIXEL_DIFFUSE_NONE ?
                    SIXEL_REP_AVERAGE_PIXELS : SIXEL_REP_AVERAGE_COLORS;
        }
        if (ward.oversplit <= (unsigned int)encoder->reqcolors &&
                ward.representative == SIXEL_REP_CENTER_BOX)
            return SIXEL_FALSE;
    }

    memset(&body, 0, sizeof(body));
    body_result = NULL;
    body_gri_limit = -1;
    if (encoder->lut_policy == SIXEL_LUT_POLICY_6BIT &&
            encoder->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
            sixel_encoding_planner_resident_body_eligible(encoder,
                context->frame, (size_t)width * height, context->multiframe,
                context->delay)) {
        body_result = &body;
        body_gri_limit = encoder->has_gri_arg_limit;
#if defined(HAVE_METAL)
        if (!context->metal_pending)
            sixel_encoding_planner_record_metal_palette(context->planner,
                SIXEL_PLANNER_PALETTE_METAL_BODY_FLOAT32);
#endif
    }

    memset(&sampling, 0, sizeof(sampling));
    sampling.reqcolors = encoder->reqcolors;
    sampling.quality_mode = encoder->quality_mode;
    sampling.palette_sample_override = encoder->palette_sample_override;
    sampling.palette_sample_target = encoder->palette_sample_target;
    sixel_filter_sample_plan_grid(&sampling, width, height, &grid);

    if (!kmeans) {
        memset(&kmeans_request, 0, sizeof(kmeans_request));
        kmeans_request.colors = (unsigned int)encoder->reqcolors;
        kmeans_request.ward_colors = ward.oversplit;
        kmeans_request.ward_iterations = ward.lloyd;
        kmeans_request.lookup = encoder->lut_policy;
        kmeans_request.diffuse = encoder->method_for_diffuse;
    }
    kmeans_request.grid = &grid;
    kmeans_request.body_gri_limit = body_gri_limit;
    kmeans_request.snap_policy = snap_policy;
    kmeans_request.snap_rate = snap_rate;
    kmeans_request.cover_anchors = (unsigned int)cover_anchors;
    kmeans_request.cover_capacity = cover_capacity;
    kmeans_request.cover_grow = cover_grow;
    kmeans_request.cover_soft = cover_soft;
#if defined(HAVE_METAL)
    if (kmeans && context->metal_slot != NULL && !context->metal_pending) {
        source = context->frame;
        kmeans_request.pixelformat = sixel_frame_format(source);
        kmeans_request.linear =
            context->current_colorspace != SIXEL_COLORSPACE_SRGB;
        metal_input = sixel_frame_metal_pixels(source,
                                              sixel_frame_get_pixels(source));
        status = sixel_palette_kmeans_metal_float32_submit(context->metal_slot,
            &kmeans_request, metal_input, sixel_frame_get_pixels(source));
        if (status == SIXEL_OK) {
            context->metal_pending = 1;
            sixel_trace_topic_message("playback_pipeline",
                "LSXKMF32SUBMIT1|sequence=%llu|slot=%p",
                (unsigned long long)context->sequence,
                (void *)context->metal_slot);
            return SIXEL_OK;
        }
    }
#endif
    indexed = NULL;
    gamma = NULL;
    source = context->frame;
    dither = NULL;
    indexes = sixel_allocator_malloc(encoder->allocator,
                                     (size_t)width * (size_t)height);
    bytes = sixel_allocator_malloc(encoder->allocator, 3u * SIXEL_PALETTE_MAX);
    status = SIXEL_BAD_ALLOCATION;
    if (indexes == NULL || bytes == NULL)
        goto end;
    status = source_if->vtbl->get_timeline(source_if, &timeline);
    if (status != SIXEL_OK)
        goto end;

#if defined(HAVE_METAL)
    retry_conversion = 0;
    if (context->metal_pending) {
        status = sixel_palette_kmeans_metal_float32_collect(
            context->metal_slot, indexes, palette, &colors,
            context->current_colorspace == SIXEL_COLORSPACE_SRGB ? NULL :
                &retry_conversion, body_result);
        context->metal_pending = 0;
    } else {
        status = sixel_encoder_run_palette_metal_float32(source, &grid,
            kmeans ? &kmeans_request : NULL, (unsigned int)encoder->reqcolors,
            indexes, palette, &colors,
            context->current_colorspace == SIXEL_COLORSPACE_SRGB ? NULL :
                &retry_conversion, average_colors, snap_policy, snap_rate,
            (unsigned int)cover_anchors, cover_capacity, cover_grow,
            cover_soft, &ward, fs_options,
            body_gri_limit, body_result);
    }
    if (status == SIXEL_FALSE && retry_conversion) {
        /* The original linear frame is intact. The staged converter can
         * resolve rounding misses with the reference CPU transfer. */
        if (sixel_encoder_is_cancel_requested(encoder)) {
            status = SIXEL_INTERRUPTED;
            goto end;
        }
        status = sixel_frame_view_profile_rgb(source, encoder->allocator,
                                              &gamma);
        if (status != SIXEL_OK)
            goto end;
        status = sixel_frame_convert_metal_srgb(gamma, 0);
        if (status != SIXEL_OK)
            goto end;
        status = sixel_encoder_run_palette_metal_float32(gamma, &grid,
            kmeans ? &kmeans_request : NULL, (unsigned int)encoder->reqcolors,
            indexes, palette, &colors, NULL, average_colors, snap_policy,
            snap_rate, (unsigned int)cover_anchors, cover_capacity,
            cover_grow, cover_soft, &ward, fs_options,
            body_gri_limit, body_result);
    }
#else
    kmeans_request.pixelformat = sixel_frame_format(source);
    status = sixel_palette_vulkan_resident_float32(&kmeans_request,
        fs_options, !kmeans,
        ward.oversplit ? ward.representative : average_colors ?
            SIXEL_REP_AVERAGE_COLORS : SIXEL_REP_AVERAGE_PIXELS,
        sixel_frame_get_pixels(source), indexes, palette, &colors, body_result);
#endif
    if (status != SIXEL_OK)
        goto end;
    if (sixel_encoder_is_cancel_requested(encoder)) {
        status = SIXEL_INTERRUPTED;
        goto end;
    }
    state = context->palette;
    status = sixel_palette_policy_mark_executed(&state.sampling);
    if (status == SIXEL_OK)
        status = sixel_palette_policy_resolve(&state.quantizer,
            encoder->quantize_model, SIXEL_PALETTE_RESOLUTION_EXPLICIT);
    if (status == SIXEL_OK)
        status = sixel_palette_policy_mark_executed(&state.quantizer);
    if (status == SIXEL_OK && !kmeans)
        status = sixel_palette_binning_resolve(&state.binning,
            SIXEL_PALETTE_BINNING_NONE, 0u, SIXEL_PALETTE_BINNING_GRID_NONE,
            SIXEL_PALETTE_BINNING_KERNEL_NONE,
            SIXEL_PALETTE_BINNING_BACKEND_DIRECT, grid.count,
            state.binning.policy.requested == SIXEL_PALETTE_BINNING_AUTO
                ? SIXEL_PALETTE_RESOLUTION_QUANTIZER_CAPABILITY
                : SIXEL_PALETTE_RESOLUTION_EXPLICIT);
    if (status == SIXEL_OK && kmeans)
        status = sixel_palette_binning_resolve(&state.binning,
            SIXEL_PALETTE_BINNING_HARD, kmeans_request.binbits,
            SIXEL_PALETTE_BINNING_GRID_UNIFORM,
            SIXEL_PALETTE_BINNING_KERNEL_NONE,
            SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE, grid.count,
            SIXEL_PALETTE_RESOLUTION_EXPLICIT);
    if (status == SIXEL_OK)
        status = sixel_palette_policy_mark_executed(&state.binning.policy);
    if (status != SIXEL_OK)
        goto end;

    if (body.bytes != NULL) {
        context->resident_body.serialized = body.bytes;
        context->resident_body.serialized_size = body.size;
        context->resident_body.header.width = width;
        context->resident_body.header.height = height;
        context->resident_body.header.use_raster_attributes = 1;
        context->deferred.ready = &context->resident_body;
        context->palette = state;
        context->resident_indexed = 1;
        body.bytes = NULL;
        sixel_trace_topic_message("palette_contract",
            "LSXBODYRESIDENT1|backend=%s|bytes=%d|precision=float32",
            backend, body.size);
        goto end;
    }
#if defined(HAVE_METAL)
    if (body_result != NULL)
        sixel_encoding_planner_record_metal_palette(context->planner,
            kmeans ? SIXEL_PLANNER_PALETTE_METAL_KMEANS_FLOAT32 :
                SIXEL_PLANNER_PALETTE_METAL_HECKBERT_FLOAT32);

#endif
    for (i = 0; i < 3u * colors; ++i) {
        bytes[i] = sixel_pixelformat_float_channel_to_byte(
            SIXEL_PIXELFORMAT_RGBFLOAT32, (int)(i % 3u), palette[i]);
    }
    status = sixel_dither_new(&dither, (int)colors, encoder->allocator);
    if (status != SIXEL_OK)
        goto end;
    sixel_dither_set_palette(dither, bytes);
    float_entries.entries = palette;
    float_entries.colors = colors;
    float_entries.depth = 3 * sizeof(float);
    status = dither->palette->vtbl->init_entries_float32(dither->palette,
                                                       &float_entries);
    if (status == SIXEL_OK)
        status = sixel_palette_prepare_rgb101(dither->palette,
            SIXEL_COLORSPACE_SRGB, SIXEL_PALETTE_OUTPUT_LEGACY);
    if (status != SIXEL_OK)
        goto end;
    dither->use_rgb101_palette = 1;
    dither->resident_indexed = 1;
    /* The completed device apply used this GPU-written palette count. */
    dither->resident_gpu_colors = colors;
    dither->gpu_policy = encoder->gpu_policy;
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_PAL8);
    sixel_dither_set_diffusion_type(dither, SIXEL_DIFFUSE_NONE);

    status = sixel_frame_create_interface_from_factory(encoder->allocator,
                                                       &indexed_if);
    if (status != SIXEL_OK)
        goto end;
    indexed = (sixel_frame_t *)indexed_if;
    storage.pixels = indexes;
    storage.palette = bytes;
    storage.width = width;
    storage.height = height;
    storage.pixelformat = SIXEL_PIXELFORMAT_PAL8;
    storage.colorspace = SIXEL_COLORSPACE_SRGB;
    storage.ncolors = (int)colors;
    storage.kind = SIXEL_FRAME_PIXELS_U8;
    status = indexed_if->vtbl->init_pixels(indexed_if, &storage);
    if (status != SIXEL_OK)
        goto end;
    indexes = NULL;
    bytes = NULL;
    timeline.handoff_shareable = 0;
    status = indexed_if->vtbl->set_timeline(indexed_if, &timeline);
    if (status != SIXEL_OK)
        goto end;
    context->frame = indexed;
    context->dither = dither;
    context->current_pixelformat = SIXEL_PIXELFORMAT_PAL8;
    context->palette = state;
    context->resident_indexed = 1;
    indexed = NULL;
    dither = NULL;

end:
#if defined(HAVE_METAL)
    if (context->metal_pending) {
        sixel_palette_kmeans_metal_float32_discard(context->metal_slot);
        context->metal_pending = 0;
    }
    if (status == SIXEL_FALSE)
        sixel_encoding_planner_record_metal_palette(context->planner,
            SIXEL_PLANNER_PALETTE_STAGED);
#endif
    free(body.bytes);
    sixel_allocator_free(encoder->allocator, indexes);
    sixel_allocator_free(encoder->allocator, bytes);
    sixel_frame_unref(indexed);
    sixel_frame_unref(gamma);
    sixel_dither_unref(dither);
    return status;
}
#endif

#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
/* Admit only requests whose sampling, numeric space and output semantics
 * match the fused GPU pipeline. LATEST keeps its snapshot selection and
 * therefore uses the ordinary palette DAG. */
static SIXELSTATUS
sixel_encoder_gpu_resident(sixel_encode_dag_context_t *context)
{
    sixel_encoder_t *encoder;
    sixel_palette_resident_request_t request;
    sixel_palette_resident_body_t body;
    sixel_palette_frame_state_t state;
    sixel_palette_quantizer_resolver_input_t quantizer_input;
    sixel_palette_quantizer_selection_t quantizer;
    sixel_filter_sample_config_t sampling;
    sixel_filter_sample_grid_t grid;
    sixel_filter_t sample_filter;
    sixel_palette_cover_options_t cover;
    sixel_palette_snap_options_t snap;
    sixel_frame_t *indexed;
    sixel_frame_interface_t *source_if;
    sixel_frame_interface_t *indexed_if;
    sixel_frame_timeline_t timeline;
    sixel_frame_pixels_request_t storage;
    sixel_dither_t *dither;
    unsigned char *pixels;
    unsigned char *palette;
    size_t count, samples;
    unsigned int colors;
#if defined(HAVE_METAL)
    static char const backend[] = "metal";
    sixel_gpu_palette_request_t position;
    sixel_planner_palette_route_t route;
    void *metal_input;
#else
    static char const backend[] = "vulkan";
#endif
    int width, height, prune, option_lock, heckbert, merge_mode, diffuse;
    SIXELSTATUS status;

    encoder = context->encoder;
    merge_mode = sixel_resolve_final_merge_mode(encoder->final_merge_mode);
    diffuse = encoder->method_for_diffuse;
#if defined(HAVE_METAL)
    if (!sixel_encoding_planner_resident_kmeans_point(encoder->lut_policy,
            diffuse))
        return SIXEL_FALSE;
#else
    if (diffuse != SIXEL_DIFFUSE_NONE)
        return SIXEL_FALSE;
#endif
    if (context->latest || context->palette_source != NULL ||
            context->clip_active ||
            context->palette.sampling.phase != SIXEL_PALETTE_POLICY_RESOLVED ||
            context->palette.sampling.effective !=
                SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID ||
            context->current_pixelformat != SIXEL_PIXELFORMAT_RGB888 ||
            context->planner == NULL ||
            context->planner->working_pixelformat !=
                SIXEL_PIXELFORMAT_RGB888 ||
            context->current_colorspace != SIXEL_COLORSPACE_SRGB ||
            sixel_encoder_cluster_space(encoder) != SIXEL_COLORSPACE_SRGB ||
            encoder->output_colorspace != SIXEL_COLORSPACE_SRGB ||
            encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY ||
            encoder->output_icc != NULL || encoder->gamut_mapper != NULL ||
            encoder->gpu_policy != SIXEL_GPU_POLICY_FORCE ||
            (merge_mode != SIXEL_FINAL_MERGE_NONE &&
             merge_mode != SIXEL_FINAL_MERGE_WARD) ||
            encoder->palette_sample_solid || encoder->force_palette ||
            encoder->reserved_palette_count || encoder->palette_output ||
            encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT ||
#if !defined(HAVE_METAL)
            encoder->lut_policy != SIXEL_LUT_POLICY_6BIT ||
#endif
            encoder->pixelwidth > 0 || encoder->pixelheight > 0 ||
            encoder->percentwidth > 0 || encoder->percentheight > 0 ||
            encoder->sixdelta_enabled || encoder->presentation ||
            encoder->progressive_context || encoder->fdrcs ||
            encoder->fuse_macro || encoder->macro_number >= 0 ||
            encoder->ormode || encoder->output_is_png ||
            sixel_frame_get_transparent(context->frame) >= 0 ||
            sixel_encoder_frame_has_transparent_mask(context->frame))
        return SIXEL_FALSE;

    quantizer_input.requested = context->palette.quantizer.requested;
    quantizer_input.binning_requested =
        context->palette.binning.policy.requested;
    status = sixel_palette_quantizer_select(&quantizer_input, &quantizer);
    if (status != SIXEL_OK)
        return SIXEL_FALSE;
    heckbert = quantizer.effective == SIXEL_QUANTIZE_MODEL_MEDIANCUT;
    if (heckbert) {
        /* Preserve 6bit admission because the staged and resident
         * palettes can differ. The Heckbert builder defaults to SSE cut
         * and order, with norm as the automatic largest-axis policy. */
        if (encoder->lut_policy != SIXEL_LUT_POLICY_6BIT ||
                diffuse != SIXEL_DIFFUSE_NONE ||
                (encoder->heckbert_cut_override && !encoder->heckbert_cut) ||
                (encoder->heckbert_order_override &&
                 !encoder->heckbert_order) ||
                encoder->heckbert_weights_override ||
                (encoder->method_for_largest != SIXEL_LARGE_AUTO &&
                 encoder->method_for_largest != SIXEL_LARGE_NORM) ||
                (merge_mode != SIXEL_FINAL_MERGE_WARD &&
                 encoder->method_for_rep != SIXEL_REP_AUTO &&
                 encoder->method_for_rep != SIXEL_REP_AVERAGE_PIXELS) ||
                (merge_mode == SIXEL_FINAL_MERGE_WARD &&
                 encoder->quantize_model_heckbert_profile ==
                    SIXEL_HECKBERT_PROFILE_QUALITY) ||
                !encoder->snap_policy_override ||
                encoder->snap_policy != SIXEL_PALETTE_SNAP_POLICY_REVERSIBLE ||
                (context->palette.binning.policy.requested !=
                    SIXEL_PALETTE_BINNING_AUTO &&
                 context->palette.binning.policy.requested !=
                    SIXEL_PALETTE_BINNING_NONE))
            return SIXEL_FALSE;
    } else if (context->palette.binning.policy.requested !=
                   SIXEL_PALETTE_BINNING_HARD ||
            encoder->quantize_model != SIXEL_QUANTIZE_MODEL_KMEANS ||
            !encoder->quantize_model_kmeans_backend_override ||
            encoder->quantize_model_kmeans_backend !=
                SIXEL_PALETTE_KMEANS_BACKEND_GPU ||
            !encoder->quantize_model_kmeans_init_override ||
            encoder->quantize_model_kmeans_init_type !=
                SIXEL_PALETTE_KMEANS_INIT_PCA ||
            !encoder->quantize_model_kmeans_binbits_override ||
            encoder->quantize_model_kmeans_binbits != 5u ||
            !encoder->quantize_model_kmeans_iter_override) {
        return SIXEL_FALSE;
    }

    /* Treat environment and option values exactly as the ordinary builder
     * does. These getters also provide defaults for unset sub-options. */
    memset(&request, 0, sizeof(request));
    request.quantizer = quantizer.effective;
    request.lookup_policy = encoder->lut_policy;
    option_lock = sixel_encoder_quantize_override_lock_acquire();
    if (!heckbert) {
        prune = encoder->quantize_model_kmeans_prune_override ?
            encoder->quantize_model_kmeans_prune_policy :
            (int)sixel_get_kmeans_prune_policy();
        if ((encoder->quantize_model_kmeans_mapping_override ?
                    encoder->quantize_model_kmeans_mapping_mode :
                    (int)sixel_get_kmeans_mapping_mode()) !=
                SIXEL_PALETTE_KMEANS_MAPPING_UNIFORM ||
                (encoder->quantize_model_kmeans_restarts_override ?
                    encoder->quantize_model_kmeans_restarts :
                    sixel_get_kmeans_restarts()) > 1u ||
                (encoder->quantize_model_kmeans_polish_iter_override ?
                    encoder->quantize_model_kmeans_polish_iter :
                    sixel_get_kmeans_polish_iter()) != 0u ||
                (encoder->quantize_model_kmeans_feedback_override ?
                    encoder->quantize_model_kmeans_feedback_mode :
                    (int)sixel_get_kmeans_feedback_mode()) !=
                SIXEL_PALETTE_KMEANS_FEEDBACK_OFF ||
                prune == SIXEL_PALETTE_KMEANS_PRUNE_AABB ||
                prune == SIXEL_PALETTE_KMEANS_PRUNE_ELKAN ||
                prune == SIXEL_PALETTE_KMEANS_PRUNE_YINYANG) {
            sixel_encoder_quantize_override_lock_release(option_lock);
            return SIXEL_FALSE;
        }
        request.max_iterations = encoder->quantize_model_kmeans_iter;
        request.min_iterations =
            encoder->quantize_model_kmeans_miniter_override
            ? encoder->quantize_model_kmeans_miniter
            : sixel_get_kmeans_miniter();
        if (request.min_iterations > request.max_iterations)
            request.min_iterations = request.max_iterations;
        request.threshold = encoder->quantize_model_kmeans_threshold_override ?
            (float)encoder->quantize_model_kmeans_threshold :
            (float)sixel_palette_kmeans_threshold();
    }

    memset(&cover, 0, sizeof(cover));
    cover.policy_override = encoder->cover_policy_override;
    cover.policy = encoder->cover_policy;
    cover.grow_override = encoder->cover_policy_grow_override;
    cover.grow = encoder->cover_policy_grow;
    cover.mode_override = encoder->cover_policy_mode_override;
    cover.mode = encoder->cover_policy_mode;
    sixel_set_palette_cover_override(cover.policy_override ||
        cover.grow_override || cover.mode_override, &cover);
    request.cover = (unsigned int)sixel_palette_cover_policy();
    request.soft = sixel_palette_cover_mode() == SIXEL_PALETTE_COVER_MODE_SOFT;
    request.grow = sixel_palette_cover_grow_enabled();
    sixel_set_palette_cover_override(0, NULL);

    memset(&snap, 0, sizeof(snap));
    snap.policy_override = encoder->snap_policy_override;
    snap.policy = encoder->snap_policy;
    snap.timing_override = encoder->snap_policy_timing_override;
    snap.timing = encoder->snap_policy_timing;
    snap.approach_rate_override = encoder->snap_policy_approach_rate_override;
    snap.approach_rate = encoder->snap_policy_approach_rate;
    sixel_set_palette_snap_override(&snap);
    request.snap = sixel_palette_snap_is_enabled();
    if (request.snap && (!sixel_palette_should_snap(
            SIXEL_PALETTE_SNAP_STAGE_FINAL_OUTPUT) ||
            sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_SAMPLE) ||
            sixel_palette_should_snap(SIXEL_PALETTE_SNAP_STAGE_INITIAL_SEED) ||
            sixel_palette_should_snap(
                SIXEL_PALETTE_SNAP_STAGE_QUANTIZER_ITER) ||
            sixel_palette_should_snap(
                SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_PRE) ||
            sixel_palette_should_snap(
                SIXEL_PALETTE_SNAP_STAGE_FINAL_MERGE_ITER))) {
        sixel_set_palette_snap_override(NULL);
        sixel_encoder_quantize_override_lock_release(option_lock);
        return SIXEL_FALSE;
    }
    sixel_set_palette_snap_override(NULL);
    request.snap_rate = 1.0;
    if (encoder->snap_policy_approach_rate_override) {
        request.snap_rate = encoder->snap_policy_approach_rate;
    } else {
        (void)sixel_option_resolve_registered_double_binding(
            SIXEL_OPTION_SCHEMA_SNAP_POLICY, NULL,
            SIXEL_SUBOPTION_BINDING_ID_2(snap_policy_approach_rate,
                                        snap_policy_approach_rate_override),
            &request.snap_rate);
    }
    if (merge_mode == SIXEL_FINAL_MERGE_WARD) {
        sixel_set_final_merge_target_factor_override(
            encoder->merge_policy_oversplit_override,
            encoder->merge_policy_oversplit);
        sixel_set_final_merge_lloyd_iterations_override(
            encoder->merge_policy_lloyd_override, encoder->merge_policy_lloyd);
        request.ward_colors = sixel_final_merge_target(
            (unsigned int)encoder->reqcolors, merge_mode);
        request.ward_iterations =
            sixel_final_merge_lloyd_iterations(merge_mode);
        sixel_set_final_merge_target_factor_override(0, 0.0);
        sixel_set_final_merge_lloyd_iterations_override(0, 0u);
        if (encoder->method_for_rep == SIXEL_REP_CENTER_BOX)
            request.representative = 1u;
        else if (encoder->method_for_rep == SIXEL_REP_AVERAGE_COLORS)
            request.representative = 2u;
    }
    sixel_encoder_quantize_override_lock_release(option_lock);
    /* Reversible input buckets are the numeric contract of the Heckbert
     * representative shader. A zero approach rate disables that histogram. */
    if (heckbert && !request.snap)
        return SIXEL_FALSE;

    source_if = sixel_frame_as_interface(context->frame);
    status = source_if->vtbl->get_timeline(source_if, &timeline);
    if (status != SIXEL_OK)
        return status;
    width = sixel_frame_get_width(context->frame);
    height = sixel_frame_get_height(context->frame);
    request.colors = (unsigned int)encoder->reqcolors;
    if (width <= 0 || height <= 0 || !request.colors ||
            request.colors > 256 || (unsigned int)width > UINT_MAX / 3u /
                (unsigned int)height)
        return SIXEL_FALSE;
    count = (size_t)width * (unsigned int)height;
    if (sixel_encoder_is_cancel_requested(encoder))
        return SIXEL_INTERRUPTED;
    if (request.ward_colors && (request.ward_colors <= request.colors ||
            request.ward_colors > SIXEL_WARD_MAX_CLUSTERS))
        return SIXEL_FALSE;
    if (encoder->palette_sample_override && !encoder->palette_sample_target)
        return SIXEL_FALSE;
    memset(&sampling, 0, sizeof(sampling));
    sampling.policy = context->palette.sampling.effective;
    sampling.source = context->palette.sampling_source;
    sampling.skip_solid = 1;
    sampling.grid_output = &grid;
    sampling.reqcolors = encoder->reqcolors;
    sampling.quality_mode = encoder->quality_mode;
    sampling.palette_sample_override = encoder->palette_sample_override;
    sampling.palette_sample_target = encoder->palette_sample_target;
    status = sixel_filter_factory_init_by_kind(SIXEL_FILTER_KIND_SAMPLE,
                                              &sampling, &sample_filter);
    if (status != SIXEL_OK)
        return status;
    sixel_filter_bind_input(&sample_filter, &context->frame,
        SIXEL_PIXELFORMAT_RGB888, SIXEL_COLORSPACE_SRGB);
    status = sixel_filter_run(&sample_filter, encoder->allocator,
                              encoder->logger);
    sixel_filter_teardown(&sample_filter);
    if (status != SIXEL_OK)
        return status;
    samples = grid.count;
    if (samples == 0u || samples > 32768u)
        return SIXEL_FALSE;
#if defined(HAVE_METAL)
    route = sixel_encoding_planner_select_metal_palette(context->planner,
        encoder, context->frame, count, context->multiframe, context->delay,
        diffuse == SIXEL_DIFFUSE_NONE &&
            encoder->lut_policy == SIXEL_LUT_POLICY_6BIT, &metal_input);
    if (diffuse != SIXEL_DIFFUSE_NONE) {
        if (samples <= request.colors)
            return SIXEL_FALSE;
        memset(&position, 0, sizeof(position));
        position.method_for_diffuse = diffuse;
        position.dither_program = sixel_gpu_dither_byte_program(diffuse);
        position.ncolors = (int)request.colors;
        if (diffuse == SIXEL_DIFFUSE_A_DITHER) {
            position.positional_strength = encoder->a_dither_strength;
            position.positional_strength_override =
                encoder->a_dither_strength_override;
        } else if (diffuse == SIXEL_DIFFUSE_X_DITHER) {
            position.positional_strength = encoder->x_dither_strength;
            position.positional_strength_override =
                encoder->x_dither_strength_override;
        } else {
            position.bluenoise_strength = encoder->bluenoise_strength;
            position.bluenoise_strength_override =
                encoder->bluenoise_strength_override;
            position.bluenoise_gradient_factor =
                encoder->bluenoise_gradient_factor;
            position.bluenoise_gradient_factor_override =
                encoder->bluenoise_gradient_factor_override;
            position.bluenoise_phase_x = encoder->bluenoise_phase_x;
            position.bluenoise_phase_y = encoder->bluenoise_phase_y;
            position.bluenoise_phase_override =
                encoder->bluenoise_phase_override;
            position.bluenoise_channel_rgb = encoder->bluenoise_channel_rgb;
            position.bluenoise_channel_override =
                encoder->bluenoise_channel_override;
            position.bluenoise_seed = encoder->bluenoise_seed;
            position.bluenoise_seed_override = encoder->bluenoise_seed_override;
            position.bluenoise_size = encoder->bluenoise_size;
            position.bluenoise_size_override = encoder->bluenoise_size_override;
        }
        request.position = &position;
    }
#endif
    request.grid = &grid;

    indexed = NULL;
    dither = NULL;
    pixels = NULL;
    palette = NULL;
    /* Keep the fallback input and plan intact until PAL8 owns the result. */
    state = context->palette;
    status = sixel_palette_policy_mark_executed(&state.sampling);
    if (status == SIXEL_OK)
        status = sixel_palette_policy_resolve(&state.quantizer,
            request.quantizer, quantizer.reason);
    if (status == SIXEL_OK)
        status = sixel_palette_policy_mark_executed(&state.quantizer);
    if (status == SIXEL_OK && heckbert)
        status = sixel_palette_binning_resolve(&state.binning,
            SIXEL_PALETTE_BINNING_NONE, 0u, SIXEL_PALETTE_BINNING_GRID_NONE,
            SIXEL_PALETTE_BINNING_KERNEL_NONE,
            SIXEL_PALETTE_BINNING_BACKEND_DIRECT, samples,
            state.binning.policy.requested == SIXEL_PALETTE_BINNING_AUTO
                ? SIXEL_PALETTE_RESOLUTION_QUANTIZER_CAPABILITY
                : SIXEL_PALETTE_RESOLUTION_EXPLICIT);
    if (status == SIXEL_OK && !heckbert)
        status = sixel_palette_binning_resolve(&state.binning,
            SIXEL_PALETTE_BINNING_HARD, 5u, SIXEL_PALETTE_BINNING_GRID_UNIFORM,
            SIXEL_PALETTE_BINNING_KERNEL_NONE,
            SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE,
            samples, SIXEL_PALETTE_RESOLUTION_EXPLICIT);
    if (status == SIXEL_OK)
        status = sixel_palette_policy_mark_executed(&state.binning.policy);
    if (status != SIXEL_OK)
        goto end;

    /* The legacy RGB body consumes the same private indexed buffers as
     * the lookup. Other wire modes retain the indexed output entry point. */
#if defined(HAVE_METAL)
    if (route == SIXEL_PLANNER_PALETTE_METAL_BODY) {
#else
    if (!context->multiframe && context->delay <= 0 &&
            !encoder->penetrate_multiplexer &&
            encoder->transparent_offset_left == 0 &&
            encoder->transparent_offset_top == 0 &&
            encoder->palette_type != SIXEL_PALETTETYPE_HLS &&
            encoder->encode_policy != SIXEL_ENCODEPOLICY_SIZE &&
            width <= 2048 && height <= 2048 && count <= 1024u * 1024u) {
#endif
        memset(&body, 0, sizeof(body));
        request.body_gri_limit = encoder->has_gri_arg_limit;
#if defined(HAVE_METAL)
        status = sixel_palette_metal_resident(&request, metal_input,
#else
        status = sixel_palette_vulkan_resident(&request,
#endif
            sixel_frame_get_pixels(context->frame), NULL, NULL, NULL, &body);
        if (status == SIXEL_OK) {
            context->resident_body.serialized = body.bytes;
            context->resident_body.serialized_size = body.size;
            context->resident_body.header.width = width;
            context->resident_body.header.height = height;
            context->resident_body.header.use_raster_attributes = 1;
            context->deferred.ready = &context->resident_body;
            colors = request.colors;
            sixel_trace_topic_message("palette_contract",
                "LSXBODYRESIDENT1|backend=%s|bytes=%d", backend, body.size);
            if (sixel_encoder_is_cancel_requested(encoder)) {
                status = SIXEL_INTERRUPTED;
                goto end;
            }
            goto publish;
        }
        if (status != SIXEL_FALSE) {
            sixel_helper_set_additional_message(
                "GPU resident encoder failed to produce SIXEL bytes.");
            goto end;
        }
#if defined(HAVE_METAL)
        (void)sixel_encoding_planner_select_metal_palette(context->planner,
            encoder, context->frame, count, context->multiframe,
            context->delay, 0, &metal_input);
#endif
    }

    pixels = sixel_allocator_malloc(encoder->allocator, count);
    palette = sixel_allocator_malloc(encoder->allocator, 3u*256u);
    status = SIXEL_BAD_ALLOCATION;
    if (pixels == NULL || palette == NULL)
        goto end;
#if defined(HAVE_METAL)
    status = sixel_palette_metal_resident(&request, metal_input,
#else
    status = sixel_palette_vulkan_resident(&request,
#endif
        sixel_frame_get_pixels(context->frame), pixels, palette, &colors, NULL);
    if (status != SIXEL_OK) {
        if (status != SIXEL_FALSE)
            sixel_helper_set_additional_message(
                "GPU resident palette failed to produce an indexed frame.");
        goto end;
    }
    if (sixel_encoder_is_cancel_requested(encoder)) {
        status = SIXEL_INTERRUPTED;
        goto end;
    }
    status = sixel_frame_create_interface_from_factory(encoder->allocator,
                                                       &indexed_if);
    if (status != SIXEL_OK)
        goto end;
    indexed = (sixel_frame_t *)indexed_if;
    status = sixel_dither_new(&dither, (int)colors, encoder->allocator);
    if (status != SIXEL_OK)
        goto end;
    sixel_dither_set_palette(dither, palette);
    sixel_dither_set_pixelformat(dither, SIXEL_PIXELFORMAT_PAL8);
    dither->resident_indexed = 1;
#if defined(HAVE_METAL)
    /* Resident lookup builds any tables and writes every opaque index
     * against the same final count that the command publishes. */
    dither->resident_gpu_colors = colors;
#endif
    dither->gpu_policy = encoder->gpu_policy;
    dither->palette_snap_exact = request.snap && request.snap_rate >= 1.0;
    sixel_dither_set_diffusion_type(dither, SIXEL_DIFFUSE_NONE);
    storage.pixels = pixels;
    storage.palette = palette;
    storage.width = width;
    storage.height = height;
    storage.pixelformat = SIXEL_PIXELFORMAT_PAL8;
    storage.colorspace = SIXEL_COLORSPACE_SRGB;
    storage.ncolors = (int)colors;
    storage.kind = SIXEL_FRAME_PIXELS_U8;
    status = indexed_if->vtbl->init_pixels(indexed_if, &storage);
    if (status != SIXEL_OK)
        goto end;
    pixels = palette = NULL;
    timeline.handoff_shareable = 0;
    status = indexed_if->vtbl->set_timeline(indexed_if, &timeline);
    if (status != SIXEL_OK)
        goto end;
    context->frame = indexed;
    context->dither = dither;
    context->current_pixelformat = SIXEL_PIXELFORMAT_PAL8;
    indexed = NULL;
    dither = NULL;
publish:
    context->palette = state;
    context->resident_indexed = 1;
    if (request.ward_colors)
        sixel_trace_topic_message("palette_contract",
            "LSXWARDRESIDENT1|backend=%s|provisional=%u|target=%u|lloyd=%u",
            backend, request.ward_colors, request.colors, request.ward_iterations);
    if (heckbert)
        sixel_trace_topic_message("palette_contract",
            "LSXHBRESIDENT1|backend=%s|colors=%u|snap=%u|cover=%u|soft=%u"
            "|sample_backend=%s|histogram_backend=%s",
            backend, colors, request.snap, request.cover, request.soft,
            backend, backend);
    else
        sixel_trace_topic_message("kmeans_backend",
            "LSXKMRESIDENT1|backend=%s|colors=%u|snap=%u|cover=%u|soft=%u",
            backend, colors, request.snap, request.cover, request.soft);
end:
#if defined(HAVE_METAL)
    if (status == SIXEL_FALSE)
        sixel_encoding_planner_record_metal_palette(context->planner,
            SIXEL_PLANNER_PALETTE_STAGED);
#endif
    sixel_allocator_free(encoder->allocator, pixels);
    sixel_allocator_free(encoder->allocator, palette);
    sixel_frame_unref(indexed);
    sixel_dither_unref(dither);
    return status;
}
#endif

#if defined(HAVE_METAL)
static int sixel_encoder_metal_float_pixels(sixel_encoder_t const *);
static int sixel_encoder_metal_byte_pixels(sixel_encoder_t const *);
static SIXELSTATUS sixel_encoder_fhedt_metal_configuration(
    sixel_encoder_t const *, sixel_lookup_policy_configuration_t *);
#endif

static SIXELSTATUS
sixel_encode_dag_node_palette_launch(sixel_encode_dag_context_t *context)
{
    SIXELSTATUS status;
    SIXELSTATUS sampling_status;
    sixel_palette_sampling_policy_t sampling_policy;
    sixel_palette_sampling_source_t sampling_source;
#if defined(HAVE_METAL)
    sixel_lookup_policy_configuration_t feedback_settings;
    size_t workspace_bound;
    int weighted;
#endif

    if (context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

#if defined(HAVE_METAL)
    /* The byte cost keeps its residuals on the GPU stack. */
    weighted = sixel_encoder_byte_weight_active(context->encoder,
        context->encoder->method_for_diffuse);
    if (!context->fs_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_FS &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        context->fs_residual_lease = sixel_fs_rgbf32_prepare_residuals(
            sixel_frame_get_width(context->frame),
            sixel_frame_get_height(context->frame));
    }
    if (!context->fs_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_FS &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->fs_byte_residual_lease = sixel_fs_metal_8bit_prepare_residuals(
            sixel_frame_get_width(context->frame),
            sixel_frame_get_height(context->frame));
    }
    if (!context->atkinson_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->atkinson_residual_lease =
            sixel_atkinson_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    /* Overlap first-use Atkinson carry residency with palette construction. */
    if (!context->atkinson_byte_residual_lease &&
            !weighted &&
            (context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT ||
             (context->encoder->sixdelta_enabled &&
              context->encoder->lut_policy == SIXEL_LUT_POLICY_5BIT)) &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->atkinson_byte_residual_lease =
            sixel_atkinson_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->jajuni_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->jajuni_residual_lease =
            sixel_jajuni_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    if (!context->jajuni_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->jajuni_byte_residual_lease =
            sixel_jajuni_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->stucki_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_STUCKI &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->stucki_residual_lease =
            sixel_stucki_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    if (!context->stucki_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_STUCKI &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->stucki_byte_residual_lease =
            sixel_stucki_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->burkes_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_BURKES &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->burkes_residual_lease =
            sixel_burkes_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    if (!context->sierra1_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1 &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->sierra1_residual_lease =
            sixel_sierra1_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    if (!context->sierra2_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2 &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->sierra2_residual_lease =
            sixel_sierra2_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    if (!context->sierra3_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3 &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (sixel_encoder_fhedt_metal_configuration(context->encoder,
                &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->sierra3_residual_lease =
            sixel_sierra3_rgbf32_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame), workspace_bound);
    }
    if (!context->burkes_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_BURKES &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->burkes_byte_residual_lease =
            sixel_burkes_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->sierra1_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1 &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->sierra1_byte_residual_lease =
            sixel_sierra1_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->sierra2_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2 &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->sierra2_byte_residual_lease =
            sixel_sierra2_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->sierra3_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3 &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->sierra3_byte_residual_lease =
            sixel_sierra3_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->lso2_byte_residual_lease &&
            !weighted &&
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_LSO2 &&
            sixel_encoder_metal_byte_pixels(context->encoder)) {
        context->lso2_byte_residual_lease =
            sixel_lso2_metal_8bit_prepare_residuals(
                sixel_frame_get_width(context->frame),
                sixel_frame_get_height(context->frame));
    }
    if (!context->lso2_residual_lease &&
            context->encoder->method_for_diffuse == SIXEL_DIFFUSE_LSO2 &&
            sixel_encoder_metal_float_pixels(context->encoder)) {
        workspace_bound = 0u;
        if (context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
                sixel_encoder_fhedt_metal_configuration(context->encoder,
                    &feedback_settings) == SIXEL_OK) {
            workspace_bound =
                sixel_lookup_fhedt_metal_float32_feedback_workspace_bound(
                    feedback_settings.fhedt_resolution,
                    feedback_settings.fhedt_refine,
                    context->encoder->reqcolors);
        }
        context->lso2_residual_lease = sixel_lso2_rgbf32_prepare_residuals(
            sixel_frame_get_width(context->frame),
            sixel_frame_get_height(context->frame),
            context->encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT,
            workspace_bound);
    }
#endif
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    status = sixel_encoder_palette_resident_float32(context);
    if (status != SIXEL_FALSE)
        return status;
#endif
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    status = sixel_encoder_gpu_resident(context);
    if (status != SIXEL_FALSE)
        return status;
#endif
    if (context->palette.sampling.phase == SIXEL_PALETTE_POLICY_BYPASSED) {
        return SIXEL_OK;
    }
    if (context->palette.sampling.phase != SIXEL_PALETTE_POLICY_RESOLVED ||
        (context->palette.sampling.effective ==
             SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID &&
         context->palette.sampling_source !=
             SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME) ||
        (context->palette.sampling.effective ==
             SIXEL_PALETTE_SAMPLING_FULL_FRAME &&
         context->palette.sampling_source !=
             SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME)) {
        return SIXEL_LOGIC_ERROR;
    }
    sampling_policy = (sixel_palette_sampling_policy_t)
        context->palette.sampling.effective;
    sampling_source = context->palette.sampling_source;
    if (sampling_policy == SIXEL_PALETTE_SAMPLING_FULL_FRAME) {
        return SIXEL_OK;
    }

    if (context->latest) {
        return sixel_encoder_latest_launch(context);
    }
    if (context->palette_ready == 0) {
        /*
         * Adaptive sampling keeps its loaded-frame source even when
         * no palette worker is available.  Run the sample filter before the
         * pre-plan mutates the frame; only execution overlaps are optional.
         */
        status = sixel_encoder_sample_frame(context->encoder,
                                            context->frame,
                                            context->encoder->allocator,
                                            sampling_policy,
                                            sampling_source,
                                            &context->samples,
                                            context->palette_source);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        return sixel_palette_policy_mark_executed(
            &context->palette.sampling);
    }

    status = sixel_encoder_palette_job_init(&context->palette_job,
                                            context->encoder->allocator);
    if (SIXEL_SUCCEEDED(status)) {
        context->palette_job_initialized = 1;
        context->palette_job.measure_completion = context->auto_eligible ||
            context->independent;
        context->palette_job.threads = context->planner != NULL
            ? context->planner->palette_threads : 1;
        status = sixel_encoder_palette_job_launch(&context->palette_job,
                                                  context->frame,
                                                  context->encoder,
                                                  &context->palette,
                                                  sampling_policy,
                                                  sampling_source,
                                                  context->palette_source);
        if (SIXEL_SUCCEEDED(status)) {
            context->palette_job_started = 1;
        } else {
            context->palette_job_failure_stage =
                context->palette_job.failure_stage;
            context->palette_job_failure_status = status;
        }
        if (SIXEL_SUCCEEDED(status) ||
                context->palette_job.failure_stage ==
                    SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE) {
            sampling_status = sixel_palette_policy_mark_executed(
                &context->palette.sampling);
            if (SIXEL_FAILED(sampling_status)) {
                return sampling_status;
            }
        }
    } else {
        context->palette_job_failure_stage =
            SIXEL_PALETTE_JOB_FAILURE_INIT;
        context->palette_job_failure_status = status;
    }

    /*
     * The palette worker is an opportunistic overlap optimization.  Failure
     * to prepare or launch it must leave the pre-plan available so collect
     * can perform the documented synchronous fallback.
     */
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encode_dag_node_preplan(sixel_encode_dag_context_t *context)
{
    SIXELSTATUS status;
    sixel_thread_budget_scope_t budget;
    sixel_filter_gamut_config_t gamut_config;
    sixel_target_color_axes_t target_axes;
    int height;
    int index;
    int scoped;
    sixel_planner_node_kind_t kind;
#if defined(HAVE_VULKAN)
    sixel_frame_t *preplan_input;
#endif

    if (context != NULL && context->resident_indexed)
        return SIXEL_OK;

    status = SIXEL_OK;
    height = 0;
    index = 0;
    kind = SIXEL_PLANNER_NODE_LOAD;

    if (context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
#if defined(HAVE_VULKAN)
    preplan_input = context->frame;
#endif

    context->clip_config.clip_x = context->encoder->clipx;
    context->clip_config.clip_y = context->encoder->clipy;
    context->clip_config.clip_width = context->encoder->clipwidth;
    context->clip_config.clip_height = context->encoder->clipheight;

    context->resize_config.pixel_width = context->encoder->pixelwidth;
    context->resize_config.pixel_height = context->encoder->pixelheight;
    context->resize_config.percent_width = context->encoder->percentwidth;
    context->resize_config.percent_height = context->encoder->percentheight;
    context->resize_config.method_for_resampling =
        context->encoder->method_for_resampling;
    context->colors_config.gpu_policy = context->encoder->gpu_policy;
    context->colors_config.allow_large_srgb_frame =
        context->encoder->quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS &&
        context->encoder->palette_binning_override &&
        context->encoder->palette_binning_policy ==
            SIXEL_PALETTE_BINNING_SOFT &&
        (!sixel_encoder_frame_has_transparent_mask(context->frame) ||
         sixel_encoder_shared_masked_kmeans(context->encoder));

    height = sixel_frame_get_height(context->frame);
    if (height < 0) {
        height = 0;
    }

    if (context->planner != NULL) {
        /*
         * Phase 3-D: drive the pre-processing chain from DAG node order
         * instead of duplicating clip/colorspace/resize branch logic.
         */
        for (index = 0; index < context->planner->dag_node_count; ++index) {
            kind = context->planner->dag_nodes[index].kind;
            switch (kind) {
            case SIXEL_PLANNER_NODE_CLIP:
                status = sixel_encoder_filter_plan_append(
                    &context->pre_plan,
                    SIXEL_FILTER_KIND_CLIP,
                    &context->clip_config,
                    &context->frame,
                    context->current_pixelformat,
                    context->current_colorspace,
                    context->current_pixelformat,
                    context->current_colorspace,
                    height);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                break;
            case SIXEL_PLANNER_NODE_COLORSPACE_PRE:
                context->colors_config.target_layout =
                    SIXEL_WORKFORMAT_IS_FLOAT32(
                        context->planner->scale_input_pixelformat)
                    ? SIXEL_PIXELFORMAT_RGBFLOAT32
                    : context->planner->scale_input_pixelformat;
                context->colors_config.target_colorspace =
                    sixel_pixelformat_get_colorspace(
                        context->planner->scale_input_pixelformat);
                status = sixel_encoder_filter_plan_append(
                    &context->pre_plan,
                    SIXEL_FILTER_KIND_COLORS,
                    &context->colors_config,
                    &context->frame,
                    context->current_pixelformat,
                    context->current_colorspace,
                    context->planner->scale_input_pixelformat,
                    sixel_pixelformat_get_colorspace(
                        context->planner->scale_input_pixelformat),
                    height);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                if (context->planner->resize_precision_mode !=
                        SIXEL_RUNTIME_RESIZE_PRECISION_PRESERVE
                    && SIXEL_WORKFORMAT_IS_FLOAT32(
                           context->planner->scale_input_pixelformat)) {
                    context->pre_plan.nodes[
                        context->pre_plan.count - 1]
                            .linear_resize_allocation = 1;
                }
                context->current_pixelformat =
                    context->planner->scale_input_pixelformat;
                context->current_colorspace =
                    sixel_pixelformat_get_colorspace(
                        context->planner->scale_input_pixelformat);
                break;
            case SIXEL_PLANNER_NODE_SCALE:
                status = sixel_encoder_filter_plan_append(
                    &context->pre_plan,
                    SIXEL_FILTER_KIND_RESIZE,
                    &context->resize_config,
                    &context->frame,
                    context->current_pixelformat,
                    context->current_colorspace,
                    context->planner->scale_pixelformat,
                    context->current_colorspace,
                    height);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                if (context->planner->resize_precision_mode !=
                        SIXEL_RUNTIME_RESIZE_PRECISION_PRESERVE
                    && SIXEL_WORKFORMAT_IS_FLOAT32(
                           context->planner->scale_input_pixelformat)) {
                    context->pre_plan.nodes[
                        context->pre_plan.count - 1]
                            .linear_resize_allocation = 1;
                }
                context->current_pixelformat =
                    context->planner->scale_pixelformat;
                break;
            case SIXEL_PLANNER_NODE_COLORSPACE_POST:
                if (context->frame != NULL &&
                    sixel_encoder_frame_preserves_alpha_key(context->frame) &&
                    sixel_encoder_pixelformat_has_alpha(
                        context->current_pixelformat)) {
                    /*
                     * Keep alpha-bearing pixels untouched for the opt-in
                     * tRNS keycolor path. Converting to planner working
                     * formats here would drop alpha before palette build.
                     */
                    break;
                }
                context->colors_config.target_layout =
                    SIXEL_WORKFORMAT_IS_FLOAT32(
                        context->planner->working_pixelformat)
                    ? SIXEL_PIXELFORMAT_RGBFLOAT32
                    : context->planner->working_pixelformat;
                context->colors_config.target_colorspace =
                    context->planner->working_colorspace_effective;
                status = sixel_encoder_filter_plan_append(
                    &context->pre_plan,
                    SIXEL_FILTER_KIND_COLORS,
                    &context->colors_config,
                    &context->frame,
                    context->current_pixelformat,
                    context->current_colorspace,
                    context->planner->working_pixelformat,
                    context->planner->working_colorspace_effective,
                    height);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                context->current_pixelformat =
                    context->planner->working_pixelformat;
                context->current_colorspace =
                    context->planner->working_colorspace_effective;
                break;
            default:
                break;
            }
        }
    } else {
        /* Keep legacy serial pre-plan when planner is unavailable. */
        if (context->encoder->clipfirst != 0 && context->clip_active != 0) {
            status = sixel_encoder_filter_plan_append(
                &context->pre_plan,
                SIXEL_FILTER_KIND_CLIP,
                &context->clip_config,
                &context->frame,
                context->current_pixelformat,
                context->current_colorspace,
                context->current_pixelformat,
                context->current_colorspace,
                height);
            if (SIXEL_FAILED(status)) {
                return status;
            }
        }

        if (context->encoder->clipfirst == 0 && context->clip_active != 0) {
            status = sixel_encoder_filter_plan_append(
                &context->pre_plan,
                SIXEL_FILTER_KIND_CLIP,
                &context->clip_config,
                &context->frame,
                context->current_pixelformat,
                context->current_colorspace,
                context->current_pixelformat,
                context->current_colorspace,
                height);
            if (SIXEL_FAILED(status)) {
                return status;
            }
        }
    }

    /* Gamut stays after every geometry/working-space filter and before
     * palette collection or application. It is also independently runnable.
     * A gamut aim keeps the lookup source unmapped and applies the mapper
     * to the diffusion aim instead. */
    sixel_encoder_target_color_axes(context->encoder, &target_axes);
    if (context->encoder->gamut_mapper != NULL &&
            target_axes.aim == SIXEL_TARGET_COLOR_AIM_SOURCE) {
        gamut_config.mapper = context->encoder->gamut_mapper;
        status = sixel_encoder_filter_plan_append(&context->pre_plan,
            SIXEL_FILTER_KIND_GAMUT, &gamut_config, &context->frame,
            context->current_pixelformat, context->current_colorspace,
            context->current_pixelformat, context->current_colorspace, height);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }
    scoped = context->palette_job_started != 0 ||
        context->encoder->gamut_mapper != NULL;
    if (scoped) {
        sixel_thread_budget_enter(&budget, context->planner != NULL
            ? context->planner->main_threads : sixel_threads_resolve());
    }
    if (context->palette_job_started != 0 && context->planner != NULL) {
        sixel_thread_budget_set_reclaim(&budget,
            context->planner->main_threads + context->planner->palette_threads,
            sixel_encoder_palette_job_reclaim, &context->palette_job);
    }
    status = sixel_encoder_filter_plan_run(&context->pre_plan,
                                           context->encoder->allocator,
                                           context->encoder->logger);
    if (scoped) {
        sixel_thread_budget_leave(&budget);
    }
#if defined(HAVE_VULKAN)
    if (context->encoder->method_for_diffuse == SIXEL_DIFFUSE_LSO2) {
        sixel_filter_sample_vulkan_finish_preplan(preplan_input,
            SIXEL_SUCCEEDED(status) && context->pre_plan.count == 0 &&
            context->frame == preplan_input);
    }
#endif
    if (SIXEL_FAILED(status)) {
        return status;
    }

    context->current_pixelformat =
        sixel_frame_format(context->frame);
    context->current_colorspace = sixel_frame_get_colorspace(context->frame);

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encode_dag_node_palette_bind(sixel_encode_dag_context_t *context);

static SIXELSTATUS
sixel_encode_dag_node_palette_collect(sixel_encode_dag_context_t *context)
{
    SIXELSTATUS status;
    double started;
    SIXELSTATUS fallback_cause;
    sixel_palette_job_failure_stage_t fallback_stage;
    sixel_palette_sampling_policy_t sampling_policy;
    sixel_palette_sampling_source_t sampling_source;

    if (context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (context != NULL && context->resident_indexed)
        return SIXEL_OK;

    status = SIXEL_OK;
    if (context->auto_eligible) {
        context->preprocess_done = sixel_timer_monotonic();
    }
    fallback_cause = context->palette_job_failure_status;
    fallback_stage = context->palette_job_failure_stage;
    sampling_policy = SIXEL_PALETTE_SAMPLING_FULL_FRAME;
    sampling_source = SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME;
    if (context->palette.sampling.phase == SIXEL_PALETTE_POLICY_RESOLVED ||
            context->palette.sampling.phase ==
                SIXEL_PALETTE_POLICY_EXECUTED) {
        sampling_policy = (sixel_palette_sampling_policy_t)
            context->palette.sampling.effective;
        sampling_source = context->palette.sampling_source;
    }

    if (context->palette_job_started != 0) {
        status = sixel_encoder_palette_job_wait(&context->palette_job,
                                                &context->async_dither);
        context->palette_job_started = 0;
        if (SIXEL_SUCCEEDED(status) && context->async_dither != NULL) {
            context->dither = context->async_dither;
            /* Readiness alone also covers synchronous thread fallback. */
            sixel_trace_topic_message("palette_contract",
                                      "LSXPJOB1|result=worker-palette");
        } else {
            context->async_dither = NULL;
            /* Cleanup also joins jobs after a pre-plan failure. Restore only
             * here, where the worker failure is the result being collected. */
            sixel_status_restore_message(&context->palette_job.message);
            fallback_stage = context->palette_job.failure_stage;
            fallback_cause = status;
        }
    }

    if (context->dither == NULL &&
            fallback_stage == SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE &&
            context->palette_job_initialized != 0 &&
            context->palette_job.samples.frame != NULL) {
        status = sixel_encoder_palette_job_build(&context->palette_job,
                                                 &context->async_dither);
        sixel_encoder_trace_palette_fallback(
            fallback_stage,
            "same-sample-sync",
            fallback_cause,
            status);
        if (SIXEL_SUCCEEDED(status) && context->async_dither != NULL) {
            context->dither = context->async_dither;
        } else {
            fallback_stage = context->palette_job.failure_stage;
            fallback_cause = status;
        }
    }

    /* A completed palette cannot repair lookup configuration/allocation
     * failures. Preserve the worker diagnostic before disposing its state. */
    if (fallback_stage == SIXEL_PALETTE_JOB_FAILURE_LOOKUP) {
        sixel_encoder_trace_palette_fallback(fallback_stage, "propagate",
                                             fallback_cause, fallback_cause);
        return fallback_cause;
    }

    if (context->dither == NULL) {
        if (fallback_stage != SIXEL_PALETTE_JOB_FAILURE_NONE) {
            if (context->palette.sampling.origin !=
                    SIXEL_PALETTE_POLICY_ORIGIN_AUTO) {
                status = fallback_cause;
                if (SIXEL_SUCCEEDED(status)) {
                    status = SIXEL_RUNTIME_ERROR;
                }
                sixel_encoder_trace_palette_fallback(
                    fallback_stage,
                    "propagate-explicit",
                    fallback_cause,
                    status);
                if (context->palette_job_initialized != 0) {
                    sixel_encoder_palette_job_dispose(
                        &context->palette_job);
                    context->palette_job_initialized = 0;
                }
                return status;
            }
            status = sixel_palette_sampling_resolve_fallback(
                &context->palette);
            if (SIXEL_FAILED(status)) {
                return status;
            }
            /*
             * A builder can fail after committing quantizer/binning state
             * (for example while finalizing palette output). The new sample
             * population starts a fresh attempt: retain requests/origins,
             * discard executed phases and samples from the failed attempt.
             */
            sixel_sample_stream_dispose(&context->samples);
            sixel_palette_policy_resolution_init(
                &context->palette.quantizer,
                context->palette.quantizer.requested,
                context->palette.quantizer.origin);
            context->palette.quantizer_retry_count = 0u;
            sixel_palette_binning_state_init(
                &context->palette.binning,
                (sixel_palette_binning_policy_t)
                    context->palette.binning.policy.requested,
                context->palette.binning.policy.origin);
            sampling_policy = SIXEL_PALETTE_SAMPLING_FULL_FRAME;
            sampling_source =
                SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME;
        }
        if (context->samples.frame == NULL) {
            status = sixel_encoder_sample_frame(
                context->encoder,
                context->frame,
                context->encoder->allocator,
                sampling_policy,
                sampling_source,
                &context->samples, context->palette_source);
        } else if (context->samples.policy != sampling_policy ||
                   context->samples.source != sampling_source) {
            return SIXEL_LOGIC_ERROR;
        } else {
            status = SIXEL_OK;
        }
        if (SIXEL_SUCCEEDED(status)) {
            started = context->independent ? sixel_timer_monotonic() : 0;
            status = sixel_encoder_apply_palette_filter(
                context->encoder,
                &context->samples,
                &context->palette,
                1,
                &context->dither,
                NULL, context->clip_active || (context->planner != NULL &&
                    context->planner->scale_active) ? NULL : context->frame);
            if (started > 0) context->own_palette_seconds +=
                sixel_timer_monotonic() - started;
        }
        if (fallback_stage != SIXEL_PALETTE_JOB_FAILURE_NONE) {
            sixel_encoder_trace_palette_fallback(
                fallback_stage,
                "full-frame-sync",
                fallback_cause,
                status);
        }
        if (status != SIXEL_OK) {
            context->dither = NULL;
        } else if (context->palette.sampling.phase ==
                SIXEL_PALETTE_POLICY_RESOLVED) {
            status = sixel_palette_policy_mark_executed(
                &context->palette.sampling);
        }
    }
    if (context->auto_eligible) {
        context->palette_done = context->async_dither != NULL &&
                context->palette_job.completed_at > 0.0
            ? context->palette_job.completed_at : sixel_timer_monotonic();
    }
    if (context->async_dither != NULL) {
        context->palette.quantizer = context->palette_job.state.quantizer;
        context->palette.binning = context->palette_job.state.binning;
        context->palette.quantizer_retry_count =
            context->palette_job.state.quantizer_retry_count;
        if (context->async_dither->use_rgb101_palette &&
                context->encoder->palette_output != NULL) {
            status = sixel_encoder_capture_palette(context->encoder,
                context->async_dither, context->encoder->working->space);
        }
    }
    if (context->palette_job_initialized != 0) {
        context->own_palette_seconds += context->palette_job.build_seconds;
        sixel_encoder_palette_job_dispose(&context->palette_job);
        context->palette_job_initialized = 0;
    }
    if (status != SIXEL_OK) {
        return status;
    }

    return sixel_encode_dag_node_palette_bind(context);
}

/* Palette-dependent application setup starts only after latest selection. */
static SIXELSTATUS
sixel_encode_dag_node_palette_bind(sixel_encode_dag_context_t *context)
{
    SIXELSTATUS status;
    int consumer_pixelformat;
    int histogram_colors;
    int method_for_diffuse;
    int skip_palette_diffusion;

    skip_palette_diffusion = 0;
    /* Sampling may retain a byte or indexed source while preprocessing
     * promotes the working frame. Lookup consumes that final frame, not
     * the sample storage used to construct the palette. FHEDT was already
     * prepared for the planned consumer format by the palette filter. */
    consumer_pixelformat =
        SIXEL_WORKFORMAT_IS_FLOAT32(context->current_pixelformat)
        ? sixel_pixelformat_for_colorspace(context->current_colorspace, 1)
        : context->current_pixelformat;
    sixel_dither_set_pixelformat(context->dither, consumer_pixelformat);
    /* ICC coordinates exist only on the application palette. Building an
     * exact search tree from the staging palette would bind the wrong axes. */
    if (context->encoder->working_icc == NULL &&
            context->dither->lut_policy != SIXEL_LUT_POLICY_FHEDT) {
        status = sixel_encoder_apply_lut_filter(context->dither,
            consumer_pixelformat, context->encoder->logger,
            context->dither->lookup_policy);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }

    if (context->encoder->fdrcs) {
        status = sixel_encoder_ensure_cell_size(context->encoder);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        if (context->encoder->fuse_macro
            || context->encoder->macro_number >= 0) {
            sixel_helper_set_additional_message(
                "drcs option cannot be used together with macro output.");
            return SIXEL_BAD_ARGUMENT;
        }
    }

    if (context->encoder->verbose) {
        if ((sixel_frame_format(context->frame)
            & SIXEL_FORMATTYPE_PALETTE)) {
            sixel_debug_print_palette(context->dither);
        }
    }

    histogram_colors =
        sixel_dither_get_num_of_histogram_colors(context->dither);
    method_for_diffuse = sixel_encoder_effective_diffuse(context->encoder);
    if (context->encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR) {
        /*
         * High-color output does not quantize pixels through a palette.
         * Treat palette-space diffusion requests as no-ops here.
         */
        skip_palette_diffusion = 1;
    } else if (context->encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
               (!context->latest || context->palette_sequence ==
                    context->sequence) &&
               context->palette_source == NULL &&
               context->encoder->reserved_palette_count == 0u &&
               histogram_colors >= 0 &&
               histogram_colors <= context->encoder->reqcolors) {
        /*
         * Keep the exact-palette fast path local to this frame.  Unknown
         * histogram counts (-1) occur for externally supplied palettes.  A
         * mapfile image can also report its own palette histogram here, which
         * is not the source image's color count, so fixed-palette paths still
         * need the requested diffusion policy.
         * Updating encoder->method_for_diffuse here races with planner reads
         * when palette jobs run on worker threads.
         */
        skip_palette_diffusion = 1;
    }
    if (skip_palette_diffusion != 0) {
        method_for_diffuse = SIXEL_DIFFUSE_NONE;
    }
    sixel_dither_set_diffusion_type(context->dither, method_for_diffuse);
    /* AUTO has now resolved against the selected palette. Decide the
     * backend from the effective method without changing the request. */
    context->dither->diffuse_on_gpu =
        (context->encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         !sixel_dither_is_terminal_mono(context->dither)) &&
        context->dither->pixelformat == SIXEL_PIXELFORMAT_RGB888 &&
        context->current_colorspace == SIXEL_COLORSPACE_SRGB &&
        sixel_encoder_gpu_diffusion_eligible(context->encoder,
            context->dither->method_for_diffuse) &&
        sixel_encoder_dither_lookup_on_gpu(context->encoder,
            context->dither);
    context->dither->clamp_policy = context->encoder->clamp_policy;
    context->dither->clamp_threshold = context->encoder->clamp_threshold;
    context->dither->diffusion_deadzone =
        context->encoder->diffusion_deadzone;
    context->dither->diffusion_deadzone_override =
        context->encoder->diffusion_deadzone_override;
    context->dither->diffusion_perturb =
        context->encoder->diffusion_perturb;
    context->dither->diffusion_perturb_override =
        context->encoder->diffusion_perturb_override;
    context->dither->diffusion_perturb_seed =
        context->encoder->diffusion_perturb_seed;
    context->dither->diffusion_perturb_seed_override =
        context->encoder->diffusion_perturb_seed_override;
    context->dither->dither_parallel_band_overwrap_override =
        context->encoder->dither_parallel_band_overwrap_override;
    context->dither->dither_parallel_band_overwrap =
        context->encoder->dither_parallel_band_overwrap;
    context->dither->dither_parallel_band_width_override =
        context->encoder->dither_parallel_band_width_override;
    context->dither->dither_parallel_band_width =
        context->encoder->dither_parallel_band_width;
    context->dither->a_dither_strength_override =
        context->encoder->a_dither_strength_override;
    context->dither->a_dither_strength =
        context->encoder->a_dither_strength;
    context->dither->x_dither_strength_override =
        context->encoder->x_dither_strength_override;
    context->dither->x_dither_strength =
        context->encoder->x_dither_strength;
    context->dither->bluenoise_strength_override =
        context->encoder->bluenoise_strength_override;
    context->dither->bluenoise_strength = context->encoder->bluenoise_strength;
    context->dither->lso2_gain = context->encoder->lso2_gain;
    context->dither->bluenoise_gradient_factor_override =
        context->encoder->bluenoise_gradient_factor_override;
    context->dither->bluenoise_gradient_factor =
        context->encoder->bluenoise_gradient_factor;
    context->dither->bluenoise_phase_override =
        context->encoder->bluenoise_phase_override;
    context->dither->bluenoise_phase_x = context->encoder->bluenoise_phase_x;
    context->dither->bluenoise_phase_y = context->encoder->bluenoise_phase_y;
    context->dither->bluenoise_seed_override =
        context->encoder->bluenoise_seed_override;
    context->dither->bluenoise_seed = context->encoder->bluenoise_seed;
    context->dither->bluenoise_channel_override =
        context->encoder->bluenoise_channel_override;
    context->dither->bluenoise_channel_rgb =
        context->encoder->bluenoise_channel_rgb;
    context->dither->bluenoise_size_override =
        context->encoder->bluenoise_size_override;
    context->dither->bluenoise_size = context->encoder->bluenoise_size;
    sixel_encoder_copy_lookup_options(context->encoder, context->dither);
    context->dither->gpu_policy = sixel_encoder_gpu_apply_policy(
        context->encoder, context->dither->use_rgb101_palette);
    context->dither->gpu_palette_threshold =
        context->encoder->gpu_palette_threshold;
    sixel_dither_set_diffusion_scan(context->dither,
                                    context->encoder->method_for_scan);

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encode_dag_node_dither_plan(sixel_encode_dag_context_t *context)
{
    SIXELSTATUS status;
    int height;
    int index;
    int appended_dither;
    sixel_planner_node_kind_t kind;

    status = SIXEL_OK;
    if (context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (context != NULL && context->resident_indexed)
        return SIXEL_OK;

    index = 0;
    appended_dither = 0;
    kind = SIXEL_PLANNER_NODE_DITHER;
    context->dither_config.dither = context->dither;
    context->gradient_config.dither = context->dither;
    height = sixel_frame_get_height(context->frame);
    if (height < 0) {
        height = 0;
    }

    if (context->planner != NULL) {
        for (index = 0; index < context->planner->dag_node_count; ++index) {
            kind = context->planner->dag_nodes[index].kind;
            switch (kind) {
            case SIXEL_PLANNER_NODE_GRADIENT_MAP:
                status = sixel_encoder_filter_plan_append(
                    &context->post_plan,
                    SIXEL_FILTER_KIND_GRADIENT,
                    &context->gradient_config,
                    &context->frame,
                    context->current_pixelformat,
                    context->current_colorspace,
                    context->current_pixelformat,
                    context->current_colorspace,
                    height);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                break;
            case SIXEL_PLANNER_NODE_DITHER:
                status = sixel_encoder_filter_plan_append(
                    &context->post_plan,
                    SIXEL_FILTER_KIND_DITHER,
                    &context->dither_config,
                    &context->frame,
                    context->current_pixelformat,
                    context->current_colorspace,
                    context->current_pixelformat,
                    context->current_colorspace,
                    height);
                if (SIXEL_FAILED(status)) {
                    return status;
                }
                appended_dither = 1;
                break;
            default:
                break;
            }
        }
    }

    if (appended_dither == 0) {
        status = sixel_encoder_filter_plan_append(
            &context->post_plan,
            SIXEL_FILTER_KIND_DITHER,
            &context->dither_config,
            &context->frame,
            context->current_pixelformat,
            context->current_colorspace,
            context->current_pixelformat,
            context->current_colorspace,
            height);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }

    status = sixel_encoder_filter_plan_run(&context->post_plan,
                                           context->encoder->allocator,
                                           context->encoder->logger);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    return sixel_encoder_prepare_residual(context->encoder,
        context->frame, context->dither);
}

static SIXELSTATUS
sixel_encode_dag_node_output(sixel_encode_dag_context_t *context)
{
    SIXELSTATUS status;
    int height;
    int nwrite;
    int outfd_is_tty;
    int should_hide_cursor;
    int hide_cursor_enabled;

    if (context == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = SIXEL_OK;
    height = 0;
    outfd_is_tty = 0;
    should_hide_cursor = 0;
    hide_cursor_enabled = 0;

    if (context->output) {
        context->fn_write = sixel_encoder_core_write_callback;
        context->write_callback = sixel_encoder_core_write_callback;
        context->write_priv = context->output;
    } else {
        if (context->encoder->fuse_macro
            || context->encoder->macro_number >= 0) {
            context->fn_write = sixel_hex_write_callback;
        } else {
            context->fn_write = sixel_write_callback;
        }
        context->write_callback = context->fn_write;
        context->write_priv = &context->encoder->outfd;
        status = sixel_encoder_core_create_output_from_factory(
            &context->output,
            context->write_callback,
            context->write_priv,
            context->encoder->allocator);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        context->write_callback = sixel_encoder_core_write_callback;
        context->write_priv = context->output;
    }

    if (context->encoder->fdrcs) {
        sixel_output_set_skip_dcs_envelope(context->output, 1);
        sixel_output_set_skip_header(context->output, 1);
    }

    sixel_output_set_8bit_availability(context->output,
                                       context->encoder->f8bit);
    sixel_output_set_gri_arg_limit(context->output,
                                   context->encoder->has_gri_arg_limit);
    sixel_output_set_palette_type(context->output,
                                  context->encoder->palette_type);
    sixel_output_set_penetrate_multiplexer(
        context->output, context->encoder->penetrate_multiplexer);
    sixel_output_set_encode_policy(context->output,
                                   context->encoder->encode_policy);
    sixel_output_set_ormode(context->output, context->encoder->ormode);
    status = sixel_encoder_set_output_gpu_body_threshold(context->output,
                                                         context->encoder);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_validate_alpha_feature_policy(context->encoder);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_set_output_transparent_policy(
        context->output,
        sixel_encoder_resolve_transparent_policy(context->encoder));
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_set_output_transparent_offset(
        context->output,
        context->encoder->transparent_offset_left,
        context->encoder->transparent_offset_top);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    /*
     * Check cancellation before issuing DECRC for animated updates.
     * This keeps the cursor at the bottom-left of the last rendered frame
     * when SIGINT arrives between frames.
     */
    if (sixel_encoder_is_cancel_requested(context->encoder) != 0) {
        return SIXEL_INTERRUPTED;
    }

    if (context->multiframe != 0 && !context->encoder->fstatic) {
        outfd_is_tty = context->encoder->presentation != NULL
            ? context->encoder->presentation->terminal
            : sixel_compat_isatty(context->encoder->outfd);
        hide_cursor_enabled =
            sixel_encoder_animation_hide_cursor_enabled(context->encoder);
        should_hide_cursor = sixel_encoder_should_hide_animation_cursor(
            context->multiframe,
            context->encoder->fstatic,
            outfd_is_tty,
            hide_cursor_enabled);
        sixel_trace_topic_message(
            "terminal_contract",
            "LSXTTY1|hide_cursor=%d|override=%d|multiframe=%d|"
            "static=%d|tty=%d|hide=%d",
            hide_cursor_enabled,
            context->encoder->animation_hide_cursor_override != 0,
            context->multiframe != 0,
            context->encoder->fstatic != 0,
            outfd_is_tty != 0,
            should_hide_cursor != 0);
        if (should_hide_cursor != 0) {
            (void)sixel_tty_begin_animation_input_guard();
            (void)sixel_tty_hide_cursor(context->encoder->outfd);
        }
    }
    if (context->encoder->presentation == NULL &&
            context->multiframe != 0 && !context->encoder->fstatic) {
        if (context->loop_no != 0 || context->frame_no != 0) {
            context->is_animation = 1;
        }
        height = sixel_frame_get_height(context->frame);
        context->scroll_callback = sixel_write_callback;
        context->scroll_priv = &context->encoder->outfd;
        (void)sixel_tty_scroll(context->scroll_callback,
                               context->scroll_priv,
                               context->encoder->outfd,
                               height,
                               context->is_animation);
    }

    if (context->encoder->presentation != NULL) {
        status = sixel_presentation_begin_image(
            context->encoder->presentation,
            sixel_frame_get_height(context->frame));
        if (status != SIXEL_OK) {
            return status;
        }
    }

    if (context->encoder->fdrcs) {
        status = sixel_drcs_emit_begin_sequence(context->encoder,
                                                context->write_callback,
                                                context->write_priv);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }

    if (context->encoder->fuse_macro) {
        status = sixel_encoder_output_with_macro(context->frame,
                                                 context->dither,
                                                 context->output,
                                                 context->encoder,
                                                 context->frame_no,
                                                 context->loop_no,
                                                 context->delay,
                                                 context->planner);
    } else if (context->encoder->macro_number >= 0) {
        status = sixel_encoder_output_with_macro(context->frame,
                                                 context->dither,
                                                 context->output,
                                                 context->encoder,
                                                 context->frame_no,
                                                 context->loop_no,
                                                 context->delay,
                                                 context->planner);
    } else {
        sixel_output_bind_deferred(context->output,
            context->deferred.solution != NULL ||
            context->deferred.ready != NULL ||
            context->deferred.capture != NULL ? &context->deferred : NULL);
        status = sixel_encoder_output_without_macro(context->frame,
                                                    context->dither,
                                                    context->output,
                                                    context->encoder,
                                                    context->frame_no,
                                                    context->loop_no,
                                                    context->delay,
                                                    context->planner);
    }
    sixel_output_bind_deferred(context->output, NULL);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (sixel_encoder_is_cancel_requested(context->encoder) != 0) {
        /* A completed progressive packet must remain a valid capture even
         * when cancellation arrives just after its accepted final byte. */
        if (context->encoder->presentation != NULL) {
            return SIXEL_INTERRUPTED;
        }
        nwrite = context->write_callback("\x18\033\\", 3,
                                         context->write_priv);
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_encode_frame: write_callback() failed.");
            return status;
        }
        if (context->multiframe != 0 &&
            !context->encoder->fstatic
            && outfd_is_tty != 0
            && height > 0) {
            (void)sixel_tty_restore_animation_cursor_to_bottom(
                context->encoder->outfd,
                height);
        }
        return SIXEL_INTERRUPTED;
    }

    if (context->encoder->fdrcs) {
        if (context->encoder->f8bit) {
            nwrite = context->write_callback("\234", 1,
                                             context->write_priv);
        } else {
            nwrite = context->write_callback("\033\\", 2,
                                             context->write_priv);
        }
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_encode_frame: write_callback() failed.");
            return status;
        }

        if (context->encoder->tile_outfd >= 0) {
            status = sixel_drcs_emit_tile_chars(context->encoder,
                                                context->frame);
            if (SIXEL_FAILED(status)) {
                return status;
            }
        }
    }

    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_sample_frame(
    sixel_encoder_t *encoder,
    sixel_frame_t *frame,
    sixel_allocator_t *allocator,
    sixel_palette_sampling_policy_t policy,
    sixel_palette_sampling_source_t source,
    sixel_sample_stream_t *samples, sixel_palette_source_t *palette_source)
{
    SIXELSTATUS status;
    sixel_frame_t *owned;
    sixel_frame_t **cache;
    sixel_frame_t *loaded;
    sixel_filter_sample_grid_t grid;
    int step;
    sixel_filter_sample_config_t config;
    sixel_filter_t *filter;
    int pixelformat;
    int colorspace;

    status = SIXEL_FALSE;
    filter = NULL;
    pixelformat = SIXEL_PIXELFORMAT_RGB888;
    colorspace = SIXEL_COLORSPACE_SRGB;

    if (encoder == NULL || frame == NULL || samples == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    memset(&config, 0, sizeof(config));
    config.policy = policy;
    config.source = source;
    config.clip_x = palette_source != NULL ? 0 : encoder->clipx;
    config.clip_y = palette_source != NULL ? 0 : encoder->clipy;
    config.clip_width = palette_source != NULL ? 0 : encoder->clipwidth;
    config.clip_height = palette_source != NULL ? 0 : encoder->clipheight;
    if (palette_source != NULL) {
        frame = palette_source->frame;
    }
    config.reqcolors = encoder->reqcolors;
    config.quality_mode = encoder->quality_mode;
    config.palette_sample_override = encoder->palette_sample_override;
    config.palette_sample_target = encoder->palette_sample_target;
    config.skip_solid = encoder->palette_sample_solid == 0;
    config.gpu_policy = encoder->gpu_policy;
    config.metal_rgb_grid = sixel_encoder_workspace_metal_apply(encoder) &&
        (config.gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         config.gpu_policy == SIXEL_GPU_POLICY_OFFLOAD);
    config.share_gpu_input = palette_source == NULL && source ==
        SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME &&
        encoder->method_for_diffuse == SIXEL_DIFFUSE_LSO2 &&
        sixel_encoder_gpu_diffusion_eligible(encoder,
            encoder->method_for_diffuse);

    loaded = sixel_frame_get_resize_source(frame);
    if (palette_source == NULL && loaded != NULL &&
            source == SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME) {
        /* Adaptive sampling still observes the original encoded RGB grid.
         * Float samples do not add byte-only solid-region representatives.
         * Sample directly from the borrowed planes without a full decode. */
        sixel_filter_sample_plan_grid(&config, sixel_frame_get_width(loaded),
                                     sixel_frame_get_height(loaded), &grid);
        owned = NULL;
        status = sixel_frame_sample_ycbcr(loaded, allocator, (int)grid.stride,
                                         NULL, 0, &owned);
        if (status == SIXEL_OK) {
            status = sixel_sample_stream_take_owned(samples, &owned,
                                                     policy, source);
        }
        sixel_frame_unref(owned);
        return status;
    }

    if (palette_source != NULL &&
        sixel_pixelformat_is_ycbcr(sixel_frame_get_pixelformat(frame))) {
        cache = &palette_source->packed_full;
        step = 1;
        if (policy == SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID) {
            sixel_filter_sample_plan_grid(&config, sixel_frame_get_width(frame),
                sixel_frame_get_height(frame), &grid);
            step = (int)grid.stride;
            if (step > 1) {
                cache = &palette_source->packed_grid;
            }
        }
        if (*cache == NULL) {
            status = sixel_frame_sample_ycbcr(frame, allocator, step,
                step == 1 ? palette_source->packed_grid : NULL,
                palette_source->packed_grid_step, cache);
            if (SIXEL_FAILED(status)) {
                return status;
            }
            if (step > 1) {
                palette_source->packed_grid_step = step;
            }
        }
        /* Palette construction reads the cached raster. Its colorspace
         * filter owns any transformed or edited derivative. */
        owned = *cache;
        sixel_frame_ref(owned);
        status = sixel_sample_stream_take_owned(samples, &owned,
                                                 policy, source);
        sixel_frame_unref(owned);
        return status;
    }

    status = sixel_filter_factory_create_by_kind(SIXEL_FILTER_KIND_SAMPLE,
                                                 &config,
                                                 &filter);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    pixelformat = sixel_frame_format(frame);
    colorspace = sixel_frame_get_colorspace(frame);
    sixel_trace_topic_message("sampling",
        "source format=%d colorspace=%d policy=%d size=%dx%d",
        pixelformat, colorspace, (int)policy,
        sixel_frame_get_width(frame), sixel_frame_get_height(frame));
    sixel_filter_bind_input(filter, &frame, pixelformat, colorspace);
    sixel_filter_bind_sample_output(filter,
                                    samples,
                                    pixelformat,
                                    colorspace);
    status = sixel_filter_run(filter, allocator, encoder->logger);
    sixel_filter_free(filter);
    if (status == SIXEL_OK && palette_source != NULL &&
            samples->storage == SIXEL_SAMPLE_STREAM_BORROWED_FRAME) {
        /* Full sampling and tiny images may borrow the source. Construction
         * can transform it, so isolate that case. Grid samples are owned. */
        owned = NULL;
        status = sixel_encoder_frame_clone(samples->frame, allocator, &owned);
        if (status == SIXEL_OK) {
            sixel_sample_stream_dispose(samples);
            status = sixel_sample_stream_take_owned(samples, &owned,
                                                     policy, source);
        }
        sixel_frame_unref(owned);
    }

    return status;
}


SIXELSTATUS
sixel_palette_build_input_new(sixel_palette_build_request_t **request,
    sixel_frame_t **sample, sixel_encoder_t *encoder, sixel_frame_t *frame,
    sixel_palette_frame_state_t const *state, int consumer_pixelformat,
    sixel_palette_scheduler_t *scheduler,
    sixel_palette_source_t *palette_source)
{
    sixel_sample_stream_t stream;
    sixel_frame_t *owned;
    sixel_palette_frame_state_t construction;
    SIXELSTATUS status;

    *request = NULL;
    *sample = NULL;
    owned = NULL;
    construction = *state;
    sixel_sample_stream_init(&stream);
    status = sixel_encoder_sample_frame(encoder, frame, encoder->allocator,
        (sixel_palette_sampling_policy_t)state->sampling.effective,
        state->sampling_source, &stream, palette_source);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (stream.storage == SIXEL_SAMPLE_STREAM_BORROWED_FRAME) {
        /* Application may mutate or release the preprocessed source while
         * construction runs. A reference alone would not isolate pixels. */
        /* The owned full-frame copy is latest-only preparation (Q). Its
         * single copy job uses the same revocable admission as P; ordinary
         * sampling above remains independent, as in frame preparation. */
        if (scheduler != NULL) {
            sixel_palette_scheduler_background(scheduler, 2, 1);
        }
        status = sixel_encoder_frame_clone(stream.frame, encoder->allocator,
            &owned);
        if (scheduler != NULL) {
            sixel_palette_scheduler_background(scheduler, 2, 0);
        }
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    } else {
        owned = stream.frame;
        sixel_sample_stream_init(&stream);
    }
    status = sixel_palette_policy_mark_executed(&construction.sampling);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_palette_build_request_new(request, encoder, owned,
            &construction, 0, consumer_pixelformat);
    }
    if (SIXEL_SUCCEEDED(status)) {
        *sample = owned;
        owned = NULL;
    }
end:
    sixel_frame_unref(owned);
    sixel_sample_stream_dispose(&stream);
    return status;
}


static int
sixel_encoder_palette_job_thread(void *priv)
{
    sixel_thread_budget_scope_t policy_scope;
    sixel_palette_async_job_t *job;
    SIXELSTATUS status;
    sixel_dither_t *local;
    sixel_timeline_logger_t *logger;
    sixel_thread_budget_scope_t budget;

    job = (sixel_palette_async_job_t *)priv;
    if (job == NULL) {
        return 0;
    }
    status = SIXEL_BAD_ARGUMENT;
    local = NULL;
    logger = NULL;

    if (job != NULL) {
        logger = job->logger;
    }
    if (logger != NULL) {
        sixel_timeline_logger_set_frame_context(logger,
                                       job->frame_no,
                                       job->loop_no,
                                       job->multiframe);
    }

    /* Child conversions have an independent pool and never wait on this
     * parent thread. The main pre-plan owns the complementary budget. */
    sixel_threading_policy_enter(&policy_scope, &job->policy);
    sixel_thread_budget_enter(&budget, job->threads);
    sixel_helper_set_additional_message(NULL);
    status = sixel_encoder_palette_job_build(job, &local);
    if (SIXEL_FAILED(status)) {
        sixel_status_take_message(&job->message);
    }
    sixel_thread_budget_leave(&budget);
    sixel_thread_budget_leave(&policy_scope);

    sixel_mutex_lock(&job->mutex);
    job->status = status;
    job->dither = local;
    if (job->measure_completion) {
        job->completed_at = sixel_timer_monotonic();
    }
    job->finished = 1;
    sixel_cond_broadcast(&job->cond);
    sixel_mutex_unlock(&job->mutex);

    if (logger != NULL) {
        sixel_timeline_logger_clear_frame_context(logger);
    }
    if (job->test_hooks != NULL && job->test_hooks->async_finished != NULL) {
        job->test_hooks->async_finished(job->test_hooks->context);
    }

    return 0;
}


static sixel_palette_job_failure_stage_t
sixel_encoder_palette_job_failure_stage_requested(void)
{
    char const *requested;

    requested = sixel_test_environment_palette_job_failure();
    if (requested == NULL) {
        return SIXEL_PALETTE_JOB_FAILURE_NONE;
    }
    if (strcmp(requested, "init") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_INIT;
    }
    if (strcmp(requested, "sample") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_SAMPLE;
    }
    if (strcmp(requested, "thread") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE;
    }
    if (strcmp(requested, "convert") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT;
    }
    if (strcmp(requested, "worker") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD;
    }
    if (strcmp(requested, "worker-post-build") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_WORKER_POST_BUILD;
    }
    if (strcmp(requested, "lookup") == 0) {
        return SIXEL_PALETTE_JOB_FAILURE_LOOKUP;
    }
    return SIXEL_PALETTE_JOB_FAILURE_NONE;
}


static SIXELSTATUS
sixel_encoder_palette_job_build_impl(sixel_palette_async_job_t *job,
                                sixel_dither_t **dither_out)
{
    SIXELSTATUS status;
    sixel_dither_t *local;
    int preserve_alpha_key;
    int clustering_pixelformat;
    sixel_filter_palette_colors_config_t colors;
    sixel_sample_stream_t converted;
    sixel_filter_t *colors_filter;


    status = SIXEL_BAD_ARGUMENT;
    local = NULL;
    sixel_sample_stream_init(&converted);
    colors_filter = NULL;
    preserve_alpha_key = 0;

    if (job == NULL || dither_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *dither_out = NULL;
    /*
     * Publish a stage before validating worker-owned inputs.  An early
     * asynchronous failure must not reach the collector as an unclassified
     * error: auto sampling then needs the same full-frame fallback used for
     * conversion and palette-build failures.  Preserve an injected worker
     * stage so the fault remains deterministic under a loaded test runner.
     */
    job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD;
    if (job->requested_failure_stage ==
            SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT ||
            job->requested_failure_stage ==
                SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD) {
        job->failure_stage = job->requested_failure_stage;
    }
    if (job->request == NULL || job->samples.frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    job->state = job->request->initial_state;
    preserve_alpha_key =
        sixel_encoder_frame_preserves_alpha_key(job->samples.frame) ||
        job->request->delta_alpha_key;
    if (job->requested_failure_stage ==
            SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT;
        return SIXEL_RUNTIME_ERROR;
    }
    clustering_pixelformat = sixel_geometry_format(
        job->request->clustering, job->request->prefer_float32 ||
        SIXEL_WORKFORMAT_IS_FLOAT32(job->samples.pixelformat));
    /* ICC construction needs a private linear staging frame even when the
     * sample already has that layout. Let the build prepare it once. */
    if (job->request->clustering_icc == NULL && !preserve_alpha_key &&
        (job->samples.pixelformat != clustering_pixelformat ||
         job->samples.colorspace != job->request->clustering->space)) {
        memset(&colors, 0, sizeof(colors));
        colors.convert = 1;
        colors.target_layout =
            SIXEL_WORKFORMAT_IS_FLOAT32(clustering_pixelformat)
            ? SIXEL_PIXELFORMAT_RGBFLOAT32 : clustering_pixelformat;
        colors.target_colorspace = job->request->clustering->space;
        status = sixel_filter_factory_create_palette_colors(&colors,
            &colors_filter);
        if (SIXEL_SUCCEEDED(status)) {
            sixel_filter_bind_sample_input(colors_filter, &job->samples);
            sixel_filter_bind_sample_output(colors_filter, &converted,
                clustering_pixelformat, colors.target_colorspace);
            status = sixel_filter_run(colors_filter, job->allocator,
                job->logger);
        }
        sixel_filter_free(colors_filter);
        if (SIXEL_FAILED(status)) {
            sixel_sample_stream_dispose(&converted);
            job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_WORKER_CONVERT;
            return status;
        }
        sixel_sample_stream_dispose(&job->samples);
        job->samples = converted;
        sixel_sample_stream_init(&converted);
    }

    if (job->requested_failure_stage ==
            SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_WORKER_BUILD;
        return SIXEL_RUNTIME_ERROR;
    }
    status = sixel_palette_request_build(job->request,
        job->samples.frame, &local, &job->state, job->logger);
    if (SIXEL_SUCCEEDED(status) && !job->request->icc_workspace &&
            local->lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_LOOKUP;
        status = sixel_encoder_apply_lut_filter(local,
            job->request->consumer_pixelformat, job->logger,
            local->lookup_policy);
    }
    /* Exercise late construction failures after policy state is committed.
     * This is distinct from lookup failures, which must never resample. */
    if (SIXEL_SUCCEEDED(status) && job->requested_failure_stage ==
            SIXEL_PALETTE_JOB_FAILURE_WORKER_POST_BUILD) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_WORKER_POST_BUILD;
        status = SIXEL_RUNTIME_ERROR;
    }
    if (SIXEL_FAILED(status)) {
        if (local != NULL) {
            sixel_dither_unref(local);
        }
        return status;
    }

    job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_NONE;
    *dither_out = local;
    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_palette_job_build(sixel_palette_async_job_t *job,
    sixel_dither_t **dither_out)
{
    SIXELSTATUS status;
    double start;

    start = job != NULL && job->measure_completion
        ? sixel_timer_monotonic() : 0;
    status = sixel_encoder_palette_job_build_impl(job, dither_out);
    if (start > 0) job->build_seconds += sixel_timer_monotonic() - start;
    return status;
}


static SIXELSTATUS
sixel_encoder_palette_job_init(sixel_palette_async_job_t *job,
                               sixel_allocator_t *allocator)
{
    SIXELSTATUS status = SIXEL_FALSE;
    int result;

    if (job == NULL || allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    (void)sixel_threading_policy_capture(&job->policy, 0);
    sixel_sample_stream_init(&job->samples);
    memset(&job->message, 0, sizeof(job->message));
    /*
     * Snapshot worker-stage test faults before starting a worker. Lookup
     * preparation has its own hook shared with synchronous palette paths.
     */
    job->requested_failure_stage =
        sixel_encoder_palette_job_failure_stage_requested();
    job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_NONE;
    if (job->requested_failure_stage == SIXEL_PALETTE_JOB_FAILURE_INIT) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_INIT;
        return SIXEL_RUNTIME_ERROR;
    }

    job->request = NULL;
    job->logger = NULL;
    job->allocator = allocator;
    job->dither = NULL;
    job->status = SIXEL_OK;
    job->threads = 1;
    job->frame_no = 0;
    job->loop_no = 0;
    job->multiframe = 0;
    job->started = 0;
    job->finished = 0;
    job->build_seconds = 0;

    result = sixel_mutex_init(&job->mutex);
    if (result != 0) {
        return SIXEL_RUNTIME_ERROR;
    }
    result = sixel_cond_init(&job->cond);
    if (result != 0) {
        sixel_mutex_destroy(&job->mutex);
        return SIXEL_RUNTIME_ERROR;
    }

    status = SIXEL_OK;

    return status;
}


static void
sixel_encoder_palette_job_dispose(sixel_palette_async_job_t *job)
{
    if (job == NULL) {
        return;
    }
    sixel_sample_stream_dispose(&job->samples);
    sixel_status_dispose_message(&job->message);
    sixel_palette_build_request_free(job->request);
    job->request = NULL;
    job->logger = NULL;
    if (job->dither != NULL) {
        sixel_dither_unref(job->dither);
        job->dither = NULL;
    }
    sixel_cond_destroy(&job->cond);
    sixel_mutex_destroy(&job->mutex);
}


static SIXELSTATUS
sixel_encoder_palette_job_launch(sixel_palette_async_job_t *job,
                                 sixel_frame_t *frame,
    sixel_encoder_t *encoder,
    sixel_palette_frame_state_t *palette_state,
    sixel_palette_sampling_policy_t policy,
                                 sixel_palette_sampling_source_t source,
                                 sixel_palette_source_t *palette_source)
{
    SIXELSTATUS status = SIXEL_FALSE;
    int result;

    if (job == NULL || frame == NULL || encoder == NULL ||
            palette_state == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    job->test_hooks = encoder->palette_test_hooks;
    job->logger = encoder->logger;
    job->frame_no = sixel_frame_get_frame_no(frame);
    job->loop_no = sixel_frame_get_loop_no(frame);
    job->multiframe = sixel_frame_get_multiframe(frame);

    if (job->requested_failure_stage == SIXEL_PALETTE_JOB_FAILURE_SAMPLE) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_SAMPLE;
        return SIXEL_BAD_ALLOCATION;
    }
    status = sixel_encoder_sample_frame(
        encoder,
        frame,
        encoder->allocator,
        policy,
        source,
        &job->samples, palette_source);
    if (SIXEL_FAILED(status)) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_SAMPLE;
        return status;
    }

    /* Freeze prediction and consumer format before any worker can run.
     * The worker has no encoder pointer and cannot mutate shared caches. */
    status = sixel_palette_build_request_new(&job->request, encoder,
        job->samples.frame, palette_state, 0,
        sixel_pixelformat_for_colorspace(
            encoder->planner.working_colorspace_effective,
            SIXEL_WORKFORMAT_IS_FLOAT32(
                encoder->planner.working_pixelformat)));
    if (SIXEL_FAILED(status)) {
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_INIT;
        return status;
    }
    sixel_encoder_clear_dither_cache(encoder);

    /*
     * Initialize shared result state before publishing the job to a worker.
     * The worker may finish before sixel_thread_create() returns, so writing
     * failure_stage after that call can erase its completed failure report.
     */
    job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_NONE;
    if (job->requested_failure_stage ==
            SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE) {
        result = SIXEL_RUNTIME_ERROR;
    } else {
        result = sixel_thread_create(&job->thread,
                                     sixel_encoder_palette_job_thread,
                                     job);
    }
    if (result != 0) {
        /*
         * Retain the completed sample so the collector can build the same
         * palette synchronously.  Re-sampling the preprocessed frame here
         * would turn a scheduling failure into an unintended policy change.
         */
        job->failure_stage = SIXEL_PALETTE_JOB_FAILURE_THREAD_CREATE;
        return SIXEL_RUNTIME_ERROR;
    }

    job->started = 1;
    if (job->test_hooks != NULL && job->test_hooks->async_launched != NULL) {
        job->test_hooks->async_launched(job->test_hooks->context);
    }

    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_palette_job_wait(sixel_palette_async_job_t *job,
                               sixel_dither_t **dither_out)
{
    SIXELSTATUS status = SIXEL_FALSE;

    if (job == NULL || dither_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *dither_out = NULL;

    if (job->started == 0) {
        return SIXEL_LOGIC_ERROR;
    }

    sixel_mutex_lock(&job->mutex);
    while (!job->finished) {
        sixel_cond_wait(&job->cond, &job->mutex);
    }
    sixel_mutex_unlock(&job->mutex);

    sixel_thread_join(&job->thread);

    status = job->status;
    if (SIXEL_SUCCEEDED(status)) {
        *dither_out = job->dither;
        job->dither = NULL;
    }

    return status;
}


/* Structured palette files and built-in tables contain sRGB8 entries,
 * independent of -W.
 * Convert the application copy and keep float coordinates alongside
 * the byte compatibility view. An ordinary gamma job needs no extra
 * allocation; selected float jobs need an authoritative working view. */
static SIXELSTATUS
sixel_encoder_import_srgb_palette(sixel_encoder_t *encoder,
                                  sixel_dither_t *dither,
                                  int preserve_float)
{
    SIXELSTATUS status;
    sixel_palette_entries_view_t view;
    sixel_palette_float32_entries_request_t request;
    float entries[256 * 3];
    size_t index;

    if (!preserve_float &&
            encoder->working->space == SIXEL_COLORSPACE_SRGB &&
            encoder->output_color_definition ==
                SIXEL_PALETTE_OUTPUT_LEGACY) {
        return SIXEL_OK;
    }
    status = dither->palette->vtbl->get_entries(dither->palette, &view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (view.entries == NULL || view.entry_count > 256u || view.depth != 3) {
        return SIXEL_BAD_INPUT;
    }
    for (index = 0u; index < view.entry_count * 3u; ++index) {
        entries[index] = (float)view.entries[index] / 255.0f;
    }
    memset(&request, 0, sizeof(request));
    request.entries = entries;
    request.colors = view.entry_count;
    request.depth = (int)(3u * sizeof(float));
    status = dither->palette->vtbl->init_entries_float32(dither->palette,
                                                         &request);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    return sixel_encoder_convert_palette_colorspace(dither->palette,
        SIXEL_COLORSPACE_SRGB, encoder->working->space, NULL);
}

/* Create a palette from a structured file or an image mapfile. */
static SIXELSTATUS
sixel_prepare_specified_palette(
    sixel_dither_t  /* out */   **dither,
    sixel_encoder_t /* in */    *encoder,
    int preserve_float,
    int allow_float_palette,
    int *palette_colorspace)
{
    SIXELSTATUS status;
    sixel_callback_context_for_mapfile_t callback_context;
    sixel_loader_t *loader;
    int fstatic;
    int fuse_palette;
    int reqcolors;
    int loop_override;
    int prefer_loader_float32;
    char const *path;
    sixel_palette_format_t format_hint;
    sixel_palette_format_t format_ext;
    sixel_palette_format_t format_final;
    sixel_palette_format_t format_detected;
    FILE *stream;
    int close_stream;
    unsigned char *buffer;
    size_t buffer_size;
    int palette_request;
    int need_detection;
    int treat_as_image;
    int path_has_extension;
    char mapfile_message[256];

    status = SIXEL_FALSE;
    loader = NULL;
    fstatic = 1;
    fuse_palette = 1;
    reqcolors = SIXEL_PALETTE_MAX;
    loop_override = SIXEL_LOOP_DISABLE;
    prefer_loader_float32 = 0;
    path = NULL;
    format_hint = SIXEL_PALETTE_FORMAT_NONE;
    format_ext = SIXEL_PALETTE_FORMAT_NONE;
    format_final = SIXEL_PALETTE_FORMAT_NONE;
    format_detected = SIXEL_PALETTE_FORMAT_NONE;
    stream = NULL;
    close_stream = 0;
    buffer = NULL;
    buffer_size = 0u;
    palette_request = 0;
    need_detection = 0;
    treat_as_image = 0;
    path_has_extension = 0;
    mapfile_message[0] = '\0';
    *palette_colorspace = SIXEL_COLORSPACE_SRGB;

    if (dither == NULL || encoder == NULL || encoder->mapfile == NULL) {
        sixel_helper_set_additional_message(
            "sixel_prepare_specified_palette: invalid mapfile path.");
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_encoder_log_stage(encoder,
                            NULL,
                            "palette",
                            "worker",
                            "start",
                            "mapfile=%s",
                            encoder->mapfile);

    path = sixel_palette_strip_prefix(encoder->mapfile, &format_hint);
    if (path == NULL || *path == '\0') {
        sixel_helper_set_additional_message(
            "sixel_prepare_specified_palette: empty mapfile path.");
        return SIXEL_BAD_ARGUMENT;
    }
    /*
     * Standard input has no extension to disambiguate a structured palette
     * from other input.  Require the caller to state the palette format so a
     * future image signature cannot silently change how "-" is interpreted.
     */
    if (format_hint == SIXEL_PALETTE_FORMAT_NONE && strcmp(path, "-") == 0) {
        sixel_helper_set_additional_message(
            "sixel_prepare_specified_palette: format required for '-'.");
        return SIXEL_BAD_ARGUMENT;
    }

    format_ext = sixel_palette_format_from_extension(path);
    path_has_extension = sixel_path_has_any_extension(path);

    if (format_hint != SIXEL_PALETTE_FORMAT_NONE) {
        palette_request = 1;
        format_final = format_hint;
    } else if (format_ext != SIXEL_PALETTE_FORMAT_NONE) {
        palette_request = 1;
        format_final = format_ext;
    } else if (!path_has_extension) {
        palette_request = 1;
        need_detection = 1;
    } else {
        treat_as_image = 1;
    }

    if (palette_request) {
        status = sixel_palette_open_read(path, &stream, &close_stream);
        if (SIXEL_FAILED(status)) {
            goto palette_cleanup;
        }
        status = sixel_palette_read_stream(stream,
                                           encoder->allocator,
                                           &buffer,
                                           &buffer_size);
        if (close_stream) {
            sixel_palette_close_stream(stream, close_stream);
            stream = NULL;
            close_stream = 0;
        }
        if (SIXEL_FAILED(status)) {
            goto palette_cleanup;
        }
        if (buffer_size == 0u) {
            sixel_compat_snprintf(mapfile_message,
                                  sizeof(mapfile_message),
                                  "sixel_prepare_specified_palette: "
                                  "mapfile \"%s\" is empty.",
                                  path != NULL ? path : "");
            sixel_helper_set_additional_message(mapfile_message);
            status = SIXEL_BAD_INPUT;
            goto palette_cleanup;
        }

        if (format_final == SIXEL_PALETTE_FORMAT_NONE) {
            format_detected = sixel_palette_guess_format(buffer,
                                                         buffer_size);
            if (format_detected == SIXEL_PALETTE_FORMAT_NONE) {
                sixel_helper_set_additional_message(
                    "sixel_prepare_specified_palette: "
                    "unable to detect palette format.");
                status = SIXEL_BAD_INPUT;
                goto palette_cleanup;
            }
            if (need_detection
                    && format_detected == SIXEL_PALETTE_FORMAT_ACT) {
                sixel_helper_set_additional_message(
                    "sixel_prepare_specified_palette: ambiguous ACT "
                    "payload without extension; use act:PATH.");
                status = SIXEL_BAD_INPUT;
                goto palette_cleanup;
            }
            format_final = format_detected;
        } else if (format_final == SIXEL_PALETTE_FORMAT_PAL_AUTO) {
            format_detected = sixel_palette_guess_format(buffer,
                                                         buffer_size);
            if (format_detected == SIXEL_PALETTE_FORMAT_PAL_JASC ||
                    format_detected == SIXEL_PALETTE_FORMAT_PAL_RIFF) {
                format_final = format_detected;
            } else {
                sixel_helper_set_additional_message(
                    "sixel_prepare_specified_palette: "
                    "ambiguous .pal content.");
                status = SIXEL_BAD_INPUT;
                goto palette_cleanup;
            }
        } else if (need_detection) {
            format_detected = sixel_palette_guess_format(buffer,
                                                         buffer_size);
            if (format_detected == SIXEL_PALETTE_FORMAT_NONE) {
                sixel_helper_set_additional_message(
                    "sixel_prepare_specified_palette: "
                    "unable to detect palette format.");
                status = SIXEL_BAD_INPUT;
                goto palette_cleanup;
            }
            format_final = format_detected;
        }

        switch (format_final) {
        case SIXEL_PALETTE_FORMAT_ACT:
            status = sixel_palette_parse_act(buffer,
                                             buffer_size,
                                             encoder,
                                             dither);
            break;
        case SIXEL_PALETTE_FORMAT_PAL_JASC:
            status = sixel_palette_parse_pal_jasc(buffer,
                                                  buffer_size,
                                                  encoder,
                                                  dither);
            break;
        case SIXEL_PALETTE_FORMAT_PAL_RIFF:
            status = sixel_palette_parse_pal_riff(buffer,
                                                  buffer_size,
                                                  encoder,
                                                  dither);
            break;
        case SIXEL_PALETTE_FORMAT_GPL:
            status = sixel_palette_parse_gpl(buffer,
                                             buffer_size,
                                             encoder,
                                             dither);
            break;
        default:
            sixel_helper_set_additional_message(
                "sixel_prepare_specified_palette: "
                "unsupported palette format.");
            status = SIXEL_BAD_INPUT;
            break;
        }

palette_cleanup:
        if (buffer != NULL) {
            sixel_allocator_free(encoder->allocator, buffer);
            buffer = NULL;
        }
        if (stream != NULL) {
            sixel_palette_close_stream(stream, close_stream);
            stream = NULL;
        }
        if (SIXEL_SUCCEEDED(status)) {
            return status;
        }
        if (!treat_as_image) {
            return status;
        }
    }

    callback_context.reqcolors = encoder->reqcolors;
    callback_context.dither = NULL;
    callback_context.allocator = encoder->allocator;
    callback_context.encoder = encoder;
    callback_context.working_colorspace = encoder->working->space;
    callback_context.gpu_policy = encoder->gpu_policy;
    callback_context.gpu_palette_threshold =
        encoder->gpu_palette_threshold;
    /* The source frame can require float even when the base preference is
     * auto/8bit. Preserve the map loader's coordinates before conversion to
     * the working space and use the same native builder as that source. */
    callback_context.prefer_float32 =
        encoder->prefer_float32 || preserve_float;
    callback_context.preserve_float_palette = preserve_float;
    callback_context.allow_float_palette = allow_float_palette;

    status = sixel_loader_new(&loader, encoder->allocator);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }
    sixel_loader_set_thumbnail_size_hint(
        loader,
        sixel_encoder_thumbnail_hint(encoder));
    prefer_loader_float32 = sixel_encoder_loader_prefers_float32(encoder);
    sixel_loader_set_prefer_float32(loader, prefer_loader_float32);

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_REQUIRE_STATIC,
                                 &fstatic);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_USE_PALETTE,
                                 &fuse_palette);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_REQCOLORS,
                                 &reqcolors);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_BGCOLOR,
                                 encoder->bgcolor);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }
    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_BGCOLOR_SOURCE,
                                 &encoder->bgcolor_source);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }
    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_BACKGROUND_POLICY,
                                 encoder->background_policy_override != 0
                                     ? &encoder->background_policy
                                     : NULL);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_LOOP_CONTROL,
                                 &loop_override);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_INSECURE,
                                 &encoder->finsecure);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_CANCEL_FLAG,
                                 encoder->cancel_flag);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }
    status = sixel_loader_set_cancel_callback(loader,
        encoder->cancel_function != NULL ? sixel_encoder_loader_cancel : NULL,
        encoder->cancel_function != NULL ? encoder : NULL);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_LOADER_ORDER,
                                 encoder->loader_order);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_START_FRAME_NO,
                                 encoder->loader_start_frame_no_set
                                     ? &encoder->loader_start_frame_no
                                     : NULL);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_CONTEXT,
                                 &callback_context);
    if (SIXEL_FAILED(status)) {
        goto end_loader;
    }

    sixel_encoder_begin_loader_transparent_policy(encoder);
    status = sixel_loader_load_file(loader,
                                    encoder->mapfile,
                                    load_image_callback_for_palette);
    sixel_encoder_end_loader_transparent_policy(encoder);
    if (status != SIXEL_OK) {
        goto end_loader;
    }

end_loader:
    sixel_loader_unref(loader);

    if (status != SIXEL_OK) {
        return status;
    }

    if (! callback_context.dither) {
        sixel_compat_snprintf(mapfile_message,
                              sizeof(mapfile_message),
                              "sixel_prepare_specified_palette() failed.\n"
                              "reason: mapfile \"%s\" is empty.",
                              encoder->mapfile != NULL
                                ? encoder->mapfile
                                : "");
        sixel_helper_set_additional_message(mapfile_message);
        return SIXEL_BAD_INPUT;
    }

    *dither = callback_context.dither;
    *palette_colorspace = encoder->working->space;

    sixel_encoder_log_stage(encoder,
                            NULL,
                            "palette",
                            "worker",
                            "finish",
                            "mapfile=%s format=%d",
                            encoder->mapfile,
                            format_final);

    return status;
}

static int
sixel_encoder_pixelformat_has_alpha(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGBA8888:
    case SIXEL_PIXELFORMAT_ARGB8888:
    case SIXEL_PIXELFORMAT_BGRA8888:
    case SIXEL_PIXELFORMAT_ABGR8888:
    case SIXEL_PIXELFORMAT_GA88:
    case SIXEL_PIXELFORMAT_AG88:
        return 1;
    default:
        return 0;
    }
}

static int
sixel_encoder_resolve_transparent_policy(sixel_encoder_t const *encoder)
{
    int policy;
    sixel_suboption_value_t value;

    policy = SIXEL_ALPHA_POLICY_AUTO;
    memset(&value, 0, sizeof(value));

    if (encoder == NULL) {
        return SIXEL_ALPHA_POLICY_CLEAR;
    }
    if (encoder->transparent_policy_override != 0) {
        policy = encoder->transparent_policy;
    } else {
        policy = encoder->transparent_policy;
        if (sixel_option_resolve_scalar_environment(
                SIXEL_OPTION_SCHEMA_ALPHA_POLICY,
                &value,
                NULL,
                0u) == SIXEL_OPTION_ENVIRONMENT_MATCH) {
            policy = value.int_value;
        }
        if (sixel_encoder_transparent_offset_enabled(encoder) ||
            encoder->sixdelta_enabled != 0) {
            /* CLI features override a process-level alpha default. */
            return SIXEL_ALPHA_POLICY_KEEP;
        }
    }
    if (policy == SIXEL_ALPHA_POLICY_AUTO) {
        if (sixel_encoder_transparent_offset_enabled(encoder) ||
            encoder->sixdelta_enabled != 0) {
            return SIXEL_ALPHA_POLICY_KEEP;
        }
        return SIXEL_ALPHA_POLICY_CLEAR;
    }
    return policy;
}

static int
sixel_encoder_transparent_offset_enabled(sixel_encoder_t const *encoder)
{
    if (encoder == NULL) {
        return 0;
    }

    return encoder->transparent_offset_left != 0 ||
           encoder->transparent_offset_top != 0;
}

static void
sixel_encoder_begin_loader_transparent_policy(
    sixel_encoder_t const *encoder)
{
    if (encoder == NULL ||
        (encoder->transparent_policy_override == 0 &&
         sixel_encoder_transparent_offset_enabled(encoder) == 0 &&
         encoder->sixdelta_enabled == 0)) {
        return;
    }

    sixel_helper_set_loader_transparent_policy(
        sixel_encoder_resolve_transparent_policy(encoder));
}

static void
sixel_encoder_end_loader_transparent_policy(
    sixel_encoder_t const *encoder)
{
    if (encoder == NULL ||
        (encoder->transparent_policy_override == 0 &&
         sixel_encoder_transparent_offset_enabled(encoder) == 0 &&
         encoder->sixdelta_enabled == 0)) {
        return;
    }

    sixel_helper_set_loader_transparent_policy(-1);
}

static SIXELSTATUS
sixel_encoder_set_output_transparent_policy(sixel_output_t *output,
                                            int transparent_policy)
{
    SIXELSTATUS status;
    sixel_output_options_t options;

    status = SIXEL_FALSE;
    memset(&options, 0, sizeof(options));

    status = sixel_output_get_encoder_options(output, &options);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    options.transparent_policy = transparent_policy;
    return sixel_output_set_encoder_options(output, &options);
}

/* force and offload skip the size floor; the core also skips the CPU/GPU
 * comparison for both. */
static SIXELSTATUS
sixel_encoder_set_output_gpu_body_threshold(sixel_output_t *output,
                                            sixel_encoder_t const *encoder)
{
    SIXELSTATUS status;
    sixel_output_options_t options;

    memset(&options, 0, sizeof(options));
    status = sixel_output_get_encoder_options(output, &options);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    options.gpu_body_threshold =
        encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
        encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD
        ? 0u : encoder->gpu_body_threshold;
    if (sixel_trace_topic_is_enabled("gpu_contract")) {
        fprintf(stderr,
                "LSXGPU1|consumer=body|policy=%d|threshold=%" SIXEL_PRI_SIZE
                "\n",
                encoder->gpu_policy,
                SIXEL_PRINTF_SIZE(options.gpu_body_threshold));
    }
    return sixel_output_set_encoder_options(output, &options);
}

static SIXELSTATUS
sixel_encoder_set_output_transparent_offset(sixel_output_t *output,
                                            int left,
                                            int top)
{
    SIXELSTATUS status;
    sixel_output_options_t options;

    status = SIXEL_FALSE;
    memset(&options, 0, sizeof(options));

    status = sixel_output_get_encoder_options(output, &options);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    options.transparent_offset_left = left;
    options.transparent_offset_top = top;
    return sixel_output_set_encoder_options(output, &options);
}

static SIXELSTATUS
sixel_encoder_validate_delta_palette(int enabled, int color_option)
{
    /* Monochrome omits background pixels instead of painting them.  P2=1
     * cannot erase an earlier foreground pixel when it becomes background.
     * This is distinct from an opaque two-color palette such as gray1. */
    if (enabled && color_option == SIXEL_COLOR_OPTION_MONOCHROME) {
        sixel_helper_set_additional_message(
            "update-policy=delta conflicts with -e, --monochrome: "
            "transparent background cannot erase previous pixels.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_validate_delta_or(int enabled, int ormode)
{
    /* OR output reconstructs an index raster with P2=5. Zero bits do not
     * carry the P2=1 operation that keeps an earlier destination RGB. */
    if (enabled && ormode) {
        sixel_helper_set_additional_message(
            "update-policy=delta conflicts with -O, --ormode: "
            "P2=5 does not preserve omitted destination pixels.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_validate_delta_drcs(int enabled, int drcs)
{
    /* A glyph definition has no P2=1 retained-display-plane operation.
     * Missing glyph bits cannot represent keeps from the previous image. */
    if (enabled && drcs) {
        sixel_helper_set_additional_message(
            "update-policy=delta conflicts with -@, --drcs: "
            "glyph definitions do not preserve destination pixels.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_validate_delta_macro(int enabled, int use_macro, int number)
{
    /* Definitions need not be invoked, and cached macros may be invoked
     * against a different base. The shared display history cannot describe
     * an independently reusable macro's required surface context. */
    if (enabled && (use_macro || number >= 0)) {
        sixel_helper_set_additional_message(
            "update-policy=delta conflicts with -u/-n macro output: "
            "macro invocation has no tracked base surface.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_validate_delta_png(int enabled, int png)
{
    /* A standalone snapshot decoder starts without the retained base.
     * Reading omitted pixels as palette indices cannot reconstruct it. */
    if (enabled && png) {
        sixel_helper_set_additional_message(
            "update-policy=delta conflicts with PNG snapshot output: "
            "snapshot decoding has no retained base surface.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_validate_alpha_feature_policy(sixel_encoder_t const *encoder)
{
    SIXELSTATUS status;

    if (sixel_encoder_transparent_offset_enabled(encoder) != 0 &&
        encoder->transparent_policy_override != 0 &&
        encoder->transparent_policy != SIXEL_ALPHA_POLICY_AUTO &&
        encoder->transparent_policy != SIXEL_ALPHA_POLICY_KEEP) {
        sixel_helper_set_additional_message(
            "transparent-offset requires alpha-policy=auto or keep.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->sixdelta_enabled != 0 &&
        encoder->transparent_policy_override != 0 &&
        encoder->transparent_policy != SIXEL_ALPHA_POLICY_AUTO &&
        encoder->transparent_policy != SIXEL_ALPHA_POLICY_KEEP) {
        sixel_helper_set_additional_message(
            "6delta requires alpha-policy=auto or keep.");
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_encoder_validate_delta_palette(encoder->sixdelta_enabled,
                                                  encoder->color_option);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_validate_delta_or(encoder->sixdelta_enabled,
                                             encoder->ormode);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_validate_delta_drcs(encoder->sixdelta_enabled,
                                               encoder->fdrcs);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_encoder_validate_delta_macro(encoder->sixdelta_enabled,
        encoder->fuse_macro, encoder->macro_number);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    return sixel_encoder_validate_delta_png(encoder->sixdelta_enabled,
        encoder->output_is_png);
}

static SIXELSTATUS
sixel_encoder_attach_alpha_keycolor(unsigned char const *bgcolor,
                                    int working_colorspace,
                                    sixel_dither_t *dither)
{
    SIXELSTATUS status;
    unsigned char *expanded;
    unsigned int base_colors;
    unsigned int key_index;
    size_t bytes;
    sixel_palette_entries_request_t entries_request;
    sixel_palette_entries_view_t entries_view;
    sixel_palette_float32_entries_request_t float32_request;
    sixel_palette_float32_entries_view_t float_view;
    float native_entries[SIXEL_PALETTE_MAX * 3];
    double key_source[3];
    double key_work[3];
    unsigned int channel;

    status = SIXEL_FALSE;
    expanded = NULL;
    base_colors = 0u;
    key_index = 0u;
    bytes = 0u;
    memset(&entries_request, 0, sizeof(entries_request));
    memset(&entries_view, 0, sizeof(entries_view));
    memset(&float32_request, 0, sizeof(float32_request));

    if (dither == NULL || dither->palette == NULL ||
        dither->palette->vtbl == NULL ||
        dither->palette->vtbl->get_entries == NULL ||
        dither->palette->vtbl->init_entries == NULL ||
        dither->palette->vtbl->init_entries_float32 == NULL ||
        (dither->use_rgb101_palette != 0 &&
         dither->palette->vtbl->get_entries_float32 == NULL)) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = dither->palette->vtbl->get_entries(dither->palette,
                                                &entries_view);
    if (SIXEL_FAILED(status) || entries_view.entries == NULL ||
            entries_view.depth < 3) {
        return SIXEL_BAD_ARGUMENT;
    }

    base_colors = (unsigned int)dither->ncolors;
    if (base_colors == 0u || base_colors >= (unsigned int)SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_INPUT;
    }

    key_index = base_colors;
    bytes = (size_t)(base_colors + 1u) * 3u;
    expanded = (unsigned char *)sixel_allocator_malloc(dither->allocator, bytes);
    if (expanded == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_attach_alpha_keycolor: allocation failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    memcpy(expanded, entries_view.entries, (size_t)base_colors * 3u);
    if (bgcolor != NULL) {
        expanded[key_index * 3u + 0u] = bgcolor[0];
        expanded[key_index * 3u + 1u] = bgcolor[1];
        expanded[key_index * 3u + 2u] = bgcolor[2];
    } else {
        expanded[key_index * 3u + 0u] = 0u;
        expanded[key_index * 3u + 1u] = 0u;
        expanded[key_index * 3u + 2u] = 0u;
    }

    if (dither->use_rgb101_palette != 0) {
        status = dither->palette->vtbl->get_entries_float32(
            dither->palette, &float_view);
        if (SIXEL_FAILED(status) || float_view.entries == NULL ||
                float_view.entry_count != base_colors ||
                float_view.depth != (int)(3u * sizeof(float))) {
            sixel_allocator_free(dither->allocator, expanded);
            return SIXEL_BAD_INPUT;
        }
        /* init_entries invalidates the old float view. Preserve its typed
         * coordinates before appending the omitted slot; rebuilding from
         * compatibility bytes would lose both gamut and sub-byte precision.
         * Only the key's background hint starts in independent sRGB bytes. */
        memcpy(native_entries, float_view.entries,
            (size_t)base_colors * 3u * sizeof(float));
        for (channel = 0u; channel < 3u; ++channel) {
            key_source[channel] = bgcolor != NULL
                ? bgcolor[channel] / 255.0 : 0.0;
        }
        if (!sixel_color_convert(key_work, key_source,
                SIXEL_COLORSPACE_SRGB, working_colorspace)) {
            sixel_allocator_free(dither->allocator, expanded);
            return SIXEL_BAD_INPUT;
        }
        for (channel = 0u; channel < 3u; ++channel) {
            native_entries[key_index * 3u + channel] =
                (float)key_work[channel];
        }
    }

    entries_request.entries = expanded;
    entries_request.colors = base_colors + 1u;
    entries_request.depth = 3;
    status = dither->palette->vtbl->init_entries(dither->palette,
                                                 &entries_request);
    sixel_allocator_free(dither->allocator, expanded);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    float32_request.entries = NULL;
    float32_request.colors = 0u;
    float32_request.depth = 0;
    if (dither->use_rgb101_palette != 0) {
        float32_request.entries = native_entries;
        float32_request.colors = base_colors + 1u;
        float32_request.depth = (int)(3u * sizeof(float));
    }
    status = dither->palette->vtbl->init_entries_float32(dither->palette,
                                                       &float32_request);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    dither->ncolors = (int)(base_colors + 1u);
    dither->keycolor = (int)key_index;
    /*
     * The appended entry exists only to carry transparency.  Mark it so the
     * nearest-color lookup skips it; its RGB is black by default, and without
     * this every black or near-black pixel resolves to the key and is emitted
     * transparent, leaving the terminal showing whatever was there before.
     */
    dither->keycolor_reserved = 1;

    return SIXEL_OK;
}


/*
 * Palette construction owns any dither placed in its output slot until it
 * succeeds.  Clear the slot together with the final reference so synchronous
 * and asynchronous callers never observe a released object.
 */
static void
sixel_encoder_release_dither_output(sixel_dither_t **dither)
{
    if (dither == NULL || *dither == NULL) {
        return;
    }

    sixel_dither_unref(*dither);
    *dither = NULL;
}


/*
 * Validate a quantizer/binning combination without committing an effective
 * quantizer to the frame.  This preflight keeps known policy errors out of the
 * sampling fallback while preserving staged AUTO resolution until the palette
 * builder actually needs a concrete consumer.
 */
static SIXELSTATUS
sixel_encoder_select_palette_quantizer(
    sixel_encoder_t const *encoder,
    sixel_palette_frame_state_t const *state,
    sixel_palette_quantizer_selection_t *selection)
{
    SIXELSTATUS status;
    sixel_palette_quantizer_resolver_input_t quantizer_input;
    sixel_palette_quantizer_selection_t quantizer_selection;
    sixel_palette_binning_resolver_input_t binning_input;
    sixel_palette_binning_selection_t binning_selection;
    sixel_palette_binning_policy_t binning_policy;
    sixel_palette_policy_origin_t binning_origin;

    status = SIXEL_FALSE;
    memset(&quantizer_input, 0, sizeof(quantizer_input));
    memset(&quantizer_selection, 0, sizeof(quantizer_selection));
    memset(&binning_input, 0, sizeof(binning_input));
    memset(&binning_selection, 0, sizeof(binning_selection));
    binning_policy = SIXEL_PALETTE_BINNING_AUTO;
    binning_origin = SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT;
    if (encoder == NULL || state == NULL || selection == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_encoder_resolve_requested_binning(
        encoder, &binning_policy, &binning_origin);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (state->quantizer.phase != SIXEL_PALETTE_POLICY_UNRESOLVED ||
            state->binning.policy.phase !=
                SIXEL_PALETTE_POLICY_UNRESOLVED ||
            state->quantizer.requested != encoder->quantize_model ||
            state->binning.policy.requested != (int)binning_policy ||
            state->binning.policy.origin != binning_origin) {
        return SIXEL_LOGIC_ERROR;
    }
    quantizer_input.requested = encoder->quantize_model;
    quantizer_input.binning_requested = binning_policy;
    status = sixel_palette_quantizer_select(&quantizer_input,
                                            &quantizer_selection);
    if (SIXEL_FAILED(status)) {
        sixel_helper_set_additional_message(
            "cannot resolve the palette quantizer and binning policy.");
        return status;
    }

    if (binning_policy != SIXEL_PALETTE_BINNING_AUTO) {
        binning_input.requested = binning_policy;
        binning_input.source_point_count = 1u;
        if (binning_policy == SIXEL_PALETTE_BINNING_NONE) {
            binning_input.backend = SIXEL_PALETTE_BINNING_BACKEND_DIRECT;
        } else if (binning_policy == SIXEL_PALETTE_BINNING_EXACT) {
            binning_input.backend =
                SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE;
        } else {
            binning_input.bits_per_axis =
                encoder->quantize_model_kmeans_binbits;
            binning_input.grid_map =
                encoder->quantize_model_kmeans_mapping_mode ==
                    SIXEL_PALETTE_KMEANS_MAPPING_SRGB
                ? SIXEL_PALETTE_BINNING_GRID_SRGB
                : SIXEL_PALETTE_BINNING_GRID_UNIFORM;
            binning_input.backend =
                SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE;
            if (binning_policy == SIXEL_PALETTE_BINNING_SOFT) {
                binning_input.kernel =
                    SIXEL_PALETTE_BINNING_KERNEL_TRILINEAR;
            }
        }
        status = sixel_palette_binning_select(
            &binning_input,
            &quantizer_selection.capabilities,
            &binning_selection);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "palette binning policy is unsupported by the selected "
                "quantizer.");
            return status;
        }
    }

    *selection = quantizer_selection;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_resolve_direct_binning(
    sixel_palette_build_request_t const *request,
    sixel_palette_binning_state_t *binning,
    int quantize_model,
    size_t source_point_count)
{
    SIXELSTATUS status;
    sixel_palette_quantizer_capabilities_t capabilities;
    sixel_palette_binning_resolver_input_t input;
    sixel_palette_binning_selection_t selection;

    status = SIXEL_FALSE;
    memset(&capabilities, 0, sizeof(capabilities));
    memset(&input, 0, sizeof(input));
    memset(&selection, 0, sizeof(selection));
    if (request == NULL || binning == NULL || source_point_count == 0u ||
            binning->policy.phase != SIXEL_PALETTE_POLICY_UNRESOLVED) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_palette_quantizer_capabilities_get(
        quantize_model,
        &capabilities);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    input.requested = (sixel_palette_binning_policy_t)
        binning->policy.requested;
    if (quantize_model == SIXEL_QUANTIZE_MODEL_KCENTER) {
        input.bits_per_axis = request->quantize_model_kcenter_histbits;
        input.grid_map = SIXEL_PALETTE_BINNING_GRID_UNIFORM_256;
    } else {
        input.bits_per_axis = request->quantize_model_kmeans_binbits;
        input.grid_map = request->quantize_model_kmeans_mapping_mode ==
                SIXEL_PALETTE_KMEANS_MAPPING_SRGB
            ? SIXEL_PALETTE_BINNING_GRID_SRGB
            : SIXEL_PALETTE_BINNING_GRID_UNIFORM;
    }
    input.kernel = SIXEL_PALETTE_BINNING_KERNEL_TRILINEAR;
    input.backend = SIXEL_PALETTE_BINNING_BACKEND_COMPACT_SPARSE;
    input.source_point_count = source_point_count;
    status = sixel_palette_binning_select(&input,
                                          &capabilities,
                                          &selection);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    return sixel_palette_binning_resolve(binning,
                                         selection.effective,
                                         selection.bits_per_axis,
                                         selection.grid_map,
                                         selection.kernel,
                                         selection.backend,
                                         source_point_count,
                                         selection.reason);
}


/* File encoding normalizes omitted capacity before palette work; direct
 * frame/byte calls need the same default without changing the request.
 * Admission and omission-slot reservation must agree on that capacity. */
static int
sixel_encoder_palette_capacity(sixel_encoder_t const *encoder)
{
    return encoder->reqcolors == -1 ? SIXEL_PALETTE_MAX : encoder->reqcolors;
}

/* Retained RGB888 describes emitted RGB in the selected representation.
 * Compare in output coordinates, then return kept colors to the workspace.
 * Output identity belongs to the plane; workspace/precision changes do not
 * invalidate a compatible plane. RGB and HLS use their emitted-color model.
 * Generated palettes can reserve an omission key after history exists.
 * Fixed tables use a separate mask without consuming a palette entry.
 * Alternate transports retain their separate migration boundaries. */
static int
sixel_encoder_native_delta(sixel_encoder_t const *encoder)
{
    if ((encoder->output_colorspace != SIXEL_COLORSPACE_SRGB &&
         encoder->output_colorspace != SIXEL_COLORSPACE_SRGB_LINEAR &&
         encoder->output_colorspace != SIXEL_COLORSPACE_SMPTEC) ||
            (encoder->output_icc == NULL &&
             sixel_cdef_named_name(encoder->output_color_definition) == NULL) ||
            (encoder->palette_type != SIXEL_PALETTETYPE_AUTO &&
             encoder->palette_type != SIXEL_PALETTETYPE_RGB &&
             encoder->palette_type != SIXEL_PALETTETYPE_HLS) ||
            (encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT &&
             encoder->color_option != SIXEL_COLOR_OPTION_BUILTIN &&
             encoder->color_option != SIXEL_COLOR_OPTION_MAPFILE) ||
            (encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
             sixel_encoder_palette_capacity(encoder) < 2) ||
            encoder->ormode || encoder->fdrcs || encoder->fuse_macro ||
            encoder->macro_number >= 0 || encoder->output_is_png) {
        return 0;
    }
    /* GPU diffusion components solve in the RGB8 gamma space only. */
    if (sixel_encoder_diffuse_on_gpu(encoder)) {
        return 0;
    }
    switch (sixel_encoder_effective_diffuse(encoder)) {
    case SIXEL_DIFFUSE_AUTO:
    case SIXEL_DIFFUSE_NONE:
    case SIXEL_DIFFUSE_FS:
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
    case SIXEL_DIFFUSE_SIERRA3:
    case SIXEL_DIFFUSE_LSO2:
    case SIXEL_DIFFUSE_A_DITHER:
    case SIXEL_DIFFUSE_X_DITHER:
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return 1;
    default:
        return 0;
    }
}

/* The selected float pipeline keeps a separate RGB101 wire cache. Keep
 * this admission check shared with P3 validation. A restriction describes
 * the incompatible operation, not the precision request: P3 already
 * promotes the effective format to float, and --precision-policy=8bit
 * rejects P3 before reaching this check.
 * Ordinary sRGB callers inspect only whether a restriction exists. */
static char const *
sixel_encoder_rgb101_restriction(sixel_encoder_t const *encoder)
{
    sixel_palette_quantizer_resolver_input_t input;
    sixel_palette_quantizer_selection_t selection;
    sixel_palette_policy_origin_t origin;
    int quantize_model;
    int palette_type;
    int cover_mode;
    int gpu_blocks_native_palette;
#if defined(HAVE_METAL)
    int workspace_metal;
#endif

    /* AUTO emits RGB. Admission also runs before filename normalization
     * and through frame/byte APIs, so resolve it without mutating the request.
     * HLS shares native working values but rounds its own wire fields. */
    palette_type = encoder->palette_type == SIXEL_PALETTETYPE_AUTO
        ? SIXEL_PALETTETYPE_RGB : encoder->palette_type;
    /* Resolve this encoder's mode without consulting another operation's
     * temporary override. Native AUTO has no repair budget, so omitted and
     * explicit AUTO need no mode opt-in. An active budget uses the same soft
     * default, environment or encoder override as the repair consumer.
     * Mode spelling must not change native or byte-path admission. */
    cover_mode = SIXEL_PALETTE_COVER_MODE_SOFT;
    if (encoder->cover_policy_mode_override) {
        cover_mode = encoder->cover_policy_mode;
    } else {
        (void)sixel_option_resolve_registered_int_binding(
            SIXEL_OPTION_SCHEMA_COVER_POLICY, NULL,
            SIXEL_SUBOPTION_BINDING_ID_2(cover_policy_mode,
                cover_policy_mode_override), &cover_mode);
    }
    quantize_model = encoder->quantize_model;
    if (quantize_model == SIXEL_QUANTIZE_MODEL_AUTO) {
        /* Admission follows the same staged choice as palette construction:
         * AUTO can resolve to K-means when binning requires weighted points.
         * Do not rewrite the requested policy or commit frame state here. */
        input.requested = quantize_model;
        if (SIXEL_FAILED(sixel_encoder_resolve_requested_binning(
                encoder, &input.binning_requested, &origin)) ||
                SIXEL_FAILED(sixel_palette_quantizer_select(
                    &input, &selection))) {
            return "display-p3 could not resolve the palette quantizer.";
        }
        quantize_model = selection.effective;
    }
    /* These CPU spatial kernels consume the unrounded float palette and
     * propagate residuals without byte projection. Positional methods keep
     * their coordinate bias in the same extended lookup space. AUTO resolves
     * to Atkinson or FS. The byte GPU components require gamma RGB. */
    if (sixel_encoder_diffuse_on_gpu(encoder)) {
        return "display-p3 does not support this dither method.";
    }
    switch (sixel_encoder_effective_diffuse(encoder)) {
    case SIXEL_DIFFUSE_AUTO:
    case SIXEL_DIFFUSE_NONE:
    case SIXEL_DIFFUSE_FS:
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
    case SIXEL_DIFFUSE_SIERRA3:
    case SIXEL_DIFFUSE_LSO2:
    case SIXEL_DIFFUSE_A_DITHER:
    case SIXEL_DIFFUSE_X_DITHER:
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        break;
    default:
        return "display-p3 does not support this dither method.";
    }
    /* These float lookup classes retain native palette coordinates. AUTO
     * resolves to vptree, whose float implementation is an exact search. */
    switch (encoder->lut_policy) {
    case SIXEL_LUT_POLICY_NONE:
    case SIXEL_LUT_POLICY_AUTO:
    case SIXEL_LUT_POLICY_CERTLUT:
    case SIXEL_LUT_POLICY_5BIT:
    case SIXEL_LUT_POLICY_6BIT:
    case SIXEL_LUT_POLICY_VPTREE:
    case SIXEL_LUT_POLICY_RBC:
    case SIXEL_LUT_POLICY_MAHALANOBIS:
    case SIXEL_LUT_POLICY_DELAUNAY:
    case SIXEL_LUT_POLICY_ORDERED:
    case SIXEL_LUT_POLICY_GRIDLUT:
    case SIXEL_LUT_POLICY_BLOCKCULL:
    case SIXEL_LUT_POLICY_EYTZINGER:
    case SIXEL_LUT_POLICY_FHEDT:
        break;
    default:
        return "display-p3 does not support this lookup policy.";
    }
    /* DEC macros hex-wrap this same SIXEL writer and retain its RGB101
     * cache. They do not introduce another palette or coordinate domain. */
    /* Generated palettes and image maps share the supported solver families;
     * structured maps, built-in tables and monochrome endpoints skip
     * construction but retain the working palette. All resolved working
     * geometries support the extended transform. A zero snap approach is
     * identity and chooses the same precision path as NONE. */
    if (quantize_model != SIXEL_QUANTIZE_MODEL_KMEANS &&
            quantize_model != SIXEL_QUANTIZE_MODEL_KCENTER &&
            quantize_model != SIXEL_QUANTIZE_MODEL_KMEDOIDS &&
            quantize_model != SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        return "display-p3 does not support this palette quantizer.";
    }
    if (quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS &&
            encoder->quantize_model_kmeans_feedback_mode !=
                SIXEL_PALETTE_KMEANS_FEEDBACK_OFF) {
        return "display-p3 does not support K-means feedback.";
    }
    if (sixel_resolve_final_merge_mode(encoder->final_merge_mode) !=
                SIXEL_FINAL_MERGE_NONE &&
            sixel_resolve_final_merge_mode(encoder->final_merge_mode) !=
                SIXEL_FINAL_MERGE_WARD) {
        return "display-p3 does not support this final merge policy.";
    }
    if (encoder->color_option != SIXEL_COLOR_OPTION_MAPFILE &&
            encoder->color_option != SIXEL_COLOR_OPTION_BUILTIN &&
            encoder->color_option != SIXEL_COLOR_OPTION_MONOCHROME &&
            encoder->cover_policy != SIXEL_PALETTE_COVER_OFF &&
            encoder->cover_policy != SIXEL_PALETTE_COVER_AUTO &&
            cover_mode != SIXEL_PALETTE_COVER_MODE_SOFT &&
            cover_mode != SIXEL_PALETTE_COVER_MODE_HARD) {
        return "display-p3 does not support this cover mode.";
    }
    if (encoder->snap_policy != SIXEL_PALETTE_SNAP_POLICY_NONE &&
            encoder->snap_policy_approach_rate > 0.0) {
        if (encoder->output_color_definition ==
                SIXEL_PALETTE_OUTPUT_LEGACY &&
                (encoder->snap_policy_timing !=
                    SIXEL_PALETTE_SNAP_TIMING_ONCE ||
                 (encoder->cover_policy != SIXEL_PALETTE_COVER_OFF &&
                  encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT))) {
            return "native palette does not support this snap combination.";
        }
    }
    gpu_blocks_native_palette = sixel_encoder_gpu_apply_policy(encoder, 1) !=
        SIXEL_GPU_POLICY_OFF;
#if defined(HAVE_METAL)
    /* Native Metal plans admit unresolved defaults here. The palette size
     * and effective dither become known when the frame binds. */
    workspace_metal = sixel_encoder_workspace_metal_apply(encoder);
    if ((encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            ((encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32
              && encoder->working->space == SIXEL_COLORSPACE_SRGB) ||
             workspace_metal) &&
            encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
            encoder->output_colorspace == SIXEL_COLORSPACE_SRGB &&
            (workspace_metal ||
             sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                 encoder->method_for_diffuse)) &&
            (!encoder->sixdelta_enabled ||
             ((workspace_metal || sixel_gpu_retained_metal_float32_supports(
                  encoder->lut_policy, encoder->method_for_diffuse)) &&
              palette_type == SIXEL_PALETTETYPE_RGB &&
              encoder->output_icc == NULL && encoder->gamut_mapper == NULL &&
              encoder->output_gamut_diffusion ==
                  SIXEL_TARGET_COLOR_AIM_SOURCE &&
              encoder->output_gamut_samples ==
                  SIXEL_TARGET_COLOR_CLUSTER_SOURCE))) {
        gpu_blocks_native_palette = 0;
    }
#elif defined(HAVE_VULKAN)
    if (sixel_encoder_vulkan_fp32_apply(encoder))
        gpu_blocks_native_palette = 0;
#endif
    if (gpu_blocks_native_palette) {
        return "display-p3 does not support GPU encoding.";
    }
    if (palette_type != SIXEL_PALETTETYPE_RGB &&
            palette_type != SIXEL_PALETTETYPE_HLS) {
        return "display-p3 does not support this palette type.";
    }
    if (encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT &&
            encoder->color_option != SIXEL_COLOR_OPTION_MAPFILE &&
            encoder->color_option != SIXEL_COLOR_OPTION_BUILTIN &&
            encoder->color_option != SIXEL_COLOR_OPTION_MONOCHROME) {
        return "display-p3 does not support this palette source.";
    }
    if (encoder->ormode != 0 &&
            encoder->color_option == SIXEL_COLOR_OPTION_MONOCHROME) {
        return "display-p3 cannot combine OR output with monochrome.";
    }
    /* DRCS omits the ordinary P2 header. Admit opaque RGB bodies, not modes
     * requiring that header or incompatible outer envelopes. */
    if (encoder->fdrcs != 0 &&
            (encoder->ormode != 0 || encoder->fuse_macro != 0 ||
             encoder->macro_number >= 0 ||
             encoder->transparent_offset_left != 0 ||
             encoder->transparent_offset_top != 0 ||
             encoder->color_option == SIXEL_COLOR_OPTION_MONOCHROME)) {
        return "display-p3 DRCS cannot combine with OR, macros, offsets "
            "or monochrome.";
    }
    if (encoder->sixdelta_enabled != 0 &&
            !sixel_encoder_native_delta(encoder)) {
        return "display-p3 does not support this delta output combination.";
    }
    /* PNG snapshots decode ordinary SIXEL, not outer transports or OR
     * composition. Their destination must not change palette construction. */
    if (encoder->output_is_png != 0 &&
            (encoder->fuse_macro != 0 || encoder->macro_number >= 0 ||
             encoder->fdrcs != 0 || encoder->ormode != 0)) {
        return "display-p3 PNG snapshots cannot combine with macros, "
            "DRCS or OR output.";
    }
    return NULL;
}

/* Separate masks preserve RGB geometry. Generated palettes reserve a slot;
 * fixed tables keep every entry and carry the mask through body writing.
 * Packed alpha is separated before planner and palette work. */
static int
sixel_encoder_rgb101_alpha(sixel_encoder_t const *encoder,
                           sixel_frame_t *frame)
{
    /* P2=5 composes indices; DRCS suppresses P2 entirely. Neither path
     * establishes ordinary omission semantics for the receiver. Keep masks
     * outside native OR/DRCS; P3 rejects before output and legacy requests
     * retain their path. */
    if (encoder->ormode != 0 || encoder->fdrcs != 0) {
        return !sixel_encoder_frame_preserves_alpha_key(frame);
    }
    return !sixel_encoder_frame_preserves_alpha_key(frame) ||
        ((sixel_encoder_frame_has_transparent_mask(frame) ||
          sixel_encoder_pixelformat_has_alpha(
              sixel_frame_format(frame))) &&
         ((encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
           sixel_encoder_palette_capacity(encoder) > 1) ||
          encoder->color_option == SIXEL_COLOR_OPTION_MAPFILE ||
          encoder->color_option == SIXEL_COLOR_OPTION_BUILTIN ||
          encoder->color_option == SIXEL_COLOR_OPTION_MONOCHROME));
}

/* High-color owns destination samples, not a fixed working palette.
 * Bypassed quantizer, lookup, clustering, cover and diffusion choices must
 * not impose ordinary palette restrictions on packed-frame normalization
 * or P3 admission. Keep these two entry checks on the same output scope. */
static int
sixel_encoder_highcolor_options(sixel_encoder_t const *encoder)
{
    return encoder->gpu_policy == SIXEL_GPU_POLICY_OFF &&
        (encoder->palette_type == SIXEL_PALETTETYPE_AUTO ||
         encoder->palette_type == SIXEL_PALETTETYPE_RGB ||
         encoder->palette_type == SIXEL_PALETTETYPE_HLS) &&
        (encoder->snap_policy == SIXEL_PALETTE_SNAP_POLICY_NONE ||
         encoder->snap_policy_approach_rate <= 0.0) &&
        !encoder->sixdelta_enabled && !encoder->ormode &&
        /* Glyph bodies omit P2; offsets and other outer transports have
         * no established meaning in that envelope. */
        !(encoder->fdrcs &&
          (encoder->transparent_offset_left != 0 ||
           encoder->transparent_offset_top != 0 || encoder->fuse_macro ||
           encoder->macro_number >= 0)) &&
        /* Macros hex-wrap every high-color register definition and pass.
         * PNG readback expects ordinary SIXEL, not the outer definition. */
        !(encoder->output_is_png &&
          (encoder->fdrcs || encoder->fuse_macro ||
           encoder->macro_number >= 0));
}

/* Resolve packed storage only within the admitted frame/output scope. */
static int
sixel_encoder_unpack_alpha_candidate(sixel_encoder_t const *encoder,
                                      sixel_frame_t *frame)
{
    return sixel_encoder_pixelformat_has_alpha(
            sixel_frame_format(frame)) &&
        sixel_frame_get_colorspace(frame) == SIXEL_COLORSPACE_SRGB &&
        (encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR
            ? sixel_encoder_highcolor_options(encoder) &&
              (!encoder->fdrcs ||
               !sixel_encoder_frame_preserves_alpha_key(frame))
            : sixel_encoder_rgb101_restriction(encoder) == NULL &&
              sixel_encoder_rgb101_alpha(encoder, frame));
}

static int
sixel_encoder_rgb101_candidate(sixel_encoder_t const *encoder,
                                sixel_frame_t *frame)
{
    int format;

    format = sixel_frame_format(frame);
    /* Eligibility is separate from precision: an independently loaded map
     * may need float even when this source has sufficient RGB888 samples. */
    /* Working-palette precision is independent of the legacy output
     * definition, whether snap is active or not. Only the wire cache
     * applies -U; selecting linear/SMPTE-C must not restore byte projection
     * or bounded intermediate conversions in construction/application. */
    return (encoder->output_colorspace == SIXEL_COLORSPACE_SRGB ||
            encoder->output_colorspace == SIXEL_COLORSPACE_SRGB_LINEAR ||
            encoder->output_colorspace == SIXEL_COLORSPACE_SMPTEC) &&
        (format == SIXEL_PIXELFORMAT_RGB888 ||
         SIXEL_WORKFORMAT_IS_FLOAT32(format)) &&
        sixel_encoder_rgb101_alpha(encoder, frame) &&
        sixel_encoder_rgb101_restriction(encoder) == NULL;
}

static int
sixel_encoder_rgb101_frame(sixel_encoder_t const *encoder,
                            sixel_frame_t *frame)
{
    /* High-color prepares destination samples in the core. It has no
     * fixed working palette to finalize, even when its destination is P3. */
    if (encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR) {
        return 0;
    }
    if (encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY) {
        return 1;
    }
    /* 8bit applies the palette on bytes, so the native float palette is
     * not retained. Validation has rejected the named destinations above. */
    if (encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
            sixel_encoder_force_byte_apply(encoder)) {
        return 0;
    }
    /* A non-gamma clustering view already requires float arithmetic even
     * when the image stays RGB888 for gamma application. Retain its native
     * palette instead of returning through bytes. Fixed palettes bypass
     * clustering, so an unused -X choice must not promote them. */
    return (encoder->prefer_float32 || SIXEL_WORKFORMAT_IS_FLOAT32(
                sixel_frame_format(frame)) ||
            (encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
             sixel_encoder_cluster_space(encoder) != SIXEL_COLORSPACE_SRGB)) &&
        sixel_encoder_rgb101_candidate(encoder, frame);
}

/* Reject unconnected destination combinations before starting any output.
 * This CPU path owns native lookup and RGB frames with separated masks.
 * Its output definition never changes the meaning of frame coordinates. */
static SIXELSTATUS
sixel_encoder_validate_output_definition(sixel_encoder_t const *encoder)
{
    char const *restriction;
    char message[256];
    sixel_color_def_t *linear;

    if (encoder->working_icc != NULL && encoder->progressive_enabled) {
        sixel_helper_set_additional_message(
            "Progressive repair does not support ICC working coordinates.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->output_bpc &&
            encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT) {
        sixel_helper_set_additional_message(
            "ICC output bpc=1 requires float encoder precision.");
        return SIXEL_BAD_ARGUMENT;
    }

    /* 8bit applies the palette on gamma bytes. A float-only working space
     * would be discarded at that boundary, and a named destination needs
     * the extended palette coordinates that the bytes cannot hold. */
    if (encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT &&
            encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR) {
        if (encoder->working->space != SIXEL_COLORSPACE_SRGB) {
            sixel_helper_set_additional_message(
                "precision-policy=8bit requires the srgb working "
                "colorspace (-W srgb).");
            return SIXEL_BAD_ARGUMENT;
        }
        if (encoder->output_color_definition !=
                SIXEL_PALETTE_OUTPUT_LEGACY) {
            sixel_helper_set_additional_message(
                "precision-policy=8bit cannot be combined with a named "
                "-U destination.");
            return SIXEL_BAD_ARGUMENT;
        }
    }
    if (encoder->output_icc != NULL &&
            encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
            encoder->snap_policy != SIXEL_PALETTE_SNAP_POLICY_NONE &&
            encoder->snap_policy_approach_rate > 0.0) {
        linear = sixel_cdef_linearized(encoder->output_icc);
        if (linear == NULL) {
            sixel_helper_set_additional_message(
                "ICC palette snap requires a matrix/TRC RGB profile.");
            return SIXEL_BAD_ARGUMENT;
        }
        sixel_cdef_free(linear);
    }
    if (encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
            encoder->gamut_mapper == NULL) {
        return SIXEL_OK;
    }
    if (encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR) {
        if (sixel_encoder_highcolor_options(encoder)) {
            return SIXEL_OK;
        }
        sixel_helper_set_additional_message(
            "named-color high-color requires CPU RGB/HLS SIXEL "
            "(ordinary, macro, opaque DRCS or ordinary PNG snapshot), "
            "-W srgb|srgb-linear|oklab|lab-d65|din99d and inactive snap; "
            "delta, OR and macro/DRCS PNG snapshots are unsupported; "
            "DRCS excludes macros and offsets.");
        return SIXEL_BAD_ARGUMENT;
    }
    restriction = sixel_encoder_rgb101_restriction(encoder);
    if (restriction != NULL) {
        if (strncmp(restriction, "display-p3 ", 11) == 0) {
            snprintf(message, sizeof(message), "%s %s",
                encoder->output_icc != NULL ? "icc" :
                    (encoder->gamut_mapper != NULL ? "gamut mapping" :
                     sixel_cdef_named_name(encoder->output_color_definition)),
                restriction + 11);
            sixel_helper_set_additional_message(message);
        } else {
            sixel_helper_set_additional_message(restriction);
        }
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_validate_output_definition_frame(sixel_encoder_t const *encoder,
                                               sixel_frame_t *frame)
{
    int pixelformat;
    SIXELSTATUS status;

    status = sixel_encoder_validate_output_definition(encoder);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    pixelformat = sixel_frame_get_pixelformat(frame);
    /* A predictable forced-application error belongs before DCS creation.
     * Already indexed input and native GPU K-means keep their own paths. */
#if defined(HAVE_METAL)
    /* Native Delta normally permits CPU lookup with GPU color conversion.
     * FORCE must reject FHEDT options the workspace kernel cannot honor
     * before that mixed plan can pass an encode-based capability probe. */
    if (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE &&
            encoder->sixdelta_enabled &&
            encoder->prefer_float32 &&
            encoder->precision_requested != SIXEL_OPTION_PRECISION_8BIT &&
            encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
            encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR &&
            (pixelformat & (SIXEL_FORMATTYPE_PALETTE |
                            SIXEL_FORMATTYPE_GRAYSCALE)) == 0 &&
            !sixel_encoder_gpu_kmeans(encoder) &&
            sixel_gpu_retained_metal_float32_supports_workspace(
                encoder->working->space, SIXEL_LUT_POLICY_NONE,
                SIXEL_DIFFUSE_NONE) &&
            !sixel_encoder_workspace_metal_fhedt(encoder)) {
        sixel_helper_set_additional_message(
            "forced Metal FP32 Delta FHEDT requires resolution=64, "
            "refine=1, cache=0, dist2=0 and default working-space weights.");
        return SIXEL_FEATURE_ERROR;
    }
    /* The gamma FP32 kernels have no automatic lookup. This does not depend
     * on the image, so report it before a named output can be truncated. */
    if (encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32 &&
            encoder->working->space == SIXEL_COLORSPACE_SRGB &&
            encoder->working_icc == NULL &&
            encoder->lut_policy == SIXEL_LUT_POLICY_AUTO &&
            encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR &&
            sixel_encoder_gpu_apply_policy(encoder, 1) ==
                SIXEL_GPU_POLICY_FORCE &&
            (pixelformat & (SIXEL_FORMATTYPE_PALETTE |
                            SIXEL_FORMATTYPE_GRAYSCALE)) == 0) {
        sixel_helper_set_additional_message(
            "forced Metal FP32 sRGB palette application requires an "
            "explicit lookup policy.");
        return SIXEL_BAD_ARGUMENT;
    }
#endif
    /* Full frames hand every sample to the workspace kernel, which has no
     * transparency mask. Retained Delta applies its mask separately. */
    if (sixel_encoder_workspace_metal_apply(encoder) &&
            !encoder->sixdelta_enabled &&
            sixel_encoder_gpu_apply_policy(encoder, 1) ==
                SIXEL_GPU_POLICY_FORCE &&
            (sixel_encoder_frame_has_transparent_mask(frame) ||
             sixel_encoder_frame_preserves_alpha_key(frame))) {
        sixel_helper_set_additional_message(
            "forced Metal FP32 palette application requires opaque frames.");
        return SIXEL_BAD_INPUT;
    }
    if (!sixel_encoder_workspace_metal_apply(encoder) &&
            !sixel_encoder_vulkan_fp32_apply(encoder) &&
            sixel_encoder_gpu_apply_policy(encoder, 1) ==
                SIXEL_GPU_POLICY_FORCE &&
            encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR &&
            (pixelformat & (SIXEL_FORMATTYPE_PALETTE |
                            SIXEL_FORMATTYPE_GRAYSCALE)) == 0) {
        if (encoder->working_override != NULL &&
                encoder->working_override->space != SIXEL_COLORSPACE_SRGB) {
            sixel_helper_set_additional_message(
                "forced GPU palette application requires -W srgb.");
            return SIXEL_BAD_ARGUMENT;
        }
        if (encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
                encoder->clustering_override &&
                encoder->clustering_override->space != SIXEL_COLORSPACE_SRGB &&
                encoder->precision_requested != SIXEL_OPTION_PRECISION_8BIT) {
            sixel_helper_set_additional_message(
                "forced GPU palette application cannot use a native float "
                "palette from -X with automatic or float32 precision.");
            return SIXEL_BAD_ARGUMENT;
        }
    }
    if (encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY &&
            encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR) {
        if (encoder->fdrcs &&
                sixel_encoder_frame_preserves_alpha_key(frame)) {
            sixel_helper_set_additional_message(
                "named-color high-color DRCS requires opaque frames.");
            return SIXEL_BAD_INPUT;
        }
        if (sixel_frame_format(frame) == SIXEL_PIXELFORMAT_RGB888 ||
                SIXEL_WORKFORMAT_IS_FLOAT32(
                    sixel_frame_format(frame)) ||
                sixel_encoder_unpack_alpha_candidate(encoder, frame)) {
            return SIXEL_OK;
        }
        sixel_helper_set_additional_message(
            "named-color high-color requires RGB frames with optional "
            "separated masks, or gamma-coordinate packed alpha.");
        return SIXEL_BAD_INPUT;
    }
    if (encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY &&
            ((sixel_frame_format(frame) != SIXEL_PIXELFORMAT_RGB888 &&
              !SIXEL_WORKFORMAT_IS_FLOAT32(
                  sixel_frame_format(frame)) &&
              !(sixel_encoder_pixelformat_has_alpha(
                    sixel_frame_format(frame)) &&
                sixel_frame_get_colorspace(frame) == SIXEL_COLORSPACE_SRGB)) ||
             !sixel_encoder_rgb101_alpha(encoder, frame))) {
        sixel_helper_set_additional_message(
            "named-color output requires RGB or packed-alpha frames; "
            "preserved alpha "
            "requires a fixed palette or at least 2 generated slots; "
            "OR and DRCS output require opaque frames.");
        return SIXEL_BAD_INPUT;
    }
    return SIXEL_OK;
}

/* A fixed animation source is chosen once, before output transforms or
 * palette optimization. Derive each selected frame from this immutable
 * source, never from the previous frame's rounded or converted palette.
 * Image-map floats remain authoritative even for a byte source frame. */
static SIXELSTATUS
sixel_encoder_copy_fixed_palette(sixel_encoder_t *encoder,
                                  sixel_dither_t *source,
                                  int source_colorspace,
                                  int native,
                                  sixel_dither_t **result)
{
    SIXELSTATUS status;
    sixel_palette_entries_view_t bytes;
    sixel_palette_float32_entries_view_t floats;
    sixel_palette_float32_entries_request_t request;
    sixel_dither_t *copy;

    copy = NULL;
    status = source->palette->vtbl->get_entries(source->palette, &bytes);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = source->palette->vtbl->get_entries_float32(source->palette,
                                                       &floats);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_dither_new(&copy, source->ncolors, encoder->allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    sixel_dither_set_palette(copy, bytes.entries);
    copy->origcolors = source->origcolors;
    copy->quantize_model = source->quantize_model;
    copy->palette_snap_exact = source->palette_snap_exact;
    copy->optimized = source->optimized;
    copy->bodyonly = source->bodyonly;
    copy->keycolor = source->keycolor;
    copy->keycolor_reserved = source->keycolor_reserved;
    copy->indexed_palette_colors = source->indexed_palette_colors;
    copy->use_rgb101_palette = native;
    if (floats.entries != NULL) {
        memset(&request, 0, sizeof(request));
        request.entries = floats.entries;
        request.colors = floats.entry_count;
        request.depth = floats.depth;
        status = copy->palette->vtbl->init_entries_float32(copy->palette,
                                                           &request);
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_encoder_convert_palette_colorspace(copy->palette,
                source_colorspace, encoder->working->space, NULL);
        }
    } else if (source_colorspace == SIXEL_COLORSPACE_SRGB) {
        status = sixel_encoder_import_srgb_palette(encoder, copy, native);
    } else {
        status = sixel_encoder_convert_palette_colorspace(copy->palette,
            source_colorspace, encoder->working->space, NULL);
    }
    if (SIXEL_FAILED(status)) {
        sixel_dither_unref(copy);
        return status;
    }
    *result = copy;
    return SIXEL_OK;
}

/* Compact only construction samples, never the image used by dithering.
 * A hidden RGB value must not influence clusters or consume a color slot.
 * Empty coverage uses one deterministic black candidate; every output pixel
 * will still map to the separately reserved omission key. */
static SIXELSTATUS
sixel_encoder_visible_palette_pixels(sixel_frame_t *frame,
                                      sixel_allocator_t *allocator,
                                      unsigned char **pixels_out,
                                      int *count_out)
{
    sixel_frame_transparency_t transparency;
    unsigned char const *source;
    unsigned char *pixels;
    size_t total;
    size_t visible;
    size_t index;
    size_t offset;
    int depth;
    SIXELSTATUS status;

    *pixels_out = NULL;
    *count_out = 0;
    status = sixel_encoder_frame_get_transparency(frame, &transparency);
    if (SIXEL_FAILED(status) ||
            !sixel_encoder_frame_get_transparent_mask_pixels(frame, &total)) {
        return SIXEL_BAD_INPUT;
    }
    depth = sixel_helper_compute_depth(sixel_frame_format(frame));
    if (depth != (int)(3u * sizeof(float)) &&
            sixel_frame_format(frame) != SIXEL_PIXELFORMAT_RGB888) {
        return SIXEL_BAD_INPUT;
    }
    visible = 0u;
    for (index = 0u; index < total; ++index) {
        visible += transparency.transparent_mask[index] == 0u;
    }
    if (visible == 0u) {
        visible = 1u;
    }
    if (visible > INT_MAX || visible > UINT_MAX / (unsigned int)depth) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    pixels = sixel_allocator_malloc(allocator, visible * (size_t)depth);
    if (pixels == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    source = sixel_frame_get_pixels(frame);
    offset = 0u;
    for (index = 0u; index < total; ++index) {
        if (transparency.transparent_mask[index] == 0u) {
            memcpy(pixels + offset, source + index * (size_t)depth,
                (size_t)depth);
            offset += (size_t)depth;
        }
    }
    if (offset == 0u) {
        memset(pixels, 0, (size_t)depth);
    }
    *pixels_out = pixels;
    *count_out = (int)visible;
    return SIXEL_OK;
}

void
sixel_palette_build_request_free(sixel_palette_build_request_t *request)
{
    sixel_allocator_t *allocator;

    if (request == NULL) {
        return;
    }
    allocator = request->allocator;
    sixel_gamut_free(request->gamut_mapper);
    sixel_target_color_free(request->target_color);
    sixel_cdef_free(request->clustering_icc);
    sixel_cdef_free(request->linear_srgb);
    sixel_cdef_free(request->output_icc);
    sixel_allocator_free(allocator, request);
    sixel_allocator_unref(allocator);
}

SIXELSTATUS
sixel_palette_build_request_new(sixel_palette_build_request_t **out,
    sixel_encoder_t const *encoder, sixel_frame_t *frame,
    sixel_palette_frame_state_t const *state, int from_map_image,
    int consumer_pixelformat)
{
    sixel_palette_build_request_t *request;
    sixel_color_def_t const *cluster;
    SIXELSTATUS status;

    *out = NULL;
    request = sixel_allocator_calloc(encoder->allocator, 1, sizeof(*request));
    if (request == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    request->allocator = encoder->allocator;
    sixel_allocator_ref(request->allocator);
    request->initial_state = *state;
    request->delta_alpha_key = from_map_image ? 0
        : sixel_encoder_6delta_reserves_alpha_key_for(encoder, state);
    request->initial_state.delta_alpha_key = request->delta_alpha_key;
    request->from_map_image = from_map_image;
    request->source_alpha_key = sixel_encoder_frame_preserves_alpha_key(frame);
    request->shared_masked_kmeans = sixel_encoder_shared_masked_kmeans(encoder);
    request->configuration_revision = encoder->configuration_revision;
    request->capacity = sixel_encoder_palette_capacity(encoder);
    request->reserved_palette_count = encoder->reserved_palette_count;
    memcpy(request->reserved_palette, encoder->reserved_palette,
        sizeof(request->reserved_palette));
    request->native_palette = sixel_encoder_rgb101_frame(encoder, frame);
    request->native_candidate = sixel_encoder_rgb101_candidate(encoder, frame);
    request->consumer_pixelformat = consumer_pixelformat;
    request->working = encoder->working;
    request->icc_workspace = encoder->working_icc != NULL;
    request->clustering = sixel_encoder_cluster_geometry(encoder);
    cluster = encoder->clustering_override != NULL
        ? encoder->clustering_icc : encoder->working_icc;
    if (cluster != NULL) {
        request->linear_srgb = sixel_color_def_new_named("srgb-linear");
        request->clustering_icc = sixel_cdef_clone(cluster);
        if (!request->linear_srgb || !request->clustering_icc) {
            sixel_palette_build_request_free(request);
            return SIXEL_BAD_ALLOCATION;
        }
    }
    request->cover_policy = encoder->cover_policy;
    request->cover_policy_grow = encoder->cover_policy_grow;
    request->cover_policy_grow_override = encoder->cover_policy_grow_override;
    request->cover_policy_mode = encoder->cover_policy_mode;
    request->cover_policy_mode_override = encoder->cover_policy_mode_override;
    request->cover_policy_override = encoder->cover_policy_override;
    request->final_merge_mode = encoder->final_merge_mode;
    request->force_palette = encoder->force_palette;
    request->gpu_palette_threshold = encoder->gpu_palette_threshold;
    request->gpu_policy = encoder->gpu_policy;
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    /* The sRGB delta route keeps the reference palette geometry. For
     * ordinary sRGB encoding the staged solver can offload compact samples
     * independently of the palette application provider. */
    request->gpu_heckbert_samples = (request->clustering->space ==
            SIXEL_COLORSPACE_SRGB ? !encoder->sixdelta_enabled :
            (encoder->playback_attached ||
             sixel_encoder_workspace_metal_apply(encoder) ||
             sixel_encoder_vulkan_fp32_apply(encoder))) &&
        !request->from_map_image && !request->source_alpha_key &&
        encoder->prefer_float32 &&
        encoder->working_icc == NULL && request->clustering_icc == NULL &&
        (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD);
#endif
    request->gpu_apply_policy = sixel_encoder_gpu_apply_policy(encoder,
        request->native_palette);
    request->heckbert_cut = encoder->heckbert_cut;
    request->heckbert_cut_override = encoder->heckbert_cut_override;
    request->heckbert_order = encoder->heckbert_order;
    request->heckbert_order_override = encoder->heckbert_order_override;
    memcpy(request->heckbert_weights, encoder->heckbert_weights,
        sizeof(request->heckbert_weights));
    request->heckbert_weights_override = encoder->heckbert_weights_override;
    request->lut_policy = encoder->lut_policy;
    request->lut_policy_fhedt_first_touch =
        encoder->lut_policy_fhedt_first_touch;
    request->lut_policy_fhedt_first_touch_override =
        encoder->lut_policy_fhedt_first_touch_override;
    request->lut_policy_fhedt_refine = encoder->lut_policy_fhedt_refine;
    request->lut_policy_fhedt_refine_override =
        encoder->lut_policy_fhedt_refine_override;
    request->lut_policy_fhedt_resolution = encoder->lut_policy_fhedt_resolution;
    request->lut_policy_fhedt_resolution_override =
        encoder->lut_policy_fhedt_resolution_override;
    request->lut_policy_fhedt_shared = encoder->lut_policy_fhedt_shared;
    request->lut_policy_fhedt_shared_override =
        encoder->lut_policy_fhedt_shared_override;
    request->lut_policy_fhedt_tile_depth = encoder->lut_policy_fhedt_tile_depth;
    request->lut_policy_fhedt_tile_depth_override =
        encoder->lut_policy_fhedt_tile_depth_override;
    request->lut_policy_fhedt_tile_xy = encoder->lut_policy_fhedt_tile_xy;
    request->lut_policy_fhedt_tile_xy_override =
        encoder->lut_policy_fhedt_tile_xy_override;
    request->lut_policy_fhedt_use_cache = encoder->lut_policy_fhedt_use_cache;
    request->lut_policy_fhedt_use_cache_override =
        encoder->lut_policy_fhedt_use_cache_override;
    request->lut_policy_fhedt_use_dist2 = encoder->lut_policy_fhedt_use_dist2;
    request->lut_policy_fhedt_use_dist2_override =
        encoder->lut_policy_fhedt_use_dist2_override;
    memcpy(request->lut_policy_fhedt_weights, encoder->lut_policy_fhedt_weights,
        sizeof(request->lut_policy_fhedt_weights));
    request->lut_policy_fhedt_weights_override =
        encoder->lut_policy_fhedt_weights_override;
    request->lut_policy_override = encoder->lut_policy_override;
    request->lut_policy_packing = encoder->lut_policy_packing;
    request->lut_policy_packing_override = encoder->lut_policy_packing_override;
    request->lut_policy_shared_instance = encoder->lut_policy_shared_instance;
    request->lut_policy_shared_instance_override =
        encoder->lut_policy_shared_instance_override;
    request->merge_policy_channel_factor_l =
        encoder->merge_policy_channel_factor_l;
    request->merge_policy_channel_factor_l_override =
        encoder->merge_policy_channel_factor_l_override;
    request->merge_policy_lloyd = encoder->merge_policy_lloyd;
    request->merge_policy_lloyd_override = encoder->merge_policy_lloyd_override;
    request->merge_policy_override = encoder->merge_policy_override;
    request->merge_policy_oversplit = encoder->merge_policy_oversplit;
    request->merge_policy_oversplit_override =
        encoder->merge_policy_oversplit_override;
    request->method_for_diffuse = sixel_encoder_effective_diffuse(encoder);
    request->method_for_largest = encoder->method_for_largest;
    request->method_for_largest_override = encoder->method_for_largest_override;
    request->method_for_rep = encoder->method_for_rep;
    request->output_color_definition = encoder->output_color_definition;
    request->output_palette_type = encoder->palette_type;
    request->output_colorspace = encoder->output_colorspace;
    request->precision_requested = encoder->precision_requested;
    request->apply_8bit =
        encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
        sixel_encoder_force_byte_apply(encoder);
    request->prefer_float32 = encoder->prefer_float32;
    request->quality_mode = encoder->quality_mode;
    request->quantize_model = encoder->quantize_model;
    request->quantize_model_heckbert_profile =
        encoder->quantize_model_heckbert_profile;
    request->quantize_model_kcenter_algo = encoder->quantize_model_kcenter_algo;
    request->quantize_model_kcenter_algo_override =
        encoder->quantize_model_kcenter_algo_override;
    request->quantize_model_kcenter_auto_fft_threshold =
        encoder->quantize_model_kcenter_auto_fft_threshold;
    request->quantize_model_kcenter_auto_fft_threshold_override =
        encoder->quantize_model_kcenter_auto_fft_threshold_override;
    request->quantize_model_kcenter_auto_policy =
        encoder->quantize_model_kcenter_auto_policy;
    request->quantize_model_kcenter_auto_policy_override =
        encoder->quantize_model_kcenter_auto_policy_override;
    request->quantize_model_kcenter_budget_policy =
        encoder->quantize_model_kcenter_budget_policy;
    request->quantize_model_kcenter_budget_policy_override =
        encoder->quantize_model_kcenter_budget_policy_override;
    request->quantize_model_kcenter_budget_scale =
        encoder->quantize_model_kcenter_budget_scale;
    request->quantize_model_kcenter_budget_scale_override =
        encoder->quantize_model_kcenter_budget_scale_override;
    request->quantize_model_kcenter_candidate_policy =
        encoder->quantize_model_kcenter_candidate_policy;
    request->quantize_model_kcenter_candidate_policy_override =
        encoder->quantize_model_kcenter_candidate_policy_override;
    request->quantize_model_kcenter_histbits =
        encoder->quantize_model_kcenter_histbits;
    request->quantize_model_kcenter_histbits_override =
        encoder->quantize_model_kcenter_histbits_override;
    request->quantize_model_kcenter_init_seeds =
        encoder->quantize_model_kcenter_init_seeds;
    request->quantize_model_kcenter_init_seeds_override =
        encoder->quantize_model_kcenter_init_seeds_override;
    request->quantize_model_kcenter_iter = encoder->quantize_model_kcenter_iter;
    request->quantize_model_kcenter_iter_override =
        encoder->quantize_model_kcenter_iter_override;
    request->quantize_model_kcenter_point_budget =
        encoder->quantize_model_kcenter_point_budget;
    request->quantize_model_kcenter_point_budget_override =
        encoder->quantize_model_kcenter_point_budget_override;
    request->quantize_model_kcenter_profile =
        encoder->quantize_model_kcenter_profile;
    request->quantize_model_kcenter_profile_override =
        encoder->quantize_model_kcenter_profile_override;
    request->quantize_model_kcenter_prune_mass =
        encoder->quantize_model_kcenter_prune_mass;
    request->quantize_model_kcenter_prune_mass_override =
        encoder->quantize_model_kcenter_prune_mass_override;
    request->quantize_model_kcenter_rare_keep =
        encoder->quantize_model_kcenter_rare_keep;
    request->quantize_model_kcenter_rare_keep_override =
        encoder->quantize_model_kcenter_rare_keep_override;
    request->quantize_model_kcenter_restarts =
        encoder->quantize_model_kcenter_restarts;
    request->quantize_model_kcenter_restarts_override =
        encoder->quantize_model_kcenter_restarts_override;
    request->quantize_model_kcenter_seed = encoder->quantize_model_kcenter_seed;
    request->quantize_model_kcenter_seed_override =
        encoder->quantize_model_kcenter_seed_override;
    request->quantize_model_kcenter_space_policy =
        encoder->quantize_model_kcenter_space_policy;
    request->quantize_model_kcenter_space_policy_override =
        encoder->quantize_model_kcenter_space_policy_override;
    request->quantize_model_kcenter_swap_min_gain =
        encoder->quantize_model_kcenter_swap_min_gain;
    request->quantize_model_kcenter_swap_min_gain_override =
        encoder->quantize_model_kcenter_swap_min_gain_override;
    request->quantize_model_kcenter_swap_patience =
        encoder->quantize_model_kcenter_swap_patience;
    request->quantize_model_kcenter_swap_patience_override =
        encoder->quantize_model_kcenter_swap_patience_override;
    request->quantize_model_kcenter_swap_topk =
        encoder->quantize_model_kcenter_swap_topk;
    request->quantize_model_kcenter_swap_topk_override =
        encoder->quantize_model_kcenter_swap_topk_override;
    request->quantize_model_kcenter_swap_update =
        encoder->quantize_model_kcenter_swap_update;
    request->quantize_model_kcenter_swap_update_override =
        encoder->quantize_model_kcenter_swap_update_override;
    request->quantize_model_kmeans_backend =
        encoder->quantize_model_kmeans_backend;
    request->quantize_model_kmeans_backend_override =
        encoder->quantize_model_kmeans_backend_override;
    request->quantize_model_kmeans_binbits =
        encoder->quantize_model_kmeans_binbits;
    request->quantize_model_kmeans_binbits_override =
        encoder->quantize_model_kmeans_binbits_override;
    request->quantize_model_kmeans_feedback_interval =
        encoder->quantize_model_kmeans_feedback_interval;
    request->quantize_model_kmeans_feedback_interval_override =
        encoder->quantize_model_kmeans_feedback_interval_override;
    request->quantize_model_kmeans_feedback_mode =
        encoder->quantize_model_kmeans_feedback_mode;
    request->quantize_model_kmeans_feedback_override =
        encoder->quantize_model_kmeans_feedback_override;
    request->quantize_model_kmeans_feedback_slots =
        encoder->quantize_model_kmeans_feedback_slots;
    request->quantize_model_kmeans_feedback_slots_override =
        encoder->quantize_model_kmeans_feedback_slots_override;
    request->quantize_model_kmeans_init_override =
        encoder->quantize_model_kmeans_init_override;
    request->quantize_model_kmeans_init_type =
        encoder->quantize_model_kmeans_init_type;
    request->quantize_model_kmeans_iter = encoder->quantize_model_kmeans_iter;
    request->quantize_model_kmeans_iter_max =
        encoder->quantize_model_kmeans_iter_max;
    request->quantize_model_kmeans_iter_max_override =
        encoder->quantize_model_kmeans_iter_max_override;
    request->quantize_model_kmeans_iter_override =
        encoder->quantize_model_kmeans_iter_override;
    request->quantize_model_kmeans_mapping_mode =
        encoder->quantize_model_kmeans_mapping_mode;
    request->quantize_model_kmeans_mapping_override =
        encoder->quantize_model_kmeans_mapping_override;
    request->quantize_model_kmeans_miniter =
        encoder->quantize_model_kmeans_miniter;
    request->quantize_model_kmeans_miniter_override =
        encoder->quantize_model_kmeans_miniter_override;
    request->quantize_model_kmeans_polish_iter =
        encoder->quantize_model_kmeans_polish_iter;
    request->quantize_model_kmeans_polish_iter_override =
        encoder->quantize_model_kmeans_polish_iter_override;
    request->quantize_model_kmeans_prune_override =
        encoder->quantize_model_kmeans_prune_override;
    request->quantize_model_kmeans_prune_policy =
        encoder->quantize_model_kmeans_prune_policy;
    request->quantize_model_kmeans_restarts =
        encoder->quantize_model_kmeans_restarts;
    request->quantize_model_kmeans_restarts_override =
        encoder->quantize_model_kmeans_restarts_override;
    request->quantize_model_kmeans_seed = encoder->quantize_model_kmeans_seed;
    request->quantize_model_kmeans_seed_override =
        encoder->quantize_model_kmeans_seed_override;
    request->quantize_model_kmeans_softdist_mode =
        encoder->quantize_model_kmeans_softdist_mode;
    request->quantize_model_kmeans_softdist_override =
        encoder->quantize_model_kmeans_softdist_override;
    request->quantize_model_kmeans_threshold =
        encoder->quantize_model_kmeans_threshold;
    request->quantize_model_kmeans_threshold_override =
        encoder->quantize_model_kmeans_threshold_override;
    request->quantize_model_kmedoids_algo =
        encoder->quantize_model_kmedoids_algo;
    request->quantize_model_kmedoids_algo_override =
        encoder->quantize_model_kmedoids_algo_override;
    request->quantize_model_kmedoids_auction =
        encoder->quantize_model_kmedoids_auction;
    request->quantize_model_kmedoids_auction_override =
        encoder->quantize_model_kmedoids_auction_override;
    request->quantize_model_kmedoids_auction_shortlist =
        encoder->quantize_model_kmedoids_auction_shortlist;
    request->quantize_model_kmedoids_auction_shortlist_override =
        encoder->quantize_model_kmedoids_auction_shortlist_override;
    request->quantize_model_kmedoids_bandit_batch =
        encoder->quantize_model_kmedoids_bandit_batch;
    request->quantize_model_kmedoids_bandit_batch_override =
        encoder->quantize_model_kmedoids_bandit_batch_override;
    request->quantize_model_kmedoids_bandit_candidates =
        encoder->quantize_model_kmedoids_bandit_candidates;
    request->quantize_model_kmedoids_bandit_candidates_override =
        encoder->quantize_model_kmedoids_bandit_candidates_override;
    request->quantize_model_kmedoids_bandit_iter =
        encoder->quantize_model_kmedoids_bandit_iter;
    request->quantize_model_kmedoids_bandit_iter_override =
        encoder->quantize_model_kmedoids_bandit_iter_override;
    request->quantize_model_kmedoids_clara_sample =
        encoder->quantize_model_kmedoids_clara_sample;
    request->quantize_model_kmedoids_clara_sample_override =
        encoder->quantize_model_kmedoids_clara_sample_override;
    request->quantize_model_kmedoids_clara_trials =
        encoder->quantize_model_kmedoids_clara_trials;
    request->quantize_model_kmedoids_clara_trials_override =
        encoder->quantize_model_kmedoids_clara_trials_override;
    request->quantize_model_kmedoids_clarans_local =
        encoder->quantize_model_kmedoids_clarans_local;
    request->quantize_model_kmedoids_clarans_local_override =
        encoder->quantize_model_kmedoids_clarans_local_override;
    request->quantize_model_kmedoids_clarans_neighbors =
        encoder->quantize_model_kmedoids_clarans_neighbors;
    request->quantize_model_kmedoids_clarans_neighbors_override =
        encoder->quantize_model_kmedoids_clarans_neighbors_override;
    request->quantize_model_kmedoids_histbits =
        encoder->quantize_model_kmedoids_histbits;
    request->quantize_model_kmedoids_histbits_override =
        encoder->quantize_model_kmedoids_histbits_override;
    request->quantize_model_kmedoids_iter =
        encoder->quantize_model_kmedoids_iter;
    request->quantize_model_kmedoids_iter_override =
        encoder->quantize_model_kmedoids_iter_override;
    request->palette_range_strength = encoder->palette_range_strength;
    request->palette_range_strength_override =
        encoder->palette_range_strength_override;
    request->quantize_model_kmedoids_point_budget =
        encoder->quantize_model_kmedoids_point_budget;
    request->quantize_model_kmedoids_point_budget_override =
        encoder->quantize_model_kmedoids_point_budget_override;
    request->quantize_model_kmedoids_prune_mass =
        encoder->quantize_model_kmedoids_prune_mass;
    request->quantize_model_kmedoids_prune_mass_override =
        encoder->quantize_model_kmedoids_prune_mass_override;
    request->quantize_model_kmedoids_rare_keep =
        encoder->quantize_model_kmedoids_rare_keep;
    request->quantize_model_kmedoids_rare_keep_override =
        encoder->quantize_model_kmedoids_rare_keep_override;
    request->quantize_model_kmedoids_sample =
        encoder->quantize_model_kmedoids_sample;
    request->quantize_model_kmedoids_sample_override =
        encoder->quantize_model_kmedoids_sample_override;
    request->quantize_model_kmedoids_seed =
        encoder->quantize_model_kmedoids_seed;
    request->quantize_model_kmedoids_seed_override =
        encoder->quantize_model_kmedoids_seed_override;
    request->snap_policy = encoder->snap_policy;
    request->snap_policy_approach_rate = encoder->snap_policy_approach_rate;
    request->snap_policy_approach_rate_override =
        encoder->snap_policy_approach_rate_override;
    request->snap_policy_channel_factor_l =
        encoder->snap_policy_channel_factor_l;
    request->snap_policy_channel_factor_l_override =
        encoder->snap_policy_channel_factor_l_override;
    request->snap_policy_grid = encoder->snap_policy_grid;
    request->snap_policy_grid_override = encoder->snap_policy_grid_override;
    request->snap_policy_override = encoder->snap_policy_override;
    request->snap_policy_timing = encoder->snap_policy_timing;
    request->snap_policy_timing_override = encoder->snap_policy_timing_override;
    if (encoder->bgcolor != NULL) {
        memcpy(request->background, encoder->bgcolor, 3);
        request->bgcolor = request->background;
    }
    status = sixel_encoder_select_palette_quantizer(encoder, state,
                                                    &request->quantizer);
    if (SIXEL_SUCCEEDED(status) && encoder->output_icc != NULL) {
        request->output_icc = sixel_cdef_clone(encoder->output_icc);
        if (request->output_icc == NULL) {
            status = SIXEL_BAD_ALLOCATION;
        }
    }
    if (SIXEL_SUCCEEDED(status) && encoder->gamut_mapper != NULL) {
        status = sixel_gamut_clone(encoder->gamut_mapper,
                                   &request->gamut_mapper);
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_new_target_color(encoder,
                                                &request->target_color);
    }
    if (SIXEL_FAILED(status)) {
        sixel_palette_build_request_free(request);
        return status;
    }
    *out = request;
    return SIXEL_OK;
}

/* Reject incompatible settings before committing either the reserved colors
 * or a later option. Keep one generated slot and the delta omission slot. */
static SIXELSTATUS
sixel_encoder_validate_reserved_palette(sixel_encoder_t const *encoder,
                                         unsigned int count)
{
    unsigned int capacity;

    capacity = (unsigned int)sixel_encoder_palette_capacity(encoder);
    if (count == 0u) {
        return SIXEL_OK;
    }
    if (encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT ||
            count >= capacity ||
            (encoder->sixdelta_enabled && count + 1u >= capacity)) {
        sixel_helper_set_additional_message(
            "reserved colors require a generated palette with room for "
            "one image color and any omission key.");
        return SIXEL_BAD_ARGUMENT;
    }
    return SIXEL_OK;
}

/* Add a fixed prefix only after every solver/merge/cover/snap operation.
 * Preserve native video coordinates instead of rebuilding them from RGB8. */
static SIXELSTATUS
sixel_encoder_attach_reserved_palette(
    sixel_palette_build_request_t const *request, sixel_dither_t *dither)
{
    sixel_palette_entries_view_t bytes;
    sixel_palette_float32_entries_view_t floats;
    sixel_palette_entries_request_t byte_request;
    sixel_palette_float32_entries_request_t float_request;
    unsigned char entries[SIXEL_PALETTE_MAX * 3];
    float native[SIXEL_PALETTE_MAX * 3];
    double source[3], working[3];
    unsigned int count, total, i, c;
    int format;
    SIXELSTATUS status;

    count = request->reserved_palette_count;
    if (count == 0u) {
        return SIXEL_OK;
    }
    total = (unsigned int)dither->ncolors + count;
    if (dither->ncolors < 1 || total > SIXEL_PALETTE_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = dither->palette->vtbl->get_entries(dither->palette, &bytes);
    if (status != SIXEL_OK || bytes.entries == NULL || bytes.depth != 3) {
        return SIXEL_BAD_INPUT;
    }
    status = dither->palette->vtbl->get_entries_float32(dither->palette,
                                                       &floats);
    if (status != SIXEL_OK) {
        return status;
    }
    memcpy(entries + count * 3u, bytes.entries,
        (size_t)dither->ncolors * 3u);
    if (floats.entries != NULL) {
        if (floats.entry_count != (unsigned int)dither->ncolors ||
                floats.depth != 3 * (int)sizeof(float)) {
            return SIXEL_BAD_INPUT;
        }
        memcpy(native + count * 3u, floats.entries,
            (size_t)dither->ncolors * 3u * sizeof(float));
    }
    format = sixel_geometry_format(request->working, 1);
    for (i = 0u; i < count; ++i) {
        for (c = 0u; c < 3u; ++c) {
            source[c] = request->reserved_palette[i * 3u + c] / 255.0;
        }
        if (!sixel_color_convert(working, source, SIXEL_COLORSPACE_SRGB,
                                request->working->space)) {
            return SIXEL_BAD_INPUT;
        }
        for (c = 0u; c < 3u; ++c) {
            native[i * 3u + c] = (float)working[c];
            entries[i * 3u + c] = sixel_pixelformat_float_channel_to_byte(
                format, (int)c, native[i * 3u + c]);
        }
    }
    byte_request.entries = entries;
    byte_request.colors = total;
    byte_request.depth = 3;
    float_request.entries = floats.entries != NULL ? native : NULL;
    float_request.colors = floats.entries != NULL ? total : 0u;
    float_request.depth = floats.entries != NULL ? 3 * (int)sizeof(float) : 0;
    status = dither->palette->vtbl->init_entries(dither->palette,
                                                 &byte_request);
    if (status == SIXEL_OK) {
        status = dither->palette->vtbl->init_entries_float32(dither->palette,
                                                            &float_request);
    }
    if (status == SIXEL_OK) {
        dither->ncolors = (int)total;
        dither->reqcolors = request->capacity;
        sixel_dither_set_optimize_palette(dither, 0);
    }
    return status;
}

/* The builder reads only its owned request and private sample/state. */
static SIXELSTATUS
sixel_palette_request_build(sixel_palette_build_request_t const *request,
                            sixel_frame_t *frame, sixel_dither_t **dither,
                            sixel_palette_frame_state_t *palette_state,
                            sixel_timeline_logger_t *logger)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_filter_final_merge_config_t merge_config;
    sixel_palette_quantizer_selection_t quantizer_selection;
    sixel_timeline_logger_t *target_logger;
    sixel_frame_t *palette_frame;
    sixel_sample_stream_t source_samples;
    sixel_sample_stream_t palette_samples;
    sixel_filter_palette_colors_config_t colors_config;
    sixel_filter_t *colors_filter;

    unsigned char *palette_pixels;
    unsigned char *visible_pixels;
    sixel_frame_transparency_t transparency;
    unsigned char *icc_pixels;
    sixel_palette_icc_samples_t shared_icc;
    int shared_icc_samples;
    int shared_icc_source_space;
    int cover_scope;
    int palette_pixelformat;
    int palette_target_pixelformat;
    int clustering_colorspace;
    int working_colorspace;
    int prefer_float32;
    int source_alpha_key;
    int reserve_alpha_key;
    sixel_target_color_axes_t target_axes;
    int cluster_target;
    int palette_reqcolors;
    int quantize_override_lock_acquired;
    int effective_quantize_model;
    int effective_method_for_largest;
    int effective_final_merge_mode;
    int effective_merge_oversplit_override;
    double effective_merge_oversplit;
    int effective_merge_lloyd_override;
    unsigned int effective_merge_lloyd;
    int effective_lut_policy;
    int effective_lut_policy_override;
    int palette_width;
    int palette_height;
    unsigned int icc_score_end;
    size_t source_point_count;
    size_t icc_size;
    double icc_started;
    int trace_icc;
    sixel_filter_t *merge_filter;
    sixel_palette_cover_options_t cover_options;
    sixel_palette_snap_options_t snap_options;
    sixel_palette_binning_policy_t requested_binning;
    sixel_palette_policy_origin_t binning_origin;
    sixel_palette_build_attempt_t build_attempt;
    sixel_palette_policy_resolution_t quantizer_attempt;

    target_logger = logger;
    quantizer_selection = request->quantizer;
    palette_frame = frame;
    sixel_sample_stream_init(&source_samples);
    sixel_sample_stream_init(&palette_samples);
    memset(&colors_config, 0, sizeof(colors_config));
    colors_filter = NULL;

    palette_pixels = NULL;
    visible_pixels = NULL;
    icc_pixels = NULL;
    cover_scope = 0;
    palette_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    palette_target_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    clustering_colorspace = SIXEL_COLORSPACE_SRGB;
    working_colorspace = SIXEL_COLORSPACE_SRGB;
    prefer_float32 = 0;
    reserve_alpha_key = 0;
    palette_reqcolors = 0;
    quantize_override_lock_acquired = 0;
    effective_quantize_model = SIXEL_QUANTIZE_MODEL_AUTO;
    effective_method_for_largest = SIXEL_LARGE_AUTO;
    effective_final_merge_mode = SIXEL_FINAL_MERGE_AUTO;
    effective_merge_oversplit_override = 0;
    effective_merge_oversplit = 1.81;
    effective_merge_lloyd_override = 0;
    effective_merge_lloyd = 3u;
    effective_lut_policy = SIXEL_LUT_POLICY_AUTO;
    effective_lut_policy_override = 0;
    palette_width = 0;
    palette_height = 0;
    source_point_count = 0u;
    merge_filter = NULL;
    requested_binning = SIXEL_PALETTE_BINNING_AUTO;
    binning_origin = SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT;
    memset(&build_attempt, 0, sizeof(build_attempt));
    sixel_palette_binning_state_init(
        &build_attempt.binning,
        SIXEL_PALETTE_BINNING_AUTO,
        SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT);
    build_attempt.quantize_model = SIXEL_QUANTIZE_MODEL_AUTO;
    sixel_palette_policy_resolution_init(
        &quantizer_attempt,
        SIXEL_QUANTIZE_MODEL_AUTO,
        SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT);
    *dither = NULL;
    if (palette_state->quantizer.phase !=
            SIXEL_PALETTE_POLICY_UNRESOLVED ||
            palette_state->binning.policy.phase !=
                SIXEL_PALETTE_POLICY_UNRESOLVED) {
        status = SIXEL_LOGIC_ERROR;
        goto end;
    }
    quantizer_selection = request->quantizer;
    effective_quantize_model = quantizer_selection.effective;
    /* Validate only when a palette is constructed. Fixed palettes and reuse
     * have no representative-selection stage and intentionally bypass -s. */
    if (request->method_for_rep != SIXEL_REP_AUTO &&
            effective_quantize_model != SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        sixel_helper_set_additional_message(
            "-s/--select-color requires heckbert; use -s auto with "
            "kmeans, medoids or center.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    requested_binning = (sixel_palette_binning_policy_t)
        palette_state->binning.policy.requested;
    binning_origin = palette_state->binning.policy.origin;
    sixel_palette_binning_state_init(&build_attempt.binning,
                                     requested_binning,
                                     binning_origin);
    quantizer_attempt = palette_state->quantizer;
    sixel_trace_topic_message(
        "palette_contract",
        "LSXBIN1|requested=%s|origin=%s|quantizer_requested=%d|"
        "quantizer_effective=%d|phase=quantizer",
        sixel_palette_binning_policy_name(requested_binning),
        sixel_palette_policy_origin_name(binning_origin),
        request->quantize_model,
        effective_quantize_model);
    palette_reqcolors = request->capacity;
    source_alpha_key = sixel_encoder_frame_preserves_alpha_key(frame);
    reserve_alpha_key = palette_reqcolors > 1 &&
        (source_alpha_key ||
         (!request->from_map_image && request->delta_alpha_key));
    if (reserve_alpha_key) {
        --palette_reqcolors;
    }
    /* Cover repairs real colors before the omission key is appended. Carry
     * its capacity separately from the quantizer's requested color count:
     * opted-in growth may exceed that request, but not consume this slot. */
    palette_reqcolors -= (int)request->reserved_palette_count;
    if (palette_reqcolors < 1) {
        sixel_helper_set_additional_message(
            "reserved palette leaves no generated color slot.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    build_attempt.reserved_colors = request->reserved_palette_count +
        (reserve_alpha_key ? 1u : 0u);
    effective_method_for_largest = SIXEL_LARGE_NORM;
    if (effective_quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT) {
        /*
         * Largest-axis selection only applies to the Heckbert median-cut
         * palette builder.
         */
        effective_method_for_largest = request->method_for_largest;
    }
    effective_final_merge_mode = request->final_merge_mode;
    effective_merge_oversplit_override
        = request->merge_policy_oversplit_override;
    effective_merge_oversplit = request->merge_policy_oversplit;
    effective_merge_lloyd_override
        = request->merge_policy_lloyd_override;
    effective_merge_lloyd = request->merge_policy_lloyd;
    effective_lut_policy = request->lut_policy;
    effective_lut_policy_override = request->lut_policy_override;
    if (effective_quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT
            && request->quantize_model_heckbert_profile
                == SIXEL_HECKBERT_PROFILE_QUALITY
            && effective_merge_oversplit_override == 0
            && effective_final_merge_mode == SIXEL_FINAL_MERGE_WARD) {
        effective_merge_oversplit =
            sixel_encoder_heckbert_quality_oversplit_factor(palette_reqcolors);
        effective_merge_oversplit_override = 1;
        if (effective_merge_lloyd_override == 0) {
            /*
             * Keep profile=quality defaults effective without changing CLI
             * precedence: explicit merge_lloyd still wins.
             */
            effective_merge_lloyd = 2u;
            effective_merge_lloyd_override = 1;
        }
    }
    if (effective_quantize_model == SIXEL_QUANTIZE_MODEL_MEDIANCUT
            && request->quantize_model_heckbert_profile
                == SIXEL_HECKBERT_PROFILE_SPEED
            && effective_lut_policy_override == 0
            && request->merge_policy_override == 0
            && request->method_for_largest_override == 0
            && effective_lut_policy == SIXEL_LUT_POLICY_AUTO) {
        /*
         * Keep speed profile internal and compatible: when lookup policy is not
         * explicitly pinned by user/env, use the lighter 5bit histogram bins.
         */
        effective_lut_policy = SIXEL_LUT_POLICY_5BIT;
    }

    status = sixel_dither_new(dither, palette_reqcolors, request->allocator);
    if (SIXEL_FAILED(status) || *dither == NULL) {
        if (SIXEL_SUCCEEDED(status)) {
            status = SIXEL_BAD_ALLOCATION;
        }
        goto end;
    }
    (*dither)->use_rgb101_palette =
        request->native_palette;
    if (reserve_alpha_key) {
        /*
         * Signal dither_initialize() to keep alpha-bearing input so palette
         * generation can ignore fully transparent pixels.
         */
        sixel_dither_set_transparent(*dither, 0);
        sixel_dither_set_transparent_bgcolor_hint(*dither,
                                                  request->bgcolor);
    } else {
        sixel_dither_clear_transparent_bgcolor_hint(*dither);
    }

    clustering_colorspace = request->clustering->space;
    working_colorspace = request->working->space;
    /* The clustering view must preserve precision retained by the planner,
     * including CMS output when the base preference is auto or 8bit. */
    prefer_float32 = request->prefer_float32 ||
        SIXEL_WORKFORMAT_IS_FLOAT32(sixel_frame_format(frame));
    /* A delta-only key marks omissions, not source transparency. A
     * profiled RGB sample still needs definition-aware conversion before
     * the palette can use ordinary clustering and working coordinates. */
    if (!request->clustering_icc && reserve_alpha_key &&
            !(*dither)->use_rgb101_palette &&
            (source_alpha_key || sixel_frame_get_colorspace(frame) !=
                SIXEL_FRAME_COLORSPACE_PROFILE_RGB)) {
        clustering_colorspace = sixel_frame_get_colorspace(frame);
        palette_target_pixelformat = sixel_frame_format(frame);
    } else {
        palette_target_pixelformat =
            sixel_geometry_format(request->clustering, prefer_float32);
    }
    /* A fixed map image defines its palette; it has no samples to retarget.
     * Bounded gamma bytes are their own targets for an identical -U. */
    sixel_target_color_get_axes(request->target_color, &target_axes);
    cluster_target = request->target_color != NULL &&
        target_axes.cluster == SIXEL_TARGET_COLOR_CLUSTER_GAMUT &&
        !request->from_map_image;
    if (cluster_target &&
            !SIXEL_WORKFORMAT_IS_FLOAT32(palette_target_pixelformat) &&
            request->clustering_icc == NULL &&
            clustering_colorspace == SIXEL_COLORSPACE_SRGB &&
            sixel_target_color_is_identity(request->target_color,
                                           SIXEL_COLORSPACE_SRGB)) {
        cluster_target = 0;
    }
    if (cluster_target &&
            !SIXEL_WORKFORMAT_IS_FLOAT32(palette_target_pixelformat) &&
            (request->clustering_icc || !reserve_alpha_key ||
             (*dither)->use_rgb101_palette)) {
        /* Targets can leave the byte cube of an encoded geometry. */
        palette_target_pixelformat =
            sixel_geometry_format(request->clustering, 1);
    }

    shared_icc_source_space = sixel_frame_get_colorspace(frame);
    shared_icc_samples = request->clustering_icc != NULL &&
        request->shared_masked_kmeans && reserve_alpha_key &&
        !request->from_map_image &&
        effective_quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS &&
        requested_binning == SIXEL_PALETTE_BINNING_SOFT && !cluster_target &&
        clustering_colorspace == SIXEL_COLORSPACE_SRGB_LINEAR &&
        ((sixel_frame_format(frame) == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
          shared_icc_source_space == SIXEL_COLORSPACE_SRGB) ||
         (sixel_frame_format(frame) == SIXEL_PIXELFORMAT_LINEARRGBFLOAT32 &&
          shared_icc_source_space == SIXEL_COLORSPACE_SRGB_LINEAR)) &&
        sixel_encoder_frame_has_transparent_mask(frame) &&
        sixel_encoder_can_share_samples(frame, sixel_frame_get_pixels(frame));
    colors_config.target_layout =
        SIXEL_WORKFORMAT_IS_FLOAT32(palette_target_pixelformat)
        ? SIXEL_PIXELFORMAT_RGBFLOAT32 : palette_target_pixelformat;
    colors_config.target_colorspace = clustering_colorspace;
    colors_config.convert = !shared_icc_samples &&
        (sixel_frame_format(frame) != palette_target_pixelformat ||
         sixel_frame_get_colorspace(frame) != clustering_colorspace);
    colors_config.copy_payload =
        (request->clustering_icc != NULL && !shared_icc_samples) ||
        cluster_target ||
        (request->gamut_mapper != NULL &&
         (!reserve_alpha_key || (*dither)->use_rgb101_palette));
    /* Collect only stable RGB populations here. Alpha adaptation, gamut
     * mapping and solver fallbacks can change the retained coordinates;
     * their adapters request fresh observations after those operations. */
    colors_config.collect_statistics = request->clustering_icc == NULL &&
        requested_binning == SIXEL_PALETTE_BINNING_AUTO &&
        (request->palette_range_strength_override
            ? request->palette_range_strength != 0u
            : sixel_palette_bin_range_get_strength() != 0u) &&
        request->gamut_mapper == NULL && !cluster_target &&
        !reserve_alpha_key &&
        sixel_frame_format(frame) != SIXEL_PIXELFORMAT_RGBA8888 &&
        (effective_quantize_model != SIXEL_QUANTIZE_MODEL_MEDIANCUT ||
         (!SIXEL_WORKFORMAT_IS_FLOAT32(palette_target_pixelformat) &&
          effective_lut_policy == SIXEL_LUT_POLICY_AUTO));
    if (colors_config.convert || colors_config.copy_payload ||
            colors_config.collect_statistics) {
        status = sixel_sample_stream_bind_borrowed(&source_samples, frame,
            palette_state->sampling.effective ==
                SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID
                ? SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID
                : SIXEL_PALETTE_SAMPLING_FULL_FRAME,
            palette_state->sampling_source ==
                SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME
                ? SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME
                : SIXEL_PALETTE_SAMPLING_SOURCE_PREPROCESSED_FRAME);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_filter_factory_create_palette_colors(&colors_config,
            &colors_filter);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        sixel_filter_bind_sample_input(colors_filter, &source_samples);
        sixel_filter_bind_sample_output(colors_filter, &palette_samples,
            palette_target_pixelformat, clustering_colorspace);
        status = sixel_filter_run(colors_filter, request->allocator, logger);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        palette_frame = palette_samples.frame;
    }

    /* A map image defines the immutable fixed-palette source. Map only
     * its application copy after the caller selects the destination. */
    if (!request->from_map_image) {
        /* The target evaluator owns its own copy of the gamut mapper. */
        status = cluster_target
            ? sixel_encoder_map_target_samples(request->target_color,
                                               palette_frame,
                                               request->allocator)
            : sixel_encoder_map_gamut(request->gamut_mapper, palette_frame);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    sixel_palette_request_lookup_options(request, *dither);
    sixel_dither_set_lut_policy_with_override(
        *dither,
        effective_lut_policy,
        effective_lut_policy_override);
    (*dither)->gpu_policy = request->gpu_policy;
    (*dither)->gpu_palette_threshold = request->gpu_palette_threshold;
    memset(&merge_config, 0, sizeof(merge_config));
    merge_config.dither = *dither;
    merge_config.final_merge_mode = effective_final_merge_mode;
    status = sixel_filter_factory_create_by_kind(
        SIXEL_FILTER_KIND_FINAL_MERGE,
        &merge_config,
        &merge_filter);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_filter_run(merge_filter,
                                  request->allocator,
                                  target_logger);
    }
    sixel_filter_free(merge_filter);
    merge_filter = NULL;
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    (*dither)->quantize_model = effective_quantize_model;

    palette_pixels = sixel_frame_get_pixels(palette_frame);
    palette_pixelformat = shared_icc_samples ? palette_target_pixelformat
        : sixel_frame_format(palette_frame);
    /* Finish fallible sample preparation before installing temporary
     * quantizer overrides. Allocation failure must not leave them active. */
    palette_width = sixel_frame_get_width(palette_frame);
    palette_height = sixel_frame_get_height(palette_frame);
    if (palette_width <= 0 || palette_height <= 0 ||
            (size_t)palette_width > SIZE_MAX / (size_t)palette_height) {
        status = SIXEL_BAD_INTEGER_OVERFLOW;
        goto end;
    }
    /* Native construction and newly separated byte input share visible-only
     * candidates. Excluded legacy paths retain their existing preparation. */
    if (reserve_alpha_key &&
            sixel_encoder_frame_has_transparent_mask(palette_frame) &&
            (request->clustering_icc != NULL || (*dither)->use_rgb101_palette ||
             (palette_pixelformat == SIXEL_PIXELFORMAT_RGB888 &&
              request->native_candidate))) {
        if (request->shared_masked_kmeans &&
                (palette_pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 ||
                 palette_pixelformat == SIXEL_PIXELFORMAT_LINEARRGBFLOAT32) &&
                effective_quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS &&
                requested_binning == SIXEL_PALETTE_BINNING_SOFT &&
                sixel_encoder_can_share_samples(palette_frame,
                    palette_pixels)) {
            status = sixel_encoder_frame_get_transparency(palette_frame,
                                                          &transparency);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            build_attempt.construction_mask = transparency.transparent_mask;
            if (shared_icc_samples) {
                /* Bounds and bins transform only visible samples; native
                 * cover reads the original shared frame in the same order. */
                shared_icc.source = request->linear_srgb;
                shared_icc.destination = request->clustering_icc;
                shared_icc.linearize =
                    shared_icc_source_space == SIXEL_COLORSPACE_SRGB;
                build_attempt.construction_icc = &shared_icc;
                sixel_trace_topic_message("palette_contract",
                    "LSXICC1|stage=clustering-samples|input=shared-masked");
            }
        } else {
            status = sixel_encoder_visible_palette_pixels(palette_frame,
                request->allocator, &visible_pixels, &palette_width);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            palette_pixels = visible_pixels;
            palette_height = 1;
        }
    }
    source_point_count =
        (size_t)palette_width * (size_t)palette_height;
    if (effective_quantize_model == SIXEL_QUANTIZE_MODEL_KMEANS) {
        build_attempt.binning = palette_state->binning;
    } else {
        status = sixel_encoder_resolve_direct_binning(
            request,
            &build_attempt.binning,
            effective_quantize_model,
            source_point_count);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    quantize_override_lock_acquired =
        sixel_encoder_quantize_override_lock_acquire();
    /* Fixed palettes bypass cover, including an image map's internal
     * construction. Do not let AUTO insert or move supplied colors. */
    cover_options.policy_override = request->from_map_image ||
        request->cover_policy_override;
    cover_options.policy = request->from_map_image
        ? SIXEL_PALETTE_COVER_OFF : request->cover_policy;
    cover_options.grow_override = request->cover_policy_grow_override;
    cover_options.grow = request->cover_policy_grow;
    cover_options.mode_override = request->cover_policy_mode_override;
    cover_options.mode = request->cover_policy_mode;
    sixel_set_palette_cover_override(
        cover_options.policy_override || cover_options.grow_override ||
            cover_options.mode_override,
        &cover_options);
    cover_scope = 1;
    if (request->clustering_icc != NULL && request->native_palette &&
            sixel_palette_cover_float_budget(sixel_palette_cover_policy(),
                                             1u) != 0u) {
        build_attempt.cover_icc = request->clustering_icc;
        build_attempt.cover_linear = request->linear_srgb;
        if (!shared_icc_samples &&
                sixel_palette_cover_mode() == SIXEL_PALETTE_COVER_MODE_SOFT) {
            /* Retain exact source colors and their coverage before
             * converting the solver's private sample copy. */
            if (source_point_count > SIZE_MAX / (3u * sizeof(float))) {
                status = SIXEL_BAD_INTEGER_OVERFLOW;
                goto end;
            }
            icc_size = source_point_count * 3u * sizeof(float);
            icc_pixels = sixel_allocator_malloc(request->allocator, icc_size);
            if (icc_pixels == NULL) {
                status = SIXEL_BAD_ALLOCATION;
                goto end;
            }
            memcpy(icc_pixels, palette_pixels, icc_size);
            build_attempt.cover_samples = (float const *)palette_pixels;
            palette_pixels = icc_pixels;
        }
    }
    if (request->clustering_icc != NULL && !shared_icc_samples) {
        trace_icc = sixel_trace_topic_is_enabled("palette_contract");
        icc_started = trace_icc ? sixel_timer_now() : 0.0;
        status = sixel_palette_convert_icc_rgbf32((float *)palette_pixels,
            source_point_count, request->linear_srgb,
            request->clustering_icc);
        if (trace_icc) {
            sixel_trace_topic_message("palette_contract",
                "LSXICC1|stage=clustering-samples|points=%" SIXEL_PRI_SIZE
                "|ms=%.3f",
                SIXEL_PRINTF_SIZE((size_t)palette_width * palette_height),
                (sixel_timer_now() - icc_started) * 1000.0);
        }
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    sixel_set_kmeans_backend_override(
        request->quantize_model_kmeans_backend_override,
        (sixel_kmeans_backend)request->quantize_model_kmeans_backend);
    sixel_set_kmeans_init_type_override(
        request->quantize_model_kmeans_init_override,
        (sixel_kmeans_init_type)request->quantize_model_kmeans_init_type);
    sixel_set_kmeans_threshold_override(
        request->quantize_model_kmeans_threshold_override,
        request->quantize_model_kmeans_threshold);
    sixel_set_kmeans_binbits_override(
        request->quantize_model_kmeans_binbits_override,
        request->quantize_model_kmeans_binbits);
    sixel_set_kmeans_mapping_mode_override(
        request->quantize_model_kmeans_mapping_override,
        (sixel_kmeans_mapping_mode)
            request->quantize_model_kmeans_mapping_mode);
    sixel_set_kmeans_softdist_mode_override(
        request->quantize_model_kmeans_softdist_override,
        (sixel_kmeans_softdist_mode)
            request->quantize_model_kmeans_softdist_mode);
    sixel_set_kmeans_feedback_mode_override(
        request->quantize_model_kmeans_feedback_override,
        (sixel_kmeans_feedback_mode)
            request->quantize_model_kmeans_feedback_mode);
    sixel_set_kmeans_prune_policy_override(
        request->quantize_model_kmeans_prune_override,
        (sixel_kmeans_prune_policy)
            request->quantize_model_kmeans_prune_policy);
    sixel_set_kmeans_seed_override(
        request->quantize_model_kmeans_seed_override,
        (uint32_t)request->quantize_model_kmeans_seed);
    sixel_set_kmeans_restarts_override(
        request->quantize_model_kmeans_restarts_override,
        request->quantize_model_kmeans_restarts);
    sixel_set_kmeans_iter_override(
        request->quantize_model_kmeans_iter_override,
        request->quantize_model_kmeans_iter);
    sixel_set_kmeans_iter_max_override(
        request->quantize_model_kmeans_iter_max_override,
        request->quantize_model_kmeans_iter_max);
    sixel_set_kmeans_miniter_override(
        request->quantize_model_kmeans_miniter_override,
        request->quantize_model_kmeans_miniter);
    sixel_set_kmeans_polish_iter_override(
        request->quantize_model_kmeans_polish_iter_override,
        request->quantize_model_kmeans_polish_iter);
    sixel_set_kmeans_feedback_slots_override(
        request->quantize_model_kmeans_feedback_slots_override,
        request->quantize_model_kmeans_feedback_slots);
    sixel_set_kmeans_feedback_interval_override(
        request->quantize_model_kmeans_feedback_interval_override,
        request->quantize_model_kmeans_feedback_interval);
    sixel_set_final_merge_target_factor_override(
        effective_merge_oversplit_override,
        effective_merge_oversplit);
    sixel_set_final_merge_lloyd_iterations_override(
        effective_merge_lloyd_override,
        effective_merge_lloyd);
    sixel_set_final_merge_channel_factor_override(
        request->merge_policy_channel_factor_l_override,
        request->merge_policy_channel_factor_l);
    sixel_set_kmedoids_algo_override(
        request->quantize_model_kmedoids_algo_override,
        (sixel_kmedoids_algo_t)request->quantize_model_kmedoids_algo);
    sixel_set_kmedoids_seed_override(
        request->quantize_model_kmedoids_seed_override,
        (uint32_t)request->quantize_model_kmedoids_seed);
    sixel_set_kmedoids_iter_override(
        request->quantize_model_kmedoids_iter_override,
        request->quantize_model_kmedoids_iter);
    sixel_set_kmedoids_sample_override(
        request->quantize_model_kmedoids_sample_override,
        request->quantize_model_kmedoids_sample);
    sixel_set_kmedoids_clara_trials_override(
        request->quantize_model_kmedoids_clara_trials_override,
        request->quantize_model_kmedoids_clara_trials);
    sixel_set_kmedoids_clara_sample_override(
        request->quantize_model_kmedoids_clara_sample_override,
        request->quantize_model_kmedoids_clara_sample);
    sixel_set_kmedoids_clarans_local_override(
        request->quantize_model_kmedoids_clarans_local_override,
        request->quantize_model_kmedoids_clarans_local);
    sixel_set_kmedoids_clarans_neighbors_override(
        request->quantize_model_kmedoids_clarans_neighbors_override,
        request->quantize_model_kmedoids_clarans_neighbors);
    sixel_set_kmedoids_bandit_iter_override(
        request->quantize_model_kmedoids_bandit_iter_override,
        request->quantize_model_kmedoids_bandit_iter);
    sixel_set_kmedoids_bandit_candidates_override(
        request->quantize_model_kmedoids_bandit_candidates_override,
        request->quantize_model_kmedoids_bandit_candidates);
    sixel_set_kmedoids_bandit_batch_override(
        request->quantize_model_kmedoids_bandit_batch_override,
        request->quantize_model_kmedoids_bandit_batch);
    sixel_set_kmedoids_histbits_override(
        request->quantize_model_kmedoids_histbits_override,
        request->quantize_model_kmedoids_histbits);
    sixel_palette_bin_range_set_strength(
        request->palette_range_strength_override,
        request->palette_range_strength);
    sixel_set_kmedoids_point_budget_override(
        request->quantize_model_kmedoids_point_budget_override,
        request->quantize_model_kmedoids_point_budget);
    sixel_set_kmedoids_rare_keep_override(
        request->quantize_model_kmedoids_rare_keep_override,
        request->quantize_model_kmedoids_rare_keep);
    sixel_set_kmedoids_prune_mass_override(
        request->quantize_model_kmedoids_prune_mass_override,
        request->quantize_model_kmedoids_prune_mass);
    sixel_set_kmedoids_auction_override(
        request->quantize_model_kmedoids_auction_override,
        request->quantize_model_kmedoids_auction);
    sixel_set_kmedoids_auction_shortlist_override(
        request->quantize_model_kmedoids_auction_shortlist_override,
        request->quantize_model_kmedoids_auction_shortlist);
    {
        snap_options.policy_override = request->snap_policy_override;
        snap_options.policy = request->snap_policy;
        snap_options.timing_override =
            request->snap_policy_timing_override;
        snap_options.timing = request->snap_policy_timing;
        snap_options.approach_rate_override =
            request->snap_policy_approach_rate_override;
        snap_options.approach_rate =
            request->snap_policy_approach_rate;
        snap_options.channel_factor_l_override =
            request->snap_policy_channel_factor_l_override;
        snap_options.channel_factor_l =
            request->snap_policy_channel_factor_l;
        sixel_set_palette_snap_override(&snap_options);
        sixel_palette_snap_set_output(request->from_map_image
            ? SIXEL_PALETTE_OUTPUT_LEGACY : request->output_color_definition,
            request->snap_policy_grid_override, request->snap_policy_grid);
        sixel_palette_snap_set_icc(
            request->from_map_image ? NULL : request->output_icc,
            request->clustering_icc, request->linear_srgb);
    }
    sixel_set_kcenter_algo_override(
        request->quantize_model_kcenter_algo_override,
        (sixel_kcenter_algo_t)request->quantize_model_kcenter_algo);
    sixel_set_kcenter_profile_override(
        request->quantize_model_kcenter_profile_override,
        (sixel_kcenter_profile_t)request->quantize_model_kcenter_profile);
    sixel_set_kcenter_seed_override(
        request->quantize_model_kcenter_seed_override,
        (uint32_t)request->quantize_model_kcenter_seed);
    sixel_set_kcenter_restarts_override(
        request->quantize_model_kcenter_restarts_override,
        request->quantize_model_kcenter_restarts);
    sixel_set_kcenter_init_seeds_override(
        request->quantize_model_kcenter_init_seeds_override,
        request->quantize_model_kcenter_init_seeds);
    sixel_set_kcenter_iter_override(
        request->quantize_model_kcenter_iter_override,
        request->quantize_model_kcenter_iter);
    sixel_set_kcenter_histbits_override(
        request->quantize_model_kcenter_histbits_override,
        request->quantize_model_kcenter_histbits);
    sixel_set_kcenter_point_budget_override(
        request->quantize_model_kcenter_point_budget_override,
        request->quantize_model_kcenter_point_budget);
    sixel_set_kcenter_auto_policy_override(
        request->quantize_model_kcenter_auto_policy_override,
        (sixel_kcenter_auto_policy_t)
            request->quantize_model_kcenter_auto_policy);
    sixel_set_kcenter_auto_fft_threshold_override(
        request->quantize_model_kcenter_auto_fft_threshold_override,
        request->quantize_model_kcenter_auto_fft_threshold);
    sixel_set_kcenter_space_policy_override(
        request->quantize_model_kcenter_space_policy_override,
        (sixel_kcenter_space_policy_t)
            request->quantize_model_kcenter_space_policy);
    sixel_set_kcenter_candidate_policy_override(
        request->quantize_model_kcenter_candidate_policy_override,
        (sixel_kcenter_candidate_policy_t)
            request->quantize_model_kcenter_candidate_policy);
    sixel_set_kcenter_rare_keep_override(
        request->quantize_model_kcenter_rare_keep_override,
        request->quantize_model_kcenter_rare_keep);
    sixel_set_kcenter_budget_policy_override(
        request->quantize_model_kcenter_budget_policy_override,
        (sixel_kcenter_budget_policy_t)
            request->quantize_model_kcenter_budget_policy);
    sixel_set_kcenter_budget_scale_override(
        request->quantize_model_kcenter_budget_scale_override,
        request->quantize_model_kcenter_budget_scale);
    sixel_set_kcenter_swap_topk_override(
        request->quantize_model_kcenter_swap_topk_override,
        request->quantize_model_kcenter_swap_topk);
    sixel_set_kcenter_swap_update_override(
        request->quantize_model_kcenter_swap_update_override,
        (sixel_kcenter_swap_update_t)
            request->quantize_model_kcenter_swap_update);
    sixel_set_kcenter_swap_patience_override(
        request->quantize_model_kcenter_swap_patience_override,
        request->quantize_model_kcenter_swap_patience);
    sixel_set_kcenter_swap_min_gain_override(
        request->quantize_model_kcenter_swap_min_gain_override,
        request->quantize_model_kcenter_swap_min_gain);
    sixel_set_kcenter_prune_mass_override(
        request->quantize_model_kcenter_prune_mass_override,
        request->quantize_model_kcenter_prune_mass);
    build_attempt.heckbert.cut_sse = request->heckbert_cut_override
        ? request->heckbert_cut : 1;
    build_attempt.heckbert.order_sse = request->heckbert_order_override
        ? request->heckbert_order : 1;
    if (request->heckbert_weights_override) {
        memcpy(build_attempt.heckbert.weights, request->heckbert_weights,
            sizeof(build_attempt.heckbert.weights));
    }
    build_attempt.quantize_model = effective_quantize_model;
    /* Resolve through the same setter used for palette application. AUTO
     * may be resolved again after construction changes the palette size;
     * both of its outcomes use the dithered representative policy. */
    sixel_dither_set_diffusion_type(*dither, request->method_for_diffuse);
    build_attempt.statistics = palette_samples.statistics;
    build_attempt.statistics_data = palette_pixels;
    build_attempt.statistics_length = source_point_count *
        (size_t)sixel_helper_compute_depth(palette_pixelformat);
    build_attempt.statistics_pixelformat = palette_pixelformat;
#if defined(HAVE_METAL) || defined(HAVE_VULKAN)
    /* The GPU histogram observes the converted frame before any
     * sample-only adjustment to the clustering coordinates. */
    if (!cluster_target && !colors_config.copy_payload) {
#if defined(HAVE_METAL)
        build_attempt.metal_heckbert_input = request->metal_heckbert_input;
        if (request->metal_heckbert_input != NULL)
            build_attempt.metal_heckbert_grid = &request->metal_heckbert_grid;
#endif
        build_attempt.gpu_heckbert_samples = request->gpu_heckbert_samples;
    }
#endif
    status = sixel_dither_initialize_with_palette_attempt(
        *dither,
        palette_pixels,
        palette_width,
        palette_height,
        palette_pixelformat,
        effective_method_for_largest,
        request->method_for_rep,
        request->quality_mode,
        &build_attempt);
    sixel_set_kmeans_backend_override(0, SIXEL_PALETTE_KMEANS_BACKEND_CPU);
    sixel_set_kmeans_init_type_override(0, SIXEL_PALETTE_KMEANS_INIT_AUTO);
    sixel_set_kmeans_threshold_override(0, 0.125);
    sixel_set_kmeans_binbits_override(0, 6u);
    sixel_set_kmeans_mapping_mode_override(
        0,
        SIXEL_PALETTE_KMEANS_MAPPING_UNIFORM);
    sixel_set_kmeans_softdist_mode_override(
        0,
        SIXEL_PALETTE_KMEANS_SOFTDIST_TRILINEAR);
    sixel_set_kmeans_seed_override(0, 0u);
    sixel_set_kmeans_restarts_override(0, 1u);
    sixel_set_kmeans_iter_override(0, 0u);
    sixel_set_kmeans_iter_max_override(0, 20u);
    sixel_set_kmeans_miniter_override(0, 0u);
    sixel_set_kmeans_polish_iter_override(0, 0u);
    sixel_set_kmeans_feedback_mode_override(
        0,
        SIXEL_PALETTE_KMEANS_FEEDBACK_OFF);
    sixel_set_kmeans_prune_policy_override(
        0,
        SIXEL_PALETTE_KMEANS_PRUNE_AUTO);
    sixel_set_kmeans_feedback_slots_override(0, 1u);
    sixel_set_kmeans_feedback_interval_override(0, 1u);
    sixel_set_final_merge_target_factor_override(0, 1.81);
    sixel_set_final_merge_lloyd_iterations_override(0, 3u);
    sixel_set_final_merge_channel_factor_override(0, 1.0 / 3.0);
    sixel_set_palette_cover_override(0, NULL);
    cover_scope = 0;
    sixel_set_palette_snap_override(NULL);
    sixel_set_kmedoids_algo_override(
        0,
        SIXEL_PALETTE_KMEDOIDS_ALGO_AUTO);
    sixel_set_kmedoids_seed_override(0, 1u);
    sixel_set_kmedoids_iter_override(0, 0u);
    sixel_set_kmedoids_sample_override(0, 0u);
    sixel_set_kmedoids_clara_trials_override(0, 0u);
    sixel_set_kmedoids_clara_sample_override(0, 0u);
    sixel_set_kmedoids_clarans_local_override(0, 0u);
    sixel_set_kmedoids_clarans_neighbors_override(0, 0u);
    sixel_set_kmedoids_bandit_iter_override(0, 0u);
    sixel_set_kmedoids_bandit_candidates_override(0, 0u);
    sixel_set_kmedoids_bandit_batch_override(0, 0u);
    sixel_set_kmedoids_histbits_override(0, 0u);
    sixel_palette_bin_range_set_strength(0, 100u);
    sixel_set_kmedoids_point_budget_override(0, 0u);
    sixel_set_kmedoids_rare_keep_override(0, 0u);
    sixel_set_kmedoids_prune_mass_override(0, 0.0);
    sixel_set_kmedoids_auction_override(0, 0);
    sixel_set_kmedoids_auction_shortlist_override(0, 4u);
    sixel_set_kcenter_algo_override(
        0,
        SIXEL_PALETTE_KCENTER_ALGO_AUTO);
    sixel_set_kcenter_profile_override(
        0,
        SIXEL_PALETTE_KCENTER_PROFILE_LEGACY);
    sixel_set_kcenter_seed_override(0, 1u);
    sixel_set_kcenter_restarts_override(0, 1u);
    sixel_set_kcenter_init_seeds_override(0, 1u);
    sixel_set_kcenter_iter_override(0, 16u);
    sixel_set_kcenter_histbits_override(0, 5u);
    sixel_set_kcenter_point_budget_override(0, 0u);
    sixel_set_kcenter_auto_policy_override(
        0,
        SIXEL_PALETTE_KCENTER_AUTO_POLICY_LEGACY);
    sixel_set_kcenter_auto_fft_threshold_override(0, 2048u);
    sixel_set_kcenter_space_policy_override(
        0,
        SIXEL_PALETTE_KCENTER_SPACE_POLICY_LEGACY);
    sixel_set_kcenter_candidate_policy_override(
        0,
        SIXEL_PALETTE_KCENTER_CANDIDATE_POLICY_LEGACY);
    sixel_set_kcenter_rare_keep_override(0, 0u);
    sixel_set_kcenter_budget_policy_override(
        0,
        SIXEL_PALETTE_KCENTER_BUDGET_POLICY_LEGACY);
    sixel_set_kcenter_budget_scale_override(0, 1.0);
    sixel_set_kcenter_swap_topk_override(0, 1u);
    sixel_set_kcenter_swap_update_override(
        0,
        SIXEL_PALETTE_KCENTER_SWAP_UPDATE_FULL);
    sixel_set_kcenter_swap_patience_override(0, 0u);
    sixel_set_kcenter_swap_min_gain_override(0, 0.0);
    sixel_set_kcenter_prune_mass_override(0, 0.995);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (build_attempt.quantize_model != effective_quantize_model) {
        /*
         * The palette component retains its historical solver fallback.  Do
         * not publish the failed solver's binning attempt: validate and build
         * metadata for the solver that actually produced the palette.
         */
        sixel_palette_binning_state_init(&build_attempt.binning,
                                         requested_binning,
                                         binning_origin);
        status = sixel_encoder_resolve_direct_binning(
            request,
            &build_attempt.binning,
            build_attempt.quantize_model,
            source_point_count);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "palette fallback quantizer cannot consume the requested "
                "binning policy.");
            goto end;
        }
        (*dither)->quantize_model = build_attempt.quantize_model;
    }

    if ((request->clustering_icc != NULL &&
            build_attempt.cover_icc == NULL) ||
            clustering_colorspace != working_colorspace) {
        status = sixel_encoder_convert_palette_colorspace(
            (*dither)->palette,
            clustering_colorspace, working_colorspace,
            request->clustering_icc != NULL && build_attempt.cover_icc == NULL
                ? request : NULL);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    status = sixel_encoder_attach_reserved_palette(request, *dither);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (reserve_alpha_key) {
        status = sixel_encoder_attach_alpha_keycolor(request->bgcolor,
            request->working->space, *dither);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    sixel_encoder_quantize_override_lock_release(
        quantize_override_lock_acquired);
    quantize_override_lock_acquired = 0;

    sixel_dither_set_pixelformat(*dither, sixel_frame_format(frame));

    if (build_attempt.binning.policy.phase ==
            SIXEL_PALETTE_POLICY_RESOLVED) {
        status = sixel_palette_policy_mark_executed(
            &build_attempt.binning.policy);
    } else if (build_attempt.binning.policy.phase ==
                   SIXEL_PALETTE_POLICY_EXECUTED) {
        status = SIXEL_OK;
    } else {
        status = SIXEL_LOGIC_ERROR;
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_palette_policy_resolve(
            &quantizer_attempt,
            build_attempt.quantize_model,
            build_attempt.quantize_model == effective_quantize_model
                ? quantizer_selection.reason
                : SIXEL_PALETTE_RESOLUTION_FALLBACK);
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_palette_policy_mark_executed(&quantizer_attempt);
    }
    if (SIXEL_SUCCEEDED(status)) {
        palette_state->quantizer = quantizer_attempt;
        palette_state->binning = build_attempt.binning;
        palette_state->quantizer_retry_count =
            build_attempt.quantizer_retry_count;
    }

end:
    if (cover_scope) {
        sixel_set_palette_cover_override(0, NULL);
    }
    sixel_allocator_free(request->allocator, icc_pixels);
    sixel_allocator_free(request->allocator, visible_pixels);
    sixel_encoder_quantize_override_lock_release(
        quantize_override_lock_acquired);
    sixel_filter_free(colors_filter);
    sixel_sample_stream_dispose(&palette_samples);
    sixel_sample_stream_dispose(&source_samples);

    if (SIXEL_SUCCEEDED(status) && *dither != NULL &&
            !request->from_map_image &&
            request->native_palette) {
        /* Complete immutable output metadata without touching capture or
         * history. The ordered owner captures only the palette it applies. */
        (*dither)->use_rgb101_palette = 1;
        status = sixel_palette_map_gamut((*dither)->palette,
            request->gamut_mapper, request->working->space,
            sixel_geometry_format(request->working, 1));
        sixel_target_color_get_axes(request->target_color, &target_axes);
        if (SIXEL_SUCCEEDED(status) && request->target_color != NULL &&
                target_axes.aim == SIXEL_TARGET_COLOR_AIM_GAMUT) {
            /* Diffusion aims at shown colors, so it must also measure the
             * palette as shown; see sixel_palette_map_aim. */
            status = sixel_palette_map_aim((*dither)->palette,
                request->target_color, request->working->space,
                sixel_geometry_format(request->working, 1));
        }
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_palette_prepare_output_definition(
                (*dither)->palette, request->working->space,
                request->output_color_definition, request->output_colorspace,
                request->output_icc);
        }
        if (SIXEL_SUCCEEDED(status) && request->output_icc != NULL) {
            /* An active snap policy already selected its destination
             * candidate in the construction space. Preserve that choice. */
            icc_score_end = request->snap_policy !=
                SIXEL_PALETTE_SNAP_POLICY_NONE &&
                request->snap_policy_approach_rate > 0.0
                ? request->reserved_palette_count
                : (unsigned int)sixel_dither_lookup_ncolors(*dither);
            status = sixel_palette_apply_icc_registers((*dither)->palette,
                request->working->space, clustering_colorspace,
                request->clustering_icc, request->output_palette_type,
                request->reserved_palette_count, icc_score_end);
        }
        sixel_dither_set_optimize_palette(*dither, 0);
    }
    if (SIXEL_FAILED(status)) {
        sixel_encoder_release_dither_output(dither);
    } else {
        sixel_palette_request_lookup_options(request, *dither);
        (*dither)->gpu_policy = request->gpu_apply_policy;
        (*dither)->gpu_palette_threshold = request->gpu_palette_threshold;
        (*dither)->force_palette = request->force_palette;
        /* The application precision is frozen just above, and the working
         * coordinates are final.  A byte-only request keeps no float
         * palette, so its component and legacy routes see one palette.
         * An image map stays unrounded: only the copy that applies it
         * freezes, after this source's coordinates are converted. */
        if (!request->from_map_image) {
            status = sixel_dither_freeze_application_precision(*dither);
            if (SIXEL_FAILED(status)) {
                sixel_encoder_release_dither_output(dither);
            }
        }
    }
    return status;
}

SIXELSTATUS
sixel_palette_build_request_execute(
    sixel_palette_build_request_t const *request, sixel_frame_t *sample,
    sixel_dither_t **out, sixel_palette_frame_state_t *state,
    sixel_timeline_logger_t *logger, int *retryable)
{
    SIXELSTATUS status;

    *state = request->initial_state;
    status = sixel_palette_request_build(request, sample, out, state, logger);
    if (retryable != NULL) {
        *retryable = status != SIXEL_OK;
    }
    if (SIXEL_SUCCEEDED(status) && !request->icc_workspace &&
            (*out)->lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        status = sixel_encoder_apply_lut_filter(*out,
            request->consumer_pixelformat, logger, (*out)->lookup_policy);
        if (SIXEL_FAILED(status)) {
            sixel_encoder_release_dither_output(out);
        }
    }
    return status;
}

/* create dither object from a frame */
static SIXELSTATUS
sixel_encoder_prepare_palette(
    sixel_encoder_t *encoder,  /* encoder object */
    sixel_frame_t   *frame,    /* input frame object */
    sixel_dither_t  **dither,  /* dither object to be created from the frame */
    sixel_palette_frame_state_t *palette_state,
    int allow_cache,
    sixel_timeline_logger_t *logger,
    int from_map_image,
    sixel_frame_t *metal_work)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_timeline_logger_t *target_logger;
    sixel_palette_build_request_t *request;
    sixel_dither_t *fixed_source;
    int cache_allowed;
    int fixed_palette_cache_candidate;
    int dither_cache_hit;
    int fixed_colorspace;
    int fixed_native;
    sixel_target_color_t *aim_target;
    sixel_target_color_axes_t aim_axes;
#if defined(HAVE_METAL)
    sixel_filter_sample_config_t sampling;
    sixel_filter_sample_grid_t *grid;
    unsigned char *pixels;
#else
    (void)metal_work;
#endif

    target_logger = logger;
    request = NULL;
    fixed_source = NULL;
    aim_target = NULL;
    cache_allowed = allow_cache != 0;
    fixed_palette_cache_candidate = 0;
    dither_cache_hit = 0;
    fixed_colorspace = SIXEL_COLORSPACE_SRGB;
    fixed_native = 0;
    if (encoder == NULL || frame == NULL || dither == NULL ||
            palette_state == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *dither = NULL;
    if (encoder != NULL) {
        if (target_logger == NULL) {
            target_logger = encoder->logger;
        }
    }
    /* An image map constructs its own palette; it must not recursively open
     * the mapfile or use the source image's fixed-palette/cache selector. */
    switch (from_map_image ? SIXEL_COLOR_OPTION_DEFAULT
                          : encoder->color_option) {
    case SIXEL_COLOR_OPTION_HIGHCOLOR:
        if (cache_allowed && encoder->dither_cache) {
            *dither = encoder->dither_cache;
            status = SIXEL_OK;
        } else {
            status = sixel_dither_new(dither, (-1), encoder->allocator);
            if (SIXEL_SUCCEEDED(status)) {
                sixel_dither_set_pixelformat(
                    *dither,
                    sixel_frame_format(frame));
            }
        }
        if (SIXEL_SUCCEEDED(status)) {
            (*dither)->highcolor_output_definition =
                encoder->output_color_definition;
            /* Output changes invalidate the dither cache. A reused frame
             * can keep the already owned ICC instead of copying it again. */
            if (encoder->output_icc != NULL &&
                    (*dither)->highcolor_icc == NULL) {
                (*dither)->highcolor_icc =
                    sixel_cdef_clone(encoder->output_icc);
                if ((*dither)->highcolor_icc == NULL) {
                    status = SIXEL_BAD_ALLOCATION;
                }
            }
        }
        goto end;
    case SIXEL_COLOR_OPTION_MONOCHROME:
    case SIXEL_COLOR_OPTION_MAPFILE:
    case SIXEL_COLOR_OPTION_BUILTIN:
        fixed_palette_cache_candidate = 1;
        if (cache_allowed && encoder->fixed_palette_source != NULL) {
            fixed_source = encoder->fixed_palette_source;
            fixed_colorspace = encoder->fixed_palette_colorspace;
            sixel_dither_ref(fixed_source);
            status = SIXEL_OK;
            fixed_native = sixel_encoder_rgb101_frame(encoder, frame) ||
                (sixel_encoder_rgb101_candidate(encoder, frame) &&
                 fixed_source->use_rgb101_palette);
            /* Reuse the application and its prepared lookup for unchanged
             * frames. Rebuilding a large FHEDT table per frame would defeat
             * the fixed-palette cache even though the source is read once.
             * A representation change must start from the source instead. */
            if (encoder->dither_cache != NULL &&
                    ((sixel_dither_t *)encoder->dither_cache)
                        ->use_rgb101_palette == fixed_native &&
                    encoder->fixed_palette_working == encoder->working &&
                    encoder->fixed_palette_output ==
                        encoder->output_colorspace &&
                    encoder->fixed_palette_definition ==
                        encoder->output_color_definition &&
                    (encoder->output_icc == NULL ||
                     encoder->fixed_palette_hls ==
                        (encoder->palette_type == SIXEL_PALETTETYPE_HLS))) {
                *dither = encoder->dither_cache;
                sixel_dither_ref(*dither);
                dither_cache_hit = 1;
                goto end;
            }
        } else if (cache_allowed && encoder->dither_cache != NULL &&
                !sixel_encoder_rgb101_candidate(encoder, frame)) {
            /* Excluded legacy paths retain their existing stateful dither. */
            *dither = encoder->dither_cache;
            sixel_dither_ref(*dither);
            dither_cache_hit = 1;
            status = SIXEL_OK;
            goto end;
        } else if (encoder->color_option == SIXEL_COLOR_OPTION_MONOCHROME) {
            status = sixel_prepare_monochrome_palette(&fixed_source,
                                                       encoder->finvert);
        } else if (encoder->color_option == SIXEL_COLOR_OPTION_BUILTIN) {
            status = sixel_prepare_builtin_palette(&fixed_source,
                                                   encoder->builtin_palette);
        } else {
            status = sixel_prepare_specified_palette(&fixed_source, encoder,
                sixel_encoder_rgb101_frame(encoder, frame),
                sixel_encoder_rgb101_candidate(encoder, frame),
                &fixed_colorspace);
        }
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        if (sixel_encoder_rgb101_candidate(encoder, frame) ||
                encoder->fixed_palette_source != NULL) {
            if (cache_allowed && sixel_frame_get_multiframe(frame) &&
                    encoder->fixed_palette_source == NULL) {
                /* A new source cannot reuse an older static application,
                 * including after a failed allocation and frame retry. */
                sixel_dither_unref((sixel_dither_t *)encoder->dither_cache);
                encoder->dither_cache = NULL;
                encoder->fixed_palette_source = fixed_source;
                encoder->fixed_palette_colorspace = fixed_colorspace;
                sixel_dither_ref(fixed_source);
            }
            fixed_native = sixel_encoder_rgb101_frame(encoder, frame) ||
                (sixel_encoder_rgb101_candidate(encoder, frame) &&
                 fixed_source->use_rgb101_palette);
            status = sixel_encoder_copy_fixed_palette(encoder, fixed_source,
                fixed_colorspace, fixed_native, dither);
        } else {
            *dither = fixed_source;
            sixel_dither_ref(*dither);
            if (fixed_colorspace == SIXEL_COLORSPACE_SRGB &&
                    encoder->color_option != SIXEL_COLOR_OPTION_MONOCHROME) {
                status = sixel_encoder_import_srgb_palette(encoder, *dither,
                    sixel_encoder_rgb101_frame(encoder, frame));
            }
        }
        goto end;
    case SIXEL_COLOR_OPTION_DEFAULT:
    default:
        break;
    }

    /* This frame constructs its own palette. Never install it in a cache
     * left by an earlier fixed-palette frame, or retain that stale pointer. */
    if (!from_map_image) {
        sixel_encoder_clear_dither_cache(encoder);
    }

    if (sixel_frame_format(frame) & SIXEL_FORMATTYPE_PALETTE) {
        if (!sixel_frame_get_palette(frame)) {
            status = SIXEL_LOGIC_ERROR;
            goto end;
        }
        status = sixel_dither_new(dither, sixel_frame_get_ncolors(frame),
                                  encoder->allocator);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        (*dither)->indexed_palette_colors = 1;
        sixel_dither_set_palette(*dither, sixel_frame_get_palette(frame));
        sixel_dither_set_pixelformat(*dither,
            sixel_frame_format(frame));
        if (sixel_frame_get_transparent(frame) != (-1)) {
            sixel_dither_set_transparent(*dither,
                sixel_frame_get_transparent(frame));
        }
        goto end;
    }

    if (sixel_frame_format(frame) & SIXEL_FORMATTYPE_GRAYSCALE) {
        switch (sixel_frame_format(frame)) {
        case SIXEL_PIXELFORMAT_G1:
            *dither = sixel_dither_get(SIXEL_BUILTIN_G1);
            break;
        case SIXEL_PIXELFORMAT_G2:
            *dither = sixel_dither_get(SIXEL_BUILTIN_G2);
            break;
        case SIXEL_PIXELFORMAT_G4:
            *dither = sixel_dither_get(SIXEL_BUILTIN_G4);
            break;
        case SIXEL_PIXELFORMAT_G8:
            *dither = sixel_dither_get(SIXEL_BUILTIN_G8);
            break;
        default:
            *dither = NULL;
            status = SIXEL_LOGIC_ERROR;
            goto end;
        }
        sixel_dither_set_pixelformat(*dither,
            sixel_frame_format(frame));
        status = SIXEL_OK;
        goto end;
    }

    status = sixel_palette_build_request_new(&request, encoder, frame,
        palette_state, from_map_image,
        sixel_pixelformat_for_colorspace(
            encoder->planner.working_colorspace_effective,
            SIXEL_WORKFORMAT_IS_FLOAT32(
                encoder->planner.working_pixelformat)));
    if (SIXEL_SUCCEEDED(status)) {
#if defined(HAVE_METAL)
        if (metal_work != NULL && !from_map_image &&
                sixel_encoder_workspace_metal_apply(encoder) &&
                (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
                 encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
                request->clustering->space == request->working->space &&
                palette_state->sampling_source ==
                    SIXEL_PALETTE_SAMPLING_SOURCE_LOADED_FRAME &&
                sixel_frame_format(frame) == SIXEL_PIXELFORMAT_RGB888 &&
                sixel_frame_format(metal_work) ==
                    request->consumer_pixelformat) {
            memset(&sampling, 0, sizeof(sampling));
            sampling.reqcolors = encoder->reqcolors;
            sampling.quality_mode = encoder->quality_mode;
            sampling.palette_sample_override = encoder->palette_sample_override;
            sampling.palette_sample_target = encoder->palette_sample_target;
            grid = &request->metal_heckbert_grid;
            sixel_filter_sample_plan_grid(&sampling,
                sixel_frame_get_width(metal_work),
                sixel_frame_get_height(metal_work), grid);
            /* Extra rows contain the solid anchors. The solver can gather
             * the original grid and bind those rows separately. */
            if (grid->columns == (unsigned)sixel_frame_get_width(frame) &&
                    grid->rows <= (unsigned)sixel_frame_get_height(frame)) {
                pixels = sixel_frame_get_pixels(metal_work);
                request->metal_heckbert_input =
                    sixel_frame_metal_pixels(metal_work, pixels);
            }
        }
#endif
        status = sixel_palette_request_build(request, frame, dither,
                                              palette_state, target_logger);
    }
    sixel_palette_build_request_free(request);
    if (SIXEL_SUCCEEDED(status) && !from_map_image &&
            (*dither)->use_rgb101_palette && encoder->palette_output != NULL) {
        status = sixel_encoder_capture_palette(encoder, *dither,
                                                encoder->working->space);
    }
    if (SIXEL_FAILED(status)) {
        sixel_encoder_release_dither_output(dither);
    }
    return status;

end:
    sixel_dither_unref(fixed_source);
    if (SIXEL_SUCCEEDED(status) && dither_cache_hit &&
            encoder->output_icc != NULL && encoder->palette_output != NULL) {
        status = sixel_encoder_capture_palette(encoder, *dither,
                                                encoder->working->space);
    }
    if (SIXEL_SUCCEEDED(status) && *dither != NULL && !from_map_image &&
            (!dither_cache_hit || encoder->output_icc == NULL) &&
            ((*dither)->use_rgb101_palette ||
             sixel_encoder_rgb101_frame(encoder, frame))) {
        /* Preserve fixed entry order, duplicates and unused slots.
         * ICC treats each entry as a supplied candidate without scoring
         * alternative codes in the clustering coordinates. */
        (*dither)->use_rgb101_palette = 1;
        status = sixel_palette_map_gamut((*dither)->palette,
            encoder->gamut_mapper, encoder->working->space,
            sixel_geometry_format(encoder->working, 1));
        sixel_encoder_target_color_axes(encoder, &aim_axes);
        if (SIXEL_SUCCEEDED(status) &&
                aim_axes.aim == SIXEL_TARGET_COLOR_AIM_GAMUT) {
            /* A fixed entry outside the -U gamut is measured as shown,
             * matching the aims diffusion uses. */
            status = sixel_encoder_new_target_color(encoder, &aim_target);
            if (SIXEL_SUCCEEDED(status)) {
                status = sixel_palette_map_aim((*dither)->palette,
                    aim_target, encoder->working->space,
                    sixel_geometry_format(encoder->working, 1));
            }
            sixel_target_color_free(aim_target);
            aim_target = NULL;
        }
        if (SIXEL_SUCCEEDED(status) && encoder->palette_output != NULL) {
            status = sixel_encoder_capture_palette(encoder,
                *dither, encoder->working->space);
        }
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_palette_prepare_output_definition(
                (*dither)->palette, encoder->working->space,
                encoder->output_color_definition, encoder->output_colorspace,
                encoder->output_icc);
        }
        if (SIXEL_SUCCEEDED(status) && encoder->output_icc != NULL) {
            status = sixel_palette_apply_icc_registers((*dither)->palette,
                encoder->working->space, encoder->working->space,
                NULL, encoder->palette_type, 0u, 0u);
        }
        sixel_dither_set_optimize_palette(*dither, 0);
    }
    if (SIXEL_FAILED(status)) {
        sixel_encoder_release_dither_output(dither);
    }
    if (SIXEL_SUCCEEDED(status) && dither != NULL && *dither != NULL) {
        sixel_encoder_copy_lookup_options(encoder, *dither);
        (*dither)->gpu_policy = sixel_encoder_gpu_apply_policy(encoder,
            (*dither)->use_rgb101_palette);
        (*dither)->gpu_palette_threshold = encoder->gpu_palette_threshold;
        /* pass down the user's demand for an exact palette size */
        (*dither)->force_palette = encoder->force_palette;
        /* Fixed, mapfile and builtin applications freeze here for the same
         * reason as a generated palette.  The immutable map source keeps
         * its float coordinates for the copy that converts them. */
        if (!from_map_image) {
            status = sixel_dither_freeze_application_precision(*dither);
            if (SIXEL_FAILED(status)) {
                sixel_encoder_release_dither_output(dither);
                return status;
            }
        }
        if (cache_allowed && fixed_palette_cache_candidate != 0
                && dither_cache_hit == 0) {
            /* The immutable source has a separate lifetime. Retain the
             * current application for legacy state and diagnostics only. */
            sixel_dither_unref((sixel_dither_t *)encoder->dither_cache);
            encoder->dither_cache = *dither;
            encoder->fixed_palette_working = encoder->working;
            encoder->fixed_palette_output = encoder->output_colorspace;
            encoder->fixed_palette_definition =
                encoder->output_color_definition;
            encoder->fixed_palette_hls =
                encoder->palette_type == SIXEL_PALETTETYPE_HLS;
            sixel_dither_ref(*dither);
        }
    }
    return status;
}

static SIXELSTATUS
sixel_encoder_palette_builder(void *userdata,
                              sixel_sample_stream_t *samples,
                              sixel_dither_t **dither_out,
                              sixel_timeline_logger_t *logger)
{
    sixel_palette_builder_context_t *context;

    context = NULL;

    if (userdata == NULL || samples == NULL || samples->frame == NULL ||
            dither_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    context = (sixel_palette_builder_context_t *)userdata;

    return sixel_encoder_prepare_palette(context->encoder,
                                         samples->frame,
                                         dither_out,
                                         context->palette_state,
                                         context->allow_cache,
                                         logger, 0, context->metal_work);
}

static SIXELSTATUS
sixel_encoder_apply_palette_filter(sixel_encoder_t *encoder,
                                   sixel_sample_stream_t *samples,
                                   sixel_palette_frame_state_t *palette_state,
                                   int allow_cache,
                                   sixel_dither_t **dither_out,
    sixel_palette_job_failure_stage_t *failure_stage,
    sixel_frame_t *metal_work)
{
    SIXELSTATUS status;
    sixel_palette_builder_context_t builder_context;
    sixel_filter_palette_config_t palette_config;
    sixel_filter_t *filter;
    int height;

    status = SIXEL_FALSE;
    filter = NULL;
    height = 0;

    if (encoder == NULL || samples == NULL || palette_state == NULL ||
            dither_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (samples->frame == NULL ||
            samples->storage == SIXEL_SAMPLE_STREAM_EMPTY) {
        return SIXEL_BAD_ARGUMENT;
    }

    builder_context.encoder = encoder;
    builder_context.palette_state = palette_state;
    builder_context.allow_cache = allow_cache;
    builder_context.metal_work = metal_work;
    palette_config.builder = sixel_encoder_palette_builder;
    palette_config.builder_userdata = &builder_context;
    palette_config.dither_out = dither_out;

    status = sixel_filter_factory_create_by_name(
        "palette", &palette_config, &filter);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    sixel_filter_bind_sample_input(filter, samples);

    height = samples->height;
    if (height < 0) {
        height = 0;
    }
    sixel_filter_set_progress(filter, NULL, NULL, height);

    status = sixel_filter_run(filter, encoder->allocator, encoder->logger);

    sixel_filter_free(filter);

    /* Lookup construction depends only on the finalized working palette.
     * In the async job this stays inside its existing budget scope and can
     * overlap the full-frame working-colorspace conversion. */
    if (SIXEL_SUCCEEDED(status) && *dither_out != NULL &&
            encoder->working_icc == NULL &&
            (*dither_out)->lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        if (failure_stage != NULL) {
            *failure_stage = SIXEL_PALETTE_JOB_FAILURE_LOOKUP;
        }
        status = sixel_encoder_apply_lut_filter(*dither_out,
            sixel_pixelformat_for_colorspace(
                encoder->planner.working_colorspace_effective,
                SIXEL_WORKFORMAT_IS_FLOAT32(
                    encoder->planner.working_pixelformat)),
            encoder->logger, (*dither_out)->lookup_policy);
        if (SIXEL_FAILED(status)) {
            sixel_encoder_release_dither_output(dither_out);
        }
    }
    return status;
}

static SIXELSTATUS
sixel_encoder_apply_lut_filter(sixel_dither_t *dither,
    int consumer_pixelformat, sixel_timeline_logger_t *logger,
    sixel_lookup_policy_interface_t *reuse)
{
    SIXELSTATUS status;
    sixel_filter_lookup_result_t result;
    sixel_filter_lookup_config_t lookup_config;
    sixel_filter_fhedt_config_t fhedt_config;
    sixel_filter_vptree_config_t vptree_config;
    sixel_filter_1d_eytzinger_config_t eytzinger_config;
    sixel_filter_t *filter;
    sixel_palette_t *palette;
    int policy;
    sixel_palette_entries_view_t entries_view;
    sixel_palette_float32_entries_view_t float32_view;

    status = SIXEL_FALSE;
    filter = NULL;
    palette = NULL;
    policy = SIXEL_LUT_POLICY_AUTO;
    memset(&entries_view, 0, sizeof(entries_view));
    memset(&float32_view, 0, sizeof(float32_view));
    memset(&result, 0, sizeof(result));
    memset(&lookup_config, 0, sizeof(lookup_config));
    memset(&fhedt_config, 0, sizeof(fhedt_config));
    memset(&vptree_config, 0, sizeof(vptree_config));
    memset(&eytzinger_config, 0, sizeof(eytzinger_config));

    if (dither == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    /* Shared by synchronous, fixed/map and worker palettes, after palette
     * construction succeeds. Do not depend on a backend validation rule. */
    if (sixel_encoder_palette_job_failure_stage_requested() ==
            SIXEL_PALETTE_JOB_FAILURE_LOOKUP) {
        sixel_helper_set_additional_message(
            "Injected palette lookup preparation failure.");
        return SIXEL_BAD_ARGUMENT;
    }

    palette = dither->palette;
    if (palette == NULL || palette->vtbl == NULL ||
        palette->vtbl->get_entries == NULL ||
        palette->vtbl->get_entries_float32 == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = palette->vtbl->get_entries(palette, &entries_view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = palette->vtbl->get_entries_float32(palette, &float32_view);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (entries_view.entries == NULL || entries_view.depth <= 0
            || entries_view.entry_count == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }

    policy = dither->lut_policy;
    /* GPU admission resolves settings without constructing a CPU grid.
     * Unsupported plans prepare that grid later, before publishing output. */
    if ((policy == SIXEL_LUT_POLICY_FHEDT ||
         sixel_gpu_lookup_registered(policy)) &&
            dither->gpu_policy != SIXEL_GPU_POLICY_OFF) {
        return SIXEL_OK;
    }
    if (policy != SIXEL_LUT_POLICY_FHEDT
            && policy != SIXEL_LUT_POLICY_VPTREE
            && policy != SIXEL_LUT_POLICY_EYTZINGER) {
        return SIXEL_OK;
    }

    lookup_config.palette = entries_view.entries;
    lookup_config.palette_float = float32_view.entries;
    lookup_config.depth = entries_view.depth;
    lookup_config.float_depth = float32_view.depth;
    lookup_config.ncolors = (int)entries_view.entry_count;
    /* Prepared lookup tables must exclude the same omission-only slot as
     * dither's direct resolver. A black key must never win a visible query. */
    if (dither->keycolor_reserved &&
            dither->keycolor == lookup_config.ncolors - 1 &&
            lookup_config.ncolors > 1) {
        --lookup_config.ncolors;
    }
    lookup_config.lut_policy = policy;
    lookup_config.method_for_diffuse = dither->method_for_diffuse;
    lookup_config.lut_policy_override = dither->lut_policy_override;
    lookup_config.lut_policy_packing = dither->lut_policy_packing;
    lookup_config.lut_policy_packing_override =
        dither->lut_policy_packing_override;
    lookup_config.fhedt_resolution = dither->lut_policy_fhedt_resolution;
    lookup_config.fhedt_resolution_override =
        dither->lut_policy_fhedt_resolution_override;
    lookup_config.fhedt_refine = dither->lut_policy_fhedt_refine;
    lookup_config.fhedt_refine_override =
        dither->lut_policy_fhedt_refine_override;
    memcpy(lookup_config.fhedt_weights, dither->lut_policy_fhedt_weights,
           sizeof(lookup_config.fhedt_weights));
    lookup_config.fhedt_weights_override =
        dither->lut_policy_fhedt_weights_override;
    lookup_config.fhedt_shared = dither->lut_policy_fhedt_shared;
    lookup_config.fhedt_shared_override =
        dither->lut_policy_fhedt_shared_override;
    lookup_config.fhedt_use_dist2 = dither->lut_policy_fhedt_use_dist2;
    lookup_config.fhedt_use_dist2_override =
        dither->lut_policy_fhedt_use_dist2_override;
    lookup_config.fhedt_use_cache = dither->lut_policy_fhedt_use_cache;
    lookup_config.fhedt_use_cache_override =
        dither->lut_policy_fhedt_use_cache_override;
    lookup_config.fhedt_tile_xy = dither->lut_policy_fhedt_tile_xy;
    lookup_config.fhedt_tile_xy_override =
        dither->lut_policy_fhedt_tile_xy_override;
    lookup_config.fhedt_tile_depth = dither->lut_policy_fhedt_tile_depth;
    lookup_config.fhedt_tile_depth_override =
        dither->lut_policy_fhedt_tile_depth_override;
    lookup_config.fhedt_first_touch = dither->lut_policy_fhedt_first_touch;
    lookup_config.fhedt_first_touch_override =
        dither->lut_policy_fhedt_first_touch_override;
    /* Coordinate-specific lookup kernels use the consumer's legacy format
     * code. During early preparation the builder may still carry samples
     * from a different storage or coordinate system. */
    lookup_config.pixelformat = consumer_pixelformat;
    lookup_config.reuse_policy = reuse;

    if (policy == SIXEL_LUT_POLICY_FHEDT) {
        fhedt_config.lookup_config = lookup_config;
        fhedt_config.result_out = &result;
        status = sixel_filter_factory_create_by_kind(
            SIXEL_FILTER_KIND_FHEDT,
            &fhedt_config,
            &filter);
    } else if (policy == SIXEL_LUT_POLICY_VPTREE) {
        vptree_config.lookup_config = lookup_config;
        vptree_config.result_out = &result;
        status = sixel_filter_factory_create_by_kind(
            SIXEL_FILTER_KIND_VPTREE,
            &vptree_config,
            &filter);
    } else {
        eytzinger_config.lookup_config = lookup_config;
        eytzinger_config.result_out = &result;
        status = sixel_filter_factory_create_by_kind(
            SIXEL_FILTER_KIND_EYTZINGER,
            &eytzinger_config,
            &filter);
    }
    if (SIXEL_FAILED(status)) {
        return status;
    }

    sixel_filter_set_progress(filter, NULL, NULL, 1);
    status = sixel_filter_run(filter,
                              dither->allocator,
                              logger);
    if (SIXEL_SUCCEEDED(status) && result.policy != NULL) {
        if (dither->lookup_policy != NULL
                && dither->lookup_policy != result.policy) {
            dither->lookup_policy->vtbl->unref(dither->lookup_policy);
        }
        dither->lookup_policy = result.policy;
    }

    sixel_filter_free(filter);

    return status;
}


SIXELSTATUS
sixel_palette_snapshot_take(sixel_palette_snapshot_t **out,
    sixel_palette_build_request_t const *request, sixel_dither_t **built,
    sixel_palette_frame_state_t const *state)
{
    sixel_palette_snapshot_t *snapshot;

    *out = NULL;
    snapshot = sixel_allocator_calloc(request->allocator, 1,
                                      sizeof(*snapshot));
    if (snapshot == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }
    if (request->output_icc != NULL) {
        snapshot->output_icc = sixel_cdef_clone(request->output_icc);
        if (snapshot->output_icc == NULL) {
            sixel_allocator_free(request->allocator, snapshot);
            return SIXEL_BAD_ALLOCATION;
        }
    }
    snapshot->ref = 1u;
    snapshot->built = *built;
    snapshot->icc_workspace = request->icc_workspace;
    snapshot->profile.working = request->working;
    snapshot->profile.clustering = request->clustering;
    snapshot->profile.output_colorspace = request->output_colorspace;
    snapshot->profile.output_color_definition =
        request->output_color_definition;
    snapshot->profile.consumer_pixelformat = request->consumer_pixelformat;
    snapshot->profile.precision_requested = request->precision_requested;
    snapshot->profile.delta_alpha_key = request->delta_alpha_key;
    snapshot->profile.source_alpha_key = request->source_alpha_key;
    snapshot->profile.configuration_revision = request->configuration_revision;
    snapshot->profile.output_icc = snapshot->output_icc;
    snapshot->profile.keycolor = (*built)->keycolor;
    snapshot->profile.keycolor_reserved = (*built)->keycolor_reserved;
    snapshot->profile.paintable_colors = sixel_dither_lookup_ncolors(*built);
    snapshot->profile.construction = *state;
    *built = NULL;
    *out = snapshot;
    return SIXEL_OK;
}

void
sixel_palette_snapshot_ref(sixel_palette_snapshot_t *snapshot)
{
    if (snapshot != NULL) {
        (void)sixel_atomic_fetch_add_u32(&snapshot->ref, 1u);
    }
}

void
sixel_palette_snapshot_unref(sixel_palette_snapshot_t *snapshot)
{
    sixel_dither_t *built;

    if (snapshot == NULL ||
            sixel_atomic_fetch_sub_u32(&snapshot->ref, 1u) != 1u) {
        return;
    }
    built = snapshot->built;
    sixel_cdef_free(snapshot->output_icc);
    sixel_allocator_free(built->allocator, snapshot);
    sixel_dither_unref(built);
}

sixel_palette_snapshot_profile_t const *
sixel_palette_snapshot_profile(sixel_palette_snapshot_t const *snapshot)
{
    return &snapshot->profile;
}

SIXELSTATUS
sixel_palette_snapshot_clone(sixel_palette_snapshot_t const *snapshot,
    sixel_dither_t **out)
{
    sixel_dither_t const *source;
    sixel_dither_t *copy;
    sixel_palette_entries_view_t bytes;
    sixel_palette_float32_entries_view_t floats;
    sixel_palette_entries_request_t byte_request;
    sixel_palette_float32_entries_request_t float_request;
    SIXELSTATUS status;

    *out = NULL;
    source = snapshot->built;
    copy = NULL;
    status = source->palette->vtbl->get_entries(source->palette, &bytes);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    /* A float view is consumed below only after its provider succeeds. */
    status = source->palette->vtbl->get_entries_float32(source->palette,
                                                       &floats);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_dither_new(&copy, source->ncolors, source->allocator);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    byte_request.entries = bytes.entries;
    byte_request.colors = bytes.entry_count;
    byte_request.depth = bytes.depth;
    status = copy->palette->vtbl->init_entries(copy->palette, &byte_request);
    if (SIXEL_SUCCEEDED(status) && floats.entries != NULL) {
        float_request.entries = floats.entries;
        float_request.colors = floats.entry_count;
        float_request.depth = floats.depth;
        status = copy->palette->vtbl->init_entries_float32(copy->palette,
                                                          &float_request);
    }
    copy->apply_8bit = source->apply_8bit;
    copy->bodyonly = source->bodyonly;
    copy->final_merge_mode = source->final_merge_mode;
    copy->force_palette = source->force_palette;
    copy->keycolor = source->keycolor;
    copy->keycolor_reserved = source->keycolor_reserved;
    copy->indexed_palette_colors = source->indexed_palette_colors;
    copy->lut_policy = source->lut_policy;
    copy->lut_policy_fhedt_first_touch = source->lut_policy_fhedt_first_touch;
    copy->lut_policy_fhedt_first_touch_override =
        source->lut_policy_fhedt_first_touch_override;
    copy->lut_policy_fhedt_refine = source->lut_policy_fhedt_refine;
    copy->lut_policy_fhedt_refine_override =
        source->lut_policy_fhedt_refine_override;
    copy->lut_policy_fhedt_resolution = source->lut_policy_fhedt_resolution;
    copy->lut_policy_fhedt_resolution_override =
        source->lut_policy_fhedt_resolution_override;
    copy->lut_policy_fhedt_shared = source->lut_policy_fhedt_shared;
    copy->lut_policy_fhedt_shared_override =
        source->lut_policy_fhedt_shared_override;
    copy->lut_policy_fhedt_tile_depth = source->lut_policy_fhedt_tile_depth;
    copy->lut_policy_fhedt_tile_depth_override =
        source->lut_policy_fhedt_tile_depth_override;
    copy->lut_policy_fhedt_tile_xy = source->lut_policy_fhedt_tile_xy;
    copy->lut_policy_fhedt_tile_xy_override =
        source->lut_policy_fhedt_tile_xy_override;
    copy->lut_policy_fhedt_use_cache = source->lut_policy_fhedt_use_cache;
    copy->lut_policy_fhedt_use_cache_override =
        source->lut_policy_fhedt_use_cache_override;
    copy->lut_policy_fhedt_use_dist2 = source->lut_policy_fhedt_use_dist2;
    copy->lut_policy_fhedt_use_dist2_override =
        source->lut_policy_fhedt_use_dist2_override;
    memcpy(copy->lut_policy_fhedt_weights, source->lut_policy_fhedt_weights,
        sizeof(copy->lut_policy_fhedt_weights));
    copy->lut_policy_fhedt_weights_override =
        source->lut_policy_fhedt_weights_override;
    copy->lut_policy_override = source->lut_policy_override;
    copy->lut_policy_packing = source->lut_policy_packing;
    copy->lut_policy_packing_override = source->lut_policy_packing_override;
    copy->lut_policy_shared_instance = source->lut_policy_shared_instance;
    copy->lut_policy_shared_instance_override =
        source->lut_policy_shared_instance_override;
    copy->method_for_largest = source->method_for_largest;
    copy->method_for_rep = source->method_for_rep;
    copy->ncolors = source->ncolors;
    copy->optimized = source->optimized;
    copy->origcolors = source->origcolors;
    copy->palette_snap_exact = source->palette_snap_exact;
    copy->prefer_float32 = source->prefer_float32;
    copy->quality_mode = source->quality_mode;
    copy->quantize_model = source->quantize_model;
    copy->reqcolors = source->reqcolors;
    copy->requested_quality_mode = source->requested_quality_mode;
    memcpy(copy->transparent_bgcolor, source->transparent_bgcolor,
        sizeof(copy->transparent_bgcolor));
    copy->transparent_bgcolor_valid = source->transparent_bgcolor_valid;
    copy->use_rgb101_palette = source->use_rgb101_palette;
    copy->pixelformat = snapshot->profile.consumer_pixelformat;
    /* Preserve evaluated ICC codes across a clone. Other output views can
     * be rebuilt from their unrounded working entries. */
    if (SIXEL_SUCCEEDED(status) && copy->use_rgb101_palette) {
        if (snapshot->output_icc != NULL) {
            status = sixel_palette_copy_output_cache(copy->palette,
                                                     source->palette);
        } else {
            status = sixel_palette_prepare_output_definition(copy->palette,
                snapshot->profile.working->space,
                snapshot->profile.output_color_definition,
                snapshot->profile.output_colorspace, NULL);
        }
    }
    if (SIXEL_SUCCEEDED(status) && !snapshot->icc_workspace &&
            copy->lut_policy == SIXEL_LUT_POLICY_FHEDT) {
        /* FHEDT alone promises non-destructive immutable-table retention.
         * Its backend checks representation, signature and sharing options;
         * other policies start with NULL and build their own mutable cache. */
        status = sixel_encoder_apply_lut_filter(copy, copy->pixelformat,
            NULL, source->lookup_policy);
    }
    if (SIXEL_FAILED(status)) {
        sixel_dither_unref(copy);
        return status;
    }
    *out = copy;
    return SIXEL_OK;
}



static void
sixel_debug_print_palette(
    sixel_dither_t /* in */ *dither /* dithering object */
)
{
    sixel_palette_entries_view_t palette_view;
    int i;

    memset(&palette_view, 0, sizeof(palette_view));
    if (dither == NULL) {
        return;
    }

    if (dither->palette == NULL || dither->palette->vtbl == NULL ||
            dither->palette->vtbl->get_entries == NULL) {
        return;
    }
    if (SIXEL_FAILED(dither->palette->vtbl->get_entries(dither->palette,
                                                        &palette_view))
            || palette_view.entries == NULL || palette_view.depth < 3) {
        return;
    }

    fprintf(stderr, "palette:\n");
    for (i = 0; i < (int)palette_view.entry_count;
            ++i) {
        fprintf(stderr, "%d: #%02x%02x%02x\n", i,
                palette_view.entries[i * 3 + 0],
                palette_view.entries[i * 3 + 1],
                palette_view.entries[i * 3 + 2]);
    }
}

/* Keep canonical palette and frame storage available to the writer. Only
 * index resolution borrows the working profile during this encode call. */
static SIXELSTATUS
sixel_encoder_encode_pixels(sixel_encoder_t *encoder, unsigned char *pixels,
    int width, int height, int depth, sixel_dither_t *dither,
    sixel_output_t *output)
{
    SIXELSTATUS status;
    struct sixel_icc_workspace workspace;

    if (encoder->working_icc == NULL || dither == NULL) {
        return sixel_encode(pixels, width, height, depth, dither, output);
    }
    workspace.profile = encoder->working_icc;
    workspace.linear = encoder->working_linear;
    workspace.wire_palette = dither->palette;
    workspace.reuse_fhedt = dither == encoder->dither_cache;
    workspace.readonly_source = dither->pipeline_readonly_pixels;
    dither->icc_workspace = &workspace;
    status = sixel_encode(pixels, width, height, depth, dither, output);
    dither->icc_workspace = NULL;
    return status;
}

/* Only this read-only palette stage can consume the encoder's source
 * directly. Alpha, delta and special output modes keep their usual staging. */
static int
sixel_encoder_metal_float_pixels(sixel_encoder_t const *encoder)
{
#if defined(HAVE_METAL)
    return encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32 &&
        (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        (encoder->lut_policy == SIXEL_LUT_POLICY_5BIT ||
         encoder->lut_policy == SIXEL_LUT_POLICY_6BIT ||
         encoder->lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
         encoder->lut_policy == SIXEL_LUT_POLICY_CERTLUT ||
         encoder->lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
         encoder->lut_policy == SIXEL_LUT_POLICY_VPTREE ||
         encoder->lut_policy == SIXEL_LUT_POLICY_RBC ||
         encoder->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
         encoder->lut_policy == SIXEL_LUT_POLICY_DELAUNAY ||
         encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT) &&
        sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                                         encoder->method_for_diffuse) &&
        encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
        !encoder->sixdelta_enabled && !encoder->fdrcs && !encoder->ormode &&
        !encoder->fuse_macro && encoder->macro_number < 0;
#else
    (void)encoder;
    return 0;
#endif
}

#if defined(HAVE_METAL)
static SIXELSTATUS
sixel_encoder_fhedt_metal_configuration(sixel_encoder_t const *encoder,
    sixel_lookup_policy_configuration_t *settings)
{
    sixel_lookup_policy_prepare_request_t request;

    memset(&request, 0, sizeof(request));
    request.pixelformat = encoder->precision_requested ==
        SIXEL_OPTION_PRECISION_FLOAT32 ? SIXEL_PIXELFORMAT_RGBFLOAT32 :
        SIXEL_PIXELFORMAT_RGB888;
    request.fhedt_resolution = encoder->lut_policy_fhedt_resolution;
    request.fhedt_resolution_override =
        encoder->lut_policy_fhedt_resolution_override;
    request.fhedt_refine = encoder->lut_policy_fhedt_refine;
    request.fhedt_refine_override = encoder->lut_policy_fhedt_refine_override;
    return sixel_lookup_policy_fhedt_resolve_configuration(&request, settings);
}

static void
sixel_encoder_prepare_fhedt_metal(sixel_encoder_t const *encoder)
{
    sixel_lookup_policy_configuration_t settings;

    if (sixel_encoder_fhedt_metal_configuration(encoder, &settings)
            != SIXEL_OK) return;
    if (encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32 &&
            (encoder->method_for_diffuse == SIXEL_DIFFUSE_FS ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_ATKINSON ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_JAJUNI ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_STUCKI ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_BURKES ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA1 ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA2 ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_SIERRA3 ||
             encoder->method_for_diffuse == SIXEL_DIFFUSE_LSO2))
        sixel_gpu_palette_metal_prepare_fhedt_feedback_async(
            encoder->method_for_diffuse, settings.fhedt_resolution,
            settings.fhedt_refine, encoder->reqcolors);
    else if (encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32)
        sixel_lookup_policy_fhedt_metal_float32_prepare_async(
            settings.fhedt_resolution, settings.fhedt_refine,
            encoder->method_for_diffuse);
    else
        sixel_lookup_fhedt_metal_8bit_prepare_async(
            settings.fhedt_resolution, settings.fhedt_refine,
            encoder->method_for_diffuse);
}
#endif

static int
sixel_encoder_metal_byte_pixels(sixel_encoder_t const *encoder)
{
#if defined(HAVE_METAL)
    return encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT &&
        (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        ((encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
          sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                                           encoder->method_for_diffuse)) ||
         (encoder->lut_policy == SIXEL_LUT_POLICY_DELAUNAY &&
          sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                                           encoder->method_for_diffuse)) ||
         (encoder->lut_policy == SIXEL_LUT_POLICY_VPTREE &&
          encoder->method_for_diffuse != SIXEL_DIFFUSE_NONE &&
          sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                                           encoder->method_for_diffuse)) ||
         ((encoder->lut_policy == SIXEL_LUT_POLICY_RBC ||
          encoder->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS) &&
          sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                                           encoder->method_for_diffuse))) &&
        encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT &&
        !encoder->sixdelta_enabled && !encoder->fdrcs && !encoder->ormode &&
        !encoder->fuse_macro && encoder->macro_number < 0;
#else
    (void)encoder;
    return 0;
#endif
}

/* Maximum number of mutable source rows per band for exhaustive CPU
 * palette application. Negative means the method cannot borrow the frame. */
static int
sixel_encoder_readonly_dither_rows(int diffuse)
{
    switch (diffuse) {
    case SIXEL_DIFFUSE_NONE:
    case SIXEL_DIFFUSE_A_DITHER:
    case SIXEL_DIFFUSE_X_DITHER:
    case SIXEL_DIFFUSE_BLUENOISE_DITHER:
        return 0;
    case SIXEL_DIFFUSE_FS:
    case SIXEL_DIFFUSE_BURKES:
    case SIXEL_DIFFUSE_SIERRA1:
    case SIXEL_DIFFUSE_SIERRA2:
        return 2;
    case SIXEL_DIFFUSE_ATKINSON:
    case SIXEL_DIFFUSE_JAJUNI:
    case SIXEL_DIFFUSE_STUCKI:
    case SIXEL_DIFFUSE_SIERRA3:
    case SIXEL_DIFFUSE_LSO2:
        return 3;
    default:
        return -1;
    }
}

static SIXELSTATUS
sixel_encoder_output_without_macro(
    sixel_frame_t       /* in */ *frame,
    sixel_dither_t      /* in */ *dither,
    sixel_output_t      /* in */ *output,
    sixel_encoder_t     /* in */ *encoder,
    int                  frame_no,
    int                  loop_no,
    int                  delay,
    sixel_encoding_planner_t const *planner)
{
    SIXELSTATUS status = SIXEL_OK;
    unsigned char *p;
    int depth;
    enum { message_buffer_size = 2048 };
    char message[message_buffer_size];
    int nwrite;
    int dulation;
    unsigned int remaining_delay;
    unsigned int target_delay;
    unsigned char *pixbuf;
    int width = 0;
    int height = 0;
    int pixelformat = 0;
    int multiframe;
    size_t size;
    int frame_colorspace = SIXEL_COLORSPACE_SRGB;
    int output_colorspace;
    sixel_encode_session_t session;
    SIXELSTATUS binding_status;
    int borrowed, published, gpu_source, metal_input, workspace_input;
    int lookup_none_readonly;
    int work_rows;

    status = sixel_output_publish_prepared(output, &published);
    if (published)
        return status;
    memset(&session, 0, sizeof(session));
    p = NULL;
    borrowed = dither->resident_indexed || sixel_output_is_resolve_only(output);
    output_colorspace = SIXEL_COLORSPACE_SRGB;
    if (encoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_output_without_macro: encoder object is null.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    gpu_source = dither->gpu_policy == SIXEL_GPU_POLICY_FORCE &&
        dither->method_for_diffuse == SIXEL_DIFFUSE_NONE &&
        encoder->working_icc == NULL &&
        sixel_frame_get_gpu_pixels(sixel_frame_as_interface(frame)) != NULL;
    borrowed |= gpu_source;

    output_colorspace = encoder->output_colorspace;

    if (encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT) {
        if (encoder->force_palette || dither->use_rgb101_palette ||
                encoder->reserved_palette_count != 0u) {
            /* Keep every explicitly requested palette slot available. */
            sixel_dither_set_optimize_palette(dither, 0);
        } else {
            sixel_dither_set_optimize_palette(dither, 1);
        }
    }

    pixelformat = sixel_frame_format(frame);
    frame_colorspace = sixel_frame_get_colorspace(frame);
    workspace_input = SIXEL_WORKFORMAT_IS_FLOAT32(pixelformat) &&
        frame_colorspace == encoder->working->space &&
        (dither->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
         dither->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
        sixel_encoder_workspace_metal_apply(encoder) &&
        !sixel_encoder_frame_has_transparent_mask(frame);
    borrowed |= workspace_input;
    metal_input = sixel_encoder_metal_float_pixels(encoder) &&
        pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
        (dither->lut_policy == SIXEL_LUT_POLICY_5BIT ||
         dither->lut_policy == SIXEL_LUT_POLICY_6BIT ||
         dither->lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
         dither->lut_policy == SIXEL_LUT_POLICY_CERTLUT ||
         dither->lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
         dither->lut_policy == SIXEL_LUT_POLICY_VPTREE ||
         dither->lut_policy == SIXEL_LUT_POLICY_RBC ||
         dither->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
         dither->lut_policy == SIXEL_LUT_POLICY_DELAUNAY ||
         dither->lut_policy == SIXEL_LUT_POLICY_FHEDT) &&
        sixel_gpu_palette_supports_rgbf32(dither->lut_policy,
                                         dither->method_for_diffuse) &&
        !sixel_encoder_frame_has_transparent_mask(frame) &&
        sixel_frame_metal_pixels(frame, sixel_frame_get_pixels(frame)) != NULL;
#if defined(HAVE_METAL)
    /* The retained delta pass reads the prepared frame and publishes
     * indexes and omissions in its own shared planes. Bind native FP32
     * storage directly rather than staging it through two full-frame copies. */
    if (!metal_input && encoder->sixdelta_enabled &&
            pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
            frame_colorspace == SIXEL_COLORSPACE_SRGB &&
            sixel_gpu_retained_metal_float32_supports(dither->lut_policy,
                dither->method_for_diffuse) &&
            (dither->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
             dither->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            !sixel_encoder_frame_has_transparent_mask(frame)) {
        metal_input = sixel_frame_metal_pixels(frame,
            sixel_frame_get_pixels(frame)) != NULL;
    }
#endif
    if (!metal_input && pixelformat == SIXEL_PIXELFORMAT_RGB888 &&
            sixel_encoder_metal_byte_pixels(encoder) &&
            !sixel_encoder_frame_has_transparent_mask(frame)) {
        metal_input = sixel_frame_metal_pixels(frame,
            sixel_frame_get_pixels(frame)) != NULL;
    }
    /* Resolve-only playback can hand the native working frame to the
     * indexed provider while R owns the frame and its palette. */
    if (sixel_output_is_resolve_only(output) &&
            pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
            !sixel_encoder_frame_has_transparent_mask(frame)) {
        metal_input = sixel_frame_metal_pixels(frame,
            sixel_frame_get_pixels(frame)) != NULL;
    }
    /* Native K-means uses CPU palette application. Spatial diffusion
     * keeps corrected samples in rows and clamps against the source. */
    work_rows = sixel_encoder_readonly_dither_rows(dither->method_for_diffuse);
    lookup_none_readonly = !borrowed && !metal_input &&
        ((pixelformat == SIXEL_PIXELFORMAT_RGBFLOAT32 &&
          frame_colorspace == SIXEL_COLORSPACE_SRGB &&
          encoder->working_icc == NULL) ||
         (pixelformat == SIXEL_PIXELFORMAT_LINEARRGBFLOAT32 &&
          frame_colorspace == SIXEL_COLORSPACE_SRGB_LINEAR &&
          (encoder->working_icc != NULL || encoder->clustering_icc != NULL) &&
          dither->keycolor >= 0)) &&
        dither->use_rgb101_palette && !dither->apply_8bit &&
        dither->gpu_policy == SIXEL_GPU_POLICY_OFF &&
        dither->lut_policy == SIXEL_LUT_POLICY_NONE &&
        work_rows >= 0 &&
        (work_rows == 0 ||
         (encoder->output_gamut_diffusion == SIXEL_TARGET_COLOR_AIM_SOURCE &&
          !dither->diffuse_on_gpu)) &&
        (dither->keycolor < 0
         ? !sixel_encoder_frame_has_transparent_mask(frame)
         : (dither->keycolor < SIXEL_PALETTE_MAX &&
            sixel_encoder_shared_masked_kmeans(encoder) &&
            sixel_encoder_frame_has_transparent_mask(frame))) &&
        sixel_encoder_gpu_kmeans(encoder) &&
        !encoder->sixdelta_enabled && !encoder->residual_enabled &&
        !sixel_encoder_refresh_enabled(encoder) &&
        !encoder->fdrcs && !encoder->ormode && !encoder->output_is_png &&
        (sixel_frame_metal_pixels(frame, sixel_frame_get_pixels(frame)) ||
         sixel_frame_get_gpu_pixels(sixel_frame_as_interface(frame)));
    borrowed |= metal_input || lookup_none_readonly;
    status = sixel_encoder_set_encoder_core_format(output,
                                             pixelformat,
                                             frame_colorspace,
                                             output_colorspace);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_dither_set_pixelformat(dither, pixelformat);
    depth = sixel_helper_compute_depth(pixelformat);
    if (depth < 0) {
        status = SIXEL_LOGIC_ERROR;
        nwrite = sixel_compat_snprintf(
            message,
            sizeof(message),
            "sixel_encoder_output_without_macro: "
            "sixel_helper_compute_depth(%08x) failed.",
            pixelformat);
        if (nwrite > 0) {
            sixel_helper_set_additional_message(message);
        }
        goto end;
    }

    width = sixel_frame_get_width(frame);
    height = sixel_frame_get_height(frame);
    multiframe = sixel_frame_get_multiframe(frame);
    status = sixel_pixelformat_buffer_bytes(width, height, pixelformat,
                                           &size);
    if (SIXEL_FAILED(status)) {
        sixel_helper_set_additional_message(
            "sixel_encoder_output_without_macro: "
            "invalid source frame size.");
        status = SIXEL_BAD_INPUT;
        goto end;
    }

    sixel_encoder_log_stage(encoder,
                            frame,
                            "encode",
                            "worker",
                            "start",
                            "size=%dx%d fmt=%08x dst_cs=%d",
                            width,
                            height,
                            pixelformat,
                            output_colorspace);

    p = borrowed ? sixel_frame_get_pixels(frame)
        : (unsigned char *)sixel_allocator_malloc(encoder->allocator, size);
    if (p == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_output_without_macro: "
            "sixel_allocator_malloc() failed.");
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    if (delay > 0 && !encoder->fignore_delay && !encoder->fstatic &&
                encoder->presentation == NULL) {
        sixel_trace_topic_message(
            "lifecycle",
            "frame delay check: frame_no=%d loop_no=%d "
            "delay_cs=%d ignore=%d static=%d",
            frame_no,
            loop_no,
            delay,
            encoder->fignore_delay,
            encoder->fstatic);
        remaining_delay = sixel_encoder_compute_remaining_delay_usec(
            output,
            delay,
            &dulation,
            &target_delay);
        sixel_trace_topic_message(
            "lifecycle",
            "frame delay timing: frame_no=%d loop_no=%d "
            "measured_usec=%d target_usec=%u",
            frame_no,
            loop_no,
            dulation,
            target_delay);
        if (remaining_delay > 0u) {
            sixel_trace_topic_message(
                "lifecycle",
                "frame delay sleep: frame_no=%d loop_no=%d sleep_usec=%u",
                frame_no,
                loop_no,
                remaining_delay);
            status = sixel_encoder_wait_delay_with_cancel(encoder,
                                                          remaining_delay);
            if (status != SIXEL_OK) {
                goto end;
            }
        }
    }

    pixbuf = sixel_frame_get_pixels(frame);
    if (!borrowed) memcpy(p, pixbuf, size);
    /* The frame stays alive until synchronous palette application returns. */
    dither->pipeline_metal_frame = metal_input ? frame : NULL;
    dither->pipeline_readonly_pixels = lookup_none_readonly;

    if (sixel_encoder_is_cancel_requested(encoder) != 0) {
        goto end;
    }

    if (planner != NULL && dither != NULL) {
        dither->pipeline_pin_threads = planner->pipeline_pin_threads;
    }
    sixel_encoder_update_dither_frame_context(dither,
                                              frame_no,
                                              loop_no,
                                              multiframe);
    if (sixel_encoder_6delta_accumulation_requested(encoder) &&
            encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
            output_colorspace == SIXEL_COLORSPACE_SRGB && !encoder->ormode &&
            sixel_encoder_resolve_6delta_plane(encoder, width, height,
                &session.plane_width, &session.plane_height,
                &session.origin_x, &session.origin_y)) {
        if (!encoder->accumulation_valid ||
                encoder->accumulation_width != session.plane_width ||
                encoder->accumulation_height != session.plane_height ||
                encoder->accumulation_color_definition !=
                    encoder->output_color_definition ||
                encoder->accumulation_colorspace != output_colorspace) {
            status = sixel_encoder_reset_6delta_plane(encoder,
                session.plane_width, session.plane_height);
            if (SIXEL_FAILED(status)) goto end;
            /* A configured plane may contain only invalid holes. The per-
             * pixel validity, not this geometry flag, permits delta keeps. */
            encoder->accumulation_valid = 1;
        }
        session.plane = encoder->retained_plane;
        session.record_paint = encoder->presentation != NULL &&
            encoder->presentation->video_pair;
        if (session.record_paint) {
            status = sixel_presentation_capture_owned(encoder->presentation,
                width, height);
            if (SIXEL_FAILED(status)) goto end;
        }
        session.cancel = sixel_encoder_loader_cancel;
        session.cancel_context = encoder;
        sixel_output_bind_session(output, &session);
    }
    status = sixel_encoder_bind_transparent_mask(encoder, dither, frame);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_bind_target_color(encoder, dither);
    }
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    dither->pipeline_6delta_metric = sixel_encoder_delta_metric(encoder);
    dither->pipeline_6delta_compare = encoder->sixdelta_compare;
    dither->pipeline_6delta_byte_weight =
        sixel_encoder_byte_weight_active(encoder, dither->method_for_diffuse)
            ? encoder->byte_weight : 0u;
    if (encoder->residual_enabled || sixel_encoder_refresh_enabled(encoder)) {
        dither->pipeline_residual_mask = encoder->residual_state.mask;
    }
    status = (gpu_source || workspace_input) ?
        sixel_encode_with_frame(p, width, height, depth, dither, output,
                                frame) :
        sixel_encoder_encode_pixels(encoder, p, width, height, depth,
                                    dither, output);
    if (status != SIXEL_OK) {
        goto end;
    }
    if (lookup_none_readonly &&
            dither->method_for_diffuse != SIXEL_DIFFUSE_NONE) {
        if (work_rows > height)
            work_rows = height;
        sixel_trace_topic_message("dither_contract",
            "LSXFP32APPLY1|backend=cpu|lookup=none|input=shared|"
            "frame_copy_bytes=0|dither=%s|work_bytes_per_band=%"
            SIXEL_PRI_SIZE "|width=%d|height=%d",
            sixel_encoder_dither_diffuse_name(dither->method_for_diffuse),
            SIXEL_PRINTF_SIZE((size_t)width * 3u * sizeof(float) * work_rows),
            width, height);
    } else if (lookup_none_readonly) {
        sixel_trace_topic_message("dither_contract",
            "LSXFP32APPLY1|backend=cpu|lookup=none|input=shared|"
            "input_copy_bytes=0|width=%d|height=%d", width, height);
    }
    if (encoder->palette_output != NULL && !dither->use_rgb101_palette) {
        status = sixel_encoder_capture_palette(
            encoder,
            dither,
            frame_colorspace);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    if (session.committed) {
        encoder->sixdelta_refinement_needed = session.stats.refinement_needed;
        encoder->sixdelta_painted_pixels = session.stats.painted_pixels;
        if (session.record_paint) {
            memcpy(encoder->presentation->ordinary_paint, session.stats.paint,
                session.stats.paint_size);
        }
    } else {
        status = sixel_encoder_update_accumulation_from_frame(encoder,
            frame, dither);
        /* A frame it cannot retain, such as high color, drops the plane. */
        session.plane = encoder->retained_plane;
    }
    if (SIXEL_FAILED(status)) {
        goto end;
    }

end:
    if (output != NULL) sixel_output_bind_session(output, NULL);
    sixel_retained_update_unref(session.update);
    if (session.plane != NULL) {
        /* Migration can replace storage even before output, and GPU commit
         * swaps the active allocation. Rebind before residual analysis or
         * another legacy path can read these aliases; never copy the canvas. */
        binding_status = sixel_retained_plane_legacy_rebind(session.plane,
            &encoder->accumulation_pixels, &encoder->accumulation_valid_mask);
        if (status == SIXEL_OK) status = binding_status;
    }
    if (SIXEL_FAILED(status) &&
            (session.partial_output || session.committed)) {
        (void)sixel_encoder_invalidate_6delta_plane_owned(encoder);
    }
    if (SIXEL_SUCCEEDED(status)) {
        sixel_encoder_log_stage(encoder,
                                frame,
                                "encode",
                                "worker",
                                "finish",
                                "size=%dx%d",
                                width,
                                height);
    }
    if (output != NULL) {
        (void)sixel_encoder_set_encoder_core_format(output,
                                              pixelformat,
                                              frame_colorspace,
                                              output_colorspace);
    }
    dither->pipeline_metal_frame = NULL;
    dither->pipeline_readonly_pixels = 0;
    if (!borrowed && p != NULL) {
        sixel_allocator_free(encoder->allocator, p);
    }

    return status;
}


static SIXELSTATUS
sixel_encoder_output_with_macro(
    sixel_frame_t   /* in */ *frame,
    sixel_dither_t  /* in */ *dither,
    sixel_output_t  /* in */ *output,
    sixel_encoder_t /* in */ *encoder,
    int              frame_no,
    int              loop_no,
    int              delay,
    sixel_encoding_planner_t const *planner)
{
    SIXELSTATUS status = SIXEL_OK;
    enum { message_buffer_size = 256 };
    char buffer[message_buffer_size];
    int nwrite;
    int dulation;
    unsigned int remaining_delay;
    unsigned int target_delay;
    int width;
    int height;
    int pixelformat;
    int multiframe;
    int depth;
    size_t size = 0;
    int frame_colorspace = SIXEL_COLORSPACE_SRGB;
    int output_colorspace;
    unsigned char *converted = NULL;
    sixel_allocator_t *allocator;

    if (frame == NULL || output == NULL || encoder == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    allocator = encoder->allocator;
    output_colorspace = encoder->output_colorspace;

    width = sixel_frame_get_width(frame);
    height = sixel_frame_get_height(frame);
    multiframe = sixel_frame_get_multiframe(frame);
    pixelformat = sixel_frame_format(frame);
    depth = sixel_helper_compute_depth(pixelformat);
    if (depth < 0) {
        status = SIXEL_LOGIC_ERROR;
        sixel_helper_set_additional_message(
            "sixel_encoder_output_with_macro: "
            "sixel_helper_compute_depth() failed.");
        goto end;
    }

    frame_colorspace = sixel_frame_get_colorspace(frame);
    status = sixel_pixelformat_buffer_bytes(width, height, pixelformat,
                                           &size);
    if (SIXEL_FAILED(status)) {
        sixel_helper_set_additional_message(
            "sixel_encoder_output_with_macro: "
            "invalid source frame size.");
        status = SIXEL_BAD_INPUT;
        goto end;
    }
    converted = (unsigned char *)sixel_allocator_malloc(
        allocator, size);
    if (converted == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_output_with_macro: "
            "sixel_allocator_malloc() failed.");
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }

    memcpy(converted, sixel_frame_get_pixels(frame), size);
    status = sixel_encoder_set_encoder_core_format(output,
                                             pixelformat,
                                             frame_colorspace,
                                             output_colorspace);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    /*
     * Static loaders can report loop one even for their only frame.  Such
     * an image has no previous definition to replay.  Only multiframe
     * input may reuse macros from an earlier animation loop.
     */
    if (loop_no == 0 || !multiframe) {
        if (encoder->macro_number >= 0) {
            nwrite = sixel_compat_snprintf(
                buffer,
                sizeof(buffer),
                "\033P%d;0;1!z",
                encoder->macro_number);
        } else {
            nwrite = sixel_compat_snprintf(
                buffer,
                sizeof(buffer),
                "\033P%d;0;1!z",
                frame_no);
        }
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_output_with_macro: command format failed.");
            goto end;
        }
        nwrite = sixel_write_callback(buffer,
                                      (int)strlen(buffer),
                                      &encoder->outfd);
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_output_with_macro: "
                "sixel_write_callback() failed.");
            goto end;
        }
        if (planner != NULL && dither != NULL) {
            dither->pipeline_pin_threads =
                planner->pipeline_pin_threads;
        }
        sixel_encoder_update_dither_frame_context(dither,
                                                  frame_no,
                                                  loop_no,
                                                  multiframe);
        status = sixel_encoder_bind_transparent_mask(encoder,
                                                     dither,
                                                     frame);
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_encoder_bind_target_color(encoder, dither);
        }
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_encoder_encode_pixels(encoder, converted, width,
            height, depth, dither, output);
        if (SIXEL_FAILED(status)) {
            goto end;
        }

        nwrite = sixel_write_callback("\033\\", 2, &encoder->outfd);
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_output_with_macro: "
                "sixel_write_callback() failed.");
            goto end;
        }
    }
    if (encoder->macro_number < 0) {
        nwrite = sixel_compat_snprintf(
            buffer,
            sizeof(buffer),
            "\033[%d*z",
            frame_no);
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_output_with_macro: command format failed.");
        }
        nwrite = sixel_write_callback(buffer,
                                      (int)strlen(buffer),
                                      &encoder->outfd);
        if (nwrite < 0) {
            status = (SIXEL_LIBC_ERROR | (errno & 0xff));
            sixel_helper_set_additional_message(
                "sixel_encoder_output_with_macro: "
                "sixel_write_callback() failed.");
            goto end;
        }
        if (delay > 0 && !encoder->fignore_delay && !encoder->fstatic &&
                encoder->presentation == NULL) {
            sixel_trace_topic_message(
                "lifecycle",
                "frame delay check: frame_no=%d loop_no=%d "
                "delay_cs=%d ignore=%d static=%d",
                frame_no,
                loop_no,
                delay,
                encoder->fignore_delay,
                encoder->fstatic);
            remaining_delay = sixel_encoder_compute_remaining_delay_usec(
                output,
                delay,
                &dulation,
                &target_delay);
            sixel_trace_topic_message(
                "lifecycle",
                "frame delay timing: frame_no=%d loop_no=%d "
                "measured_usec=%d target_usec=%u",
                frame_no,
                loop_no,
                dulation,
                target_delay);
            if (remaining_delay > 0u) {
                sixel_trace_topic_message(
                    "lifecycle",
                    "frame delay sleep: frame_no=%d loop_no=%d sleep_usec=%u",
                    frame_no,
                    loop_no,
                    remaining_delay);
                status = sixel_encoder_wait_delay_with_cancel(encoder,
                                                              remaining_delay);
                if (status != SIXEL_OK) {
                    goto end;
                }
            }
        }
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_update_accumulation_from_frame(encoder,
                                                              frame,
                                                              dither);
    }

end:
    (void)sixel_encoder_set_encoder_core_format(output,
                                          pixelformat,
                                          frame_colorspace,
                                          output_colorspace);
    sixel_allocator_free(allocator, converted);

    return status;
}


static SIXELSTATUS
sixel_encoder_frame_job_prepare(
    sixel_encoder_frame_job_t *job,
    sixel_encoder_t *encoder,
    sixel_frame_t   *frame,
    sixel_output_t  *output,
    sixel_encoder_frame_handoff_meta_t *metadata,
    sixel_encoder_frame_pipeline_t *pipeline, int auto_latest)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_encoding_planner_t *planner;
    int palette_ready;
    int sampling_required;
    int clip_active;
    int current_pixelformat;
    int current_colorspace;
    int expand_palette_or_gray;
    sixel_palette_sampling_policy_t sampling_policy;
    sixel_palette_sampling_resolver_input_t sampling_input;
    sixel_palette_sampling_selection_t sampling_selection;
    sixel_palette_quantizer_selection_t quantizer_preflight;
    sixel_palette_binning_policy_t binning_policy;
    sixel_palette_policy_origin_t binning_origin;
    sixel_thread_budget_scope_t prepare_budget;
    int prepare_scoped;

    job->active = 0;
    job->frame = frame;
    prepare_scoped = 0;
    memset(&prepare_budget, 0, sizeof(prepare_budget));
    if (encoder == NULL || frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->reserved_palette_count != 0u &&
            (sixel_frame_format(frame) &
                SIXEL_FORMATTYPE_PALETTE) != 0) {
        sixel_helper_set_additional_message(
            "reserved palette requires direct-color input.");
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_encoder_resolve_working_geometry(encoder, frame);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    /* A PNG destination must not prepare a delta palette on a fresh
     * snapshot canvas, even if private state bypassed option validation. */
    status = sixel_encoder_validate_delta_png(encoder->sixdelta_enabled,
        encoder->output_is_png);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    status = sixel_encoder_validate_output_definition_frame(encoder, frame);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    binning_policy = SIXEL_PALETTE_BINNING_AUTO;
    binning_origin = SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT;
    memset(&quantizer_preflight, 0, sizeof(quantizer_preflight));
    status = sixel_encoder_resolve_requested_binning(
        encoder, &binning_policy, &binning_origin);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    memset(&job->context, 0, sizeof(job->context));
    job->context.encoder = encoder;
    job->context.pipeline = pipeline;
    job->context.independent = pipeline != NULL && pipeline->independent;
#if defined(HAVE_METAL)
    if (job->context.independent)
        job->context.metal_slot = job->metal_slot;
#endif
    job->context.sequence = metadata != NULL ? metadata->sequence : 0;
    job->context.frame = frame;
    /* Fixed palettes must not receive a YCbCr source through the
     * fallback sample stream. Keep the established RGB source path. */
    if (metadata != NULL && metadata->palette_source.frame != NULL &&
        (encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT ||
         !sixel_pixelformat_is_ycbcr(sixel_frame_get_pixelformat(
             metadata->palette_source.frame)))) {
        job->context.palette_source = &metadata->palette_source;
    }
    job->context.output = output;
    job->context.status = SIXEL_FALSE;
    job->context.dither = NULL;
    job->context.height = 0;
    job->context.is_animation = 0;
    job->context.nwrite = 0;
    job->context.fn_write = sixel_write_callback;
    job->context.write_callback = sixel_write_callback;
    job->context.scroll_callback = sixel_write_callback;
    job->context.write_priv = &encoder->outfd;
    job->context.scroll_priv = &encoder->outfd;
    job->context.async_dither = NULL;
    job->context.palette_job_started = 0;
    job->context.palette_job_initialized = 0;
    job->context.palette_job_failure_stage = SIXEL_PALETTE_JOB_FAILURE_NONE;
    job->context.palette_job_failure_status = SIXEL_OK;
    job->context.palette_ready = 0;
    job->context.planner = NULL;
    job->context.clip_active = 0;
    sixel_encoder_filter_plan_init(&job->context.pre_plan);
    sixel_encoder_filter_plan_init(&job->context.post_plan);
    memset(&job->context.resize_config, 0, sizeof(job->context.resize_config));
    memset(&job->context.clip_config, 0, sizeof(job->context.clip_config));
    memset(&job->context.colors_config, 0, sizeof(job->context.colors_config));
    memset(&job->context.gradient_config, 0,
           sizeof(job->context.gradient_config));
    memset(&job->context.dither_config, 0, sizeof(job->context.dither_config));
    sixel_palette_frame_state_init(&job->context.palette);
    job->context.palette.delta_alpha_key = job->delta_alpha_key;
    sixel_sample_stream_init(&job->context.samples);
    sixel_palette_policy_resolution_init(
        &job->context.palette.sampling,
        encoder->palette_sampling_policy,
        encoder->palette_sampling_policy == SIXEL_PALETTE_SAMPLING_AUTO
            ? SIXEL_PALETTE_POLICY_ORIGIN_AUTO
            : SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT);
    sixel_palette_policy_resolution_init(
        &job->context.palette.quantizer,
        encoder->quantize_model,
        encoder->quantize_model == SIXEL_QUANTIZE_MODEL_AUTO
            ? SIXEL_PALETTE_POLICY_ORIGIN_AUTO
            : SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT);
    sixel_palette_binning_state_init(
        &job->context.palette.binning,
        binning_policy,
        binning_origin);
    job->context.current_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    job->context.current_colorspace = SIXEL_COLORSPACE_SRGB;
    if (metadata != NULL) {
        job->context.frame_no = metadata->frame_no;
        job->context.loop_no = metadata->loop_no;
        job->context.delay = metadata->delay;
        job->context.multiframe = metadata->multiframe;
        /*
         * Frame metadata can be carried out-of-band in pipeline mode.
         * Only private work frames may mirror the job timeline. A replay
         * loader can already be publishing a later loop on a shared frame;
         * writing an earlier job here corrupts the loader's next callback.
         * Shared pixels remain zero-copy and the job owns its timeline.
         */
        if (!sixel_encoder_frame_get_handoff_shareable(frame)) {
            sixel_frame_set_frame_no(frame, job->context.frame_no);
            sixel_frame_set_loop_count(frame, job->context.loop_no);
            sixel_frame_set_delay(frame, job->context.delay);
            sixel_frame_set_multiframe(frame, job->context.multiframe);
        }
    } else {
        job->context.frame_no = sixel_frame_get_frame_no(frame);
        job->context.loop_no = sixel_frame_get_loop_no(frame);
        job->context.delay = sixel_frame_get_delay(frame);
        job->context.multiframe = sixel_frame_get_multiframe(frame);
    }
    /* Each static frame is a new input, including direct encode_frame()
     * calls. Reload its map under the current loader/precision request;
     * the fixed-palette cache is only reusable within an animation. */
    if (!job->context.multiframe) {
        sixel_encoder_clear_dither_cache(encoder);
    }
    if (encoder != NULL && encoder->logger != NULL &&
            !job->context.independent) {
        sixel_timeline_logger_set_frame_context(encoder->logger,
                                       job->context.frame_no,
                                       job->context.loop_no,
                                       job->context.multiframe);
    }

    if (encoder != NULL) {
        /*
         * Hold a reference while the planner and filters manipulate encoder
         * state.  The caller may not have incremented the count, so balance
         * the release in the common cleanup path at the end of this
         * function.
         */
        sixel_encoder_ref(encoder);
    }
    /* From here on, sixel_encoder_frame_job_finish() owns the cleanup. */
    job->active = 1;
    if (encoder != NULL) {
        job->context.planner = job->context.independent
            ? &job->planner : &encoder->planner;
    }
    planner = job->context.planner;
    if (planner != NULL) {
        sixel_encoding_planner_reset_for_frame(planner);
    }

    /* Reject before palette work can query the controlling terminal for
     * DRCS geometry. The initialized context owns normal failure cleanup. */
    status = sixel_encoder_validate_delta_drcs(encoder->sixdelta_enabled,
                                               encoder->fdrcs);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    if (encoder->gamut_mapper != NULL) {
        status = sixel_encoder_frame_clone(frame, encoder->allocator,
            &job->context.frame);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    /* Resolve packed storage before sampling, geometry or P3 application.
     * Keep unsupported modes on their existing path. Alpha metadata, rather
     * than the output clear/keep request, owns source interpretation. The
     * frame helper promotes fractional arithmetic even under a byte request;
     * exact byte jobs keep RGB888 and their byte palette/application path. */
    if (sixel_encoder_unpack_alpha_candidate(encoder, job->context.frame)) {
        status = sixel_frame_unpack_alpha(job->context.frame, encoder->bgcolor,
            encoder->prefer_float32 ||
            encoder->output_color_definition !=
                SIXEL_PALETTE_OUTPUT_LEGACY ||
            encoder->working->space != SIXEL_COLORSPACE_SRGB ||
            (encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR &&
             sixel_encoder_cluster_space(encoder) != SIXEL_COLORSPACE_SRGB),
            sixel_encoder_shared_masked_kmeans(encoder));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    status = sixel_encoder_validate_output_definition_frame(encoder,
        job->context.frame);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    status = sixel_encoder_promote_pal8_transparent_for_geometry(
        encoder,
        job->context.frame);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    if (encoder->gamut_mapper != NULL) {
        status = sixel_frame_convert_workformat(job->context.frame,
            sixel_pixelformat_for_colorspace(
                sixel_frame_get_colorspace(job->context.frame), 1));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    /* Delta refresh with RGB101 requires a float working frame. An
     * adaptive palette can choose RGB101 from -X alone while Auto
     * would otherwise leave an sRGB frame in RGB888. Other working
     * spaces already convert through their own planned path. Indexed and
     * gray shortcuts need expansion before palette application. */
    current_pixelformat = sixel_frame_format(job->context.frame);
    expand_palette_or_gray = (current_pixelformat &
        (SIXEL_FORMATTYPE_PALETTE | SIXEL_FORMATTYPE_GRAYSCALE)) &&
        (encoder->prefer_float32 ||
         encoder->working->space != SIXEL_COLORSPACE_SRGB ||
         encoder->output_colorspace != SIXEL_COLORSPACE_SRGB ||
         encoder->output_color_definition != SIXEL_PALETTE_OUTPUT_LEGACY);
    if (sixel_encoder_float_refresh_supported(encoder) &&
            (expand_palette_or_gray ||
             (current_pixelformat == SIXEL_PIXELFORMAT_RGB888 &&
              encoder->working->space == SIXEL_COLORSPACE_SRGB &&
              sixel_encoder_cluster_space(encoder) !=
                  SIXEL_COLORSPACE_SRGB &&
              sixel_encoder_rgb101_frame(encoder, job->context.frame)))) {
        status = sixel_frame_convert_workformat(job->context.frame,
            sixel_pixelformat_for_colorspace(
                sixel_frame_get_colorspace(job->context.frame), 1));
        if (SIXEL_FAILED(status)) goto end;
    }

    /*
     * Analyze frame work before resolving sampling.  Thread allocation is a
     * later step and consumes the resolved policy; it does not choose which
     * pixels represent palette construction.
     */
    if (planner != NULL) {
        sixel_encoding_planner_analyze(planner, encoder, job->context.frame);
    }

    current_pixelformat = sixel_frame_format(job->context.frame);
    current_colorspace = sixel_frame_get_colorspace(job->context.frame);

    sampling_required = 1;
    if (encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT) {
        sampling_required = 0;
    } else if ((current_pixelformat & SIXEL_FORMATTYPE_PALETTE) != 0
            && planner != NULL
            && planner->scale_active == 0
            && sixel_frame_get_palette(job->context.frame) != NULL
            && sixel_frame_get_ncolors(job->context.frame) > 0
            && sixel_frame_get_ncolors(job->context.frame)
                <= sixel_encoder_palette_capacity(encoder)) {
        sampling_required = 0;
    }
    if (sampling_required != 0) {
        status = sixel_encoder_select_palette_quantizer(
            encoder,
            &job->context.palette,
            &quantizer_preflight);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        sampling_input.requested =
            (sixel_palette_sampling_policy_t)
                encoder->palette_sampling_policy;
        sampling_input.adaptive_eligible =
            sixel_encoding_palette_job_eligible(encoder, job->context.frame);
        status = sixel_palette_sampling_select(&sampling_input,
                                                &sampling_selection);
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_palette_sampling_resolve(
                &job->context.palette,
                sampling_selection.effective,
                sampling_selection.source,
                sampling_selection.reason);
        }
    } else {
        status = sixel_palette_policy_mark_bypassed(
            &job->context.palette.sampling);
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_palette_policy_mark_bypassed(
                &job->context.palette.quantizer);
        }
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_palette_binning_mark_bypassed(
                &job->context.palette.binning);
        }
    }
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    /* Construction on Metal does not change native CPU application or
     * latest-snapshot admission. Byte GPU controllers retain their existing
     * scheduling contract; selection still observes completed snapshots. */
    job->context.latest = pipeline != NULL &&
        pipeline->palette_store != NULL && sampling_required &&
        (pipeline->playback != NULL || job->context.multiframe) &&
        !encoder->fstatic &&
        (sixel_encoder_gpu_apply_policy(encoder,
             sixel_encoder_rgb101_frame(encoder, job->context.frame)) ==
                SIXEL_GPU_POLICY_OFF ||
         (pipeline->independent && pipeline->playback != NULL &&
          pipeline->policy.options.palette == SIXEL_THREADING_PALETTE_LATEST &&
          !encoder->prefer_float32 &&
          encoder->working->space == SIXEL_COLORSPACE_SRGB &&
          encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY)) &&
        !encoder->fdrcs &&
        encoder->presentation == NULL && encoder->progressive_context == NULL &&
        !encoder->fuse_macro && encoder->macro_number < 0;
    job->context.auto_eligible = job->context.latest &&
        pipeline->policy.options.palette == SIXEL_THREADING_PALETTE_AUTO;
    if (job->context.auto_eligible) {
        job->context.latest = auto_latest;
    }
    job->context.configuration_revision = encoder->configuration_revision;

    sampling_policy = job->context.palette.sampling.phase ==
            SIXEL_PALETTE_POLICY_RESOLVED
        ? (sixel_palette_sampling_policy_t)
            job->context.palette.sampling.effective
        : SIXEL_PALETTE_SAMPLING_FULL_FRAME;
    if (planner != NULL) {
        status = sixel_encoding_planner_schedule(planner,
                                                 encoder,
                                                 job->context.frame,
                                                 sampling_policy);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    palette_ready = sixel_encoding_palette_job_ready(encoder,
                                                     planner,
                                                     job->context.frame);
    if (planner != NULL) {
        sixel_encoding_planner_replan(planner,
                                      encoder,
                                      job->context.frame,
                                      palette_ready);
    }
    clip_active = (planner != NULL) ? planner->clip_active
        : (encoder->clipwidth > 0 && encoder->clipheight > 0);
    if (planner != NULL) {
        planner->palette_latest = job->context.latest;
    }
    if (encoder->verbose && !job->context.latest) {
        sixel_encoding_planner_dump(planner, encoder, job->context.frame,
                                    palette_ready);
    }

    /* Every DAG node borrows this job's schedule, including early palette
     * launch. A later prepare may replace the encoder's planner. */
    if (planner != NULL) {
        job->planner = *planner;
        planner = &job->planner;
        job->context.planner = planner;
    }

    job->context.palette_ready = palette_ready;
    job->context.clip_active = clip_active;
    job->context.current_pixelformat = current_pixelformat;
    job->context.current_colorspace = current_colorspace;

    /*
     * DAG layout:
     *   load -> palette_launch -> preplan -> palette_collect -> dither
     *                         \________________^                 -> output
     *
     * Palette launch finishes all loaded-frame sampling before preplan may
     * mutate the frame. An asynchronous palette build can still overlap
     * preplan after sampling has completed.
     */
    job->nodes[SIXEL_DAG_NODE_LOAD].label = "load";
    job->nodes[SIXEL_DAG_NODE_LOAD].deps = 0u;
    job->nodes[SIXEL_DAG_NODE_LOAD].done = 0u;
    job->nodes[SIXEL_DAG_NODE_LOAD].run = sixel_encode_dag_node_load;

    job->nodes[SIXEL_DAG_NODE_PALETTE_LAUNCH].label = "palette_launch";
    job->nodes[SIXEL_DAG_NODE_PALETTE_LAUNCH].deps =
        (1u << SIXEL_DAG_NODE_LOAD);
    job->nodes[SIXEL_DAG_NODE_PALETTE_LAUNCH].done = 0u;
    job->nodes[SIXEL_DAG_NODE_PALETTE_LAUNCH].run =
        sixel_encode_dag_node_palette_launch;

    job->nodes[SIXEL_DAG_NODE_PREPLAN].label = "preplan";
    job->nodes[SIXEL_DAG_NODE_PREPLAN].deps =
        (1u << SIXEL_DAG_NODE_PALETTE_LAUNCH);
    job->nodes[SIXEL_DAG_NODE_PREPLAN].done = 0u;
    job->nodes[SIXEL_DAG_NODE_PREPLAN].run = sixel_encode_dag_node_preplan;

    job->nodes[SIXEL_DAG_NODE_PALETTE_COLLECT].label = "palette_collect";
    job->nodes[SIXEL_DAG_NODE_PALETTE_COLLECT].deps =
        (1u << SIXEL_DAG_NODE_PALETTE_LAUNCH)
        | (1u << SIXEL_DAG_NODE_PREPLAN);
    job->nodes[SIXEL_DAG_NODE_PALETTE_COLLECT].done = 0u;
    job->nodes[SIXEL_DAG_NODE_PALETTE_COLLECT].run =
        sixel_encode_dag_node_palette_collect;

    job->nodes[SIXEL_DAG_NODE_DITHER_PLAN].label = "dither";
    job->nodes[SIXEL_DAG_NODE_DITHER_PLAN].deps =
        (1u << SIXEL_DAG_NODE_PALETTE_COLLECT);
    job->nodes[SIXEL_DAG_NODE_DITHER_PLAN].done = 0u;
    job->nodes[SIXEL_DAG_NODE_DITHER_PLAN].run =
        sixel_encode_dag_node_dither_plan;

    job->nodes[SIXEL_DAG_NODE_OUTPUT].label = "output";
    job->nodes[SIXEL_DAG_NODE_OUTPUT].deps =
        (1u << SIXEL_DAG_NODE_DITHER_PLAN);
    job->nodes[SIXEL_DAG_NODE_OUTPUT].done = 0u;
    job->nodes[SIXEL_DAG_NODE_OUTPUT].run = sixel_encode_dag_node_output;

    /* prepare_workers bounds this half only; the emit half resolves its
     * dither/encode reservation outside this scope. */
    prepare_scoped = planner != NULL
        && planner->prepare_threads < planner->total_threads;
    if (prepare_scoped) {
        sixel_thread_budget_enter(&prepare_budget, planner->prepare_threads);
    }
    status = sixel_encode_dag_run_nodes(&job->context, job->nodes,
        job->context.latest ? SIXEL_DAG_NODE_PREPLAN + 1
                            : SIXEL_DAG_NODE_PALETTE_COLLECT + 1);
    if (encoder->verbose && job->context.resident_indexed) {
        sixel_encoding_planner_dump(planner, encoder, frame, palette_ready);
    }
    if (status == SIXEL_OK && job->context.latest &&
            job->context.own_palette == NULL) {
        status = sixel_encoder_latest_launch(&job->context);
    }
    if (status != SIXEL_OK && job->context.latest &&
            job->context.own_palette == NULL &&
            job->context.palette_job_failure_stage !=
                SIXEL_PALETTE_JOB_FAILURE_NONE &&
            job->context.palette.sampling.origin ==
                SIXEL_PALETTE_POLICY_ORIGIN_AUTO &&
            job->context.palette.sampling.effective ==
                SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID) {
        job->context.latest = 0;
        job->planner.palette_latest = 0;
        if (!job->nodes[SIXEL_DAG_NODE_PREPLAN].done) {
            status = sixel_encode_dag_node_preplan(&job->context);
        } else {
            status = SIXEL_OK;
        }
        if (status == SIXEL_OK) {
            status = sixel_encode_dag_node_palette_collect(&job->context);
        }
    }
    if (prepare_scoped) {
        sixel_thread_budget_leave(&prepare_budget);
    }
    if (SIXEL_FAILED(status)) {
        goto end;
    }

end:
    return status;
}

/* AUTO sampling retries construction on a fresh full-frame population.
 * Application never mutates context->frame pixels; its encoder works on a
 * copy. A late failure can therefore retry here after output as well. LUT
 * failures and explicit sampling errors remain failures of the own frame. */
static SIXELSTATUS
sixel_encoder_latest_join(sixel_encode_dag_context_t *context,
    SIXELSTATUS frame_status)
{
    sixel_palette_build_request_t *request;
    sixel_frame_t *sample;
    sixel_thread_budget_scope_t budget_scope;
    SIXELSTATUS status;

    status = sixel_palette_store_job_join(context->own_palette, frame_status);
    if (frame_status != SIXEL_OK || status == SIXEL_OK ||
            context->palette.sampling.origin !=
                SIXEL_PALETTE_POLICY_ORIGIN_AUTO ||
            context->palette.sampling.effective !=
                SIXEL_PALETTE_SAMPLING_ADAPTIVE_GRID ||
            !sixel_palette_store_job_retryable(context->own_palette)) {
        return status;
    }
    /* Required own recovery is synchronous preparation in the current
     * lane. Ordinary next preparation is independent and must not prevent
     * this retry from acquiring its own local preparation budget. */
    sixel_thread_budget_enter(&budget_scope,
        context->pipeline->palette_scheduler.prepare_limit);
    sixel_palette_store_job_cancel(context->own_palette);
    sixel_palette_store_job_release(context->own_palette);
    context->own_palette = NULL;
    request = NULL;
    sample = NULL;
    status = sixel_palette_sampling_resolve_fallback(&context->palette);
    sixel_palette_policy_resolution_init(&context->palette.quantizer,
        context->palette.quantizer.requested,
        context->palette.quantizer.origin);
    context->palette.quantizer_retry_count = 0;
    sixel_palette_binning_state_init(&context->palette.binning,
        (sixel_palette_binning_policy_t)
            context->palette.binning.policy.requested,
        context->palette.binning.policy.origin);
    if (status == SIXEL_OK) {
        status = sixel_palette_build_input_new(&request, &sample,
            context->encoder, context->frame, &context->palette,
            context->planner->working_pixelformat,
            &context->pipeline->palette_scheduler, context->palette_source);
    }
    if (status == SIXEL_OK) {
        status = sixel_palette_store_admit(context->pipeline->palette_store,
            context->sequence, &request, &sample, NULL, &context->own_palette);
    }
    if (status == SIXEL_OK) {
        sixel_palette_store_job_run(context->own_palette);
        status = sixel_palette_store_job_join(context->own_palette, SIXEL_OK);
    }
    sixel_palette_build_request_free(request);
    sixel_frame_unref(sample);
    sixel_thread_budget_leave(&budget_scope);
    return status;
}

/* Image contents may differ, but construction and application must agree on
 * representation and alpha semantics. Configuration revisions include ICC,
 * gamut and lookup options; retained history itself never enters a snapshot.
 * A reservation is a construction decision, not a spare index to patch. */
static int
sixel_encoder_latest_profile_matches(sixel_encode_dag_context_t *context,
    sixel_palette_snapshot_profile_t const *profile, int reservation)
{
    sixel_encoder_t *encoder;
    int source_alpha;
    int delta_alpha;
    int reserved;

    encoder = context->encoder;
    source_alpha = sixel_encoder_frame_preserves_alpha_key(context->frame);
    if (profile->consumer_pixelformat != context->planner->working_pixelformat
            || profile->working != encoder->working
            || profile->clustering != sixel_encoder_cluster_geometry(encoder)
            || profile->output_colorspace != encoder->output_colorspace
            || profile->output_color_definition !=
                encoder->output_color_definition
            || profile->precision_requested != encoder->precision_requested
            || profile->configuration_revision !=
                encoder->configuration_revision
            || profile->source_alpha_key != source_alpha) {
        return 0;
    }
    if (!reservation) {
        return 1;
    }
    delta_alpha = context->independent
        ? context->palette.delta_alpha_key
        : sixel_encoder_6delta_reserves_alpha_key(encoder);
    reserved = sixel_encoder_palette_capacity(encoder) > 1 &&
        (source_alpha || delta_alpha);
    /* Source alpha can already require the same omission slot before delta
     * history exists. Compare the actual reservation, not only its cause. */
    return profile->keycolor_reserved == reserved &&
        (!reserved || (profile->keycolor == profile->paintable_colors &&
                       profile->paintable_colors > 0));
}

/* The latest transaction waits for presentation time before selecting.
 * Nothing palette-dependent (including LUT/gradient setup) precedes it. */
static SIXELSTATUS
sixel_encoder_latest_select(sixel_encode_dag_context_t *context)
{
    sixel_encoder_t *encoder;
    sixel_palette_snapshot_profile_t const *profile;
    SIXELSTATUS status;
    unsigned int delay;
    int incompatible;
    int profile_changed;
    int finished;

    if (context->pipeline == NULL ||
            context->pipeline->palette_store == NULL) {
        return SIXEL_LOGIC_ERROR;
    }
    encoder = context->encoder;
    if (encoder->palette_test_hooks != NULL &&
            encoder->palette_test_hooks->before_select != NULL) {
        encoder->palette_test_hooks->before_select(
            encoder->palette_test_hooks->context, context->sequence,
            context->own_palette);
    }
    if (context->output == NULL) {
        status = sixel_encoder_core_create_output_from_factory(
            &context->output, sixel_write_callback, &encoder->outfd,
            encoder->allocator);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    if (context->delay > 0 && !encoder->fignore_delay) {
        delay = sixel_encoder_compute_remaining_delay_usec(context->output,
            context->delay, NULL, NULL);
        status = sixel_encoder_wait_delay_with_cancel(encoder, delay);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    if (sixel_encoder_is_cancel_requested(encoder)) {
        return SIXEL_INTERRUPTED;
    }
    context->delay = 0; /* The ordinary output path must not sleep twice. */
    /* Collect a completed own result before selection, preserving its
     * failure/retry contract. An unfinished build uses borrowed slots while
     * M applies an older palette with the complete encoder budget. */
    (void)sixel_palette_store_job_status(context->own_palette, &finished);
    if (finished) {
        status = sixel_encoder_latest_join(context, SIXEL_OK);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    status = sixel_palette_store_select(context->pipeline->palette_store,
        context->sequence, &context->selected_palette);
    if (status != SIXEL_OK) {
        status = sixel_encoder_latest_join(context, SIXEL_OK);
        if (status != SIXEL_OK) {
            return status;
        }
        status = sixel_palette_store_select(context->pipeline->palette_store,
            context->sequence, &context->selected_palette);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    profile = context->selected_palette.snapshot != NULL
        ? sixel_palette_snapshot_profile(context->selected_palette.snapshot)
        : NULL;
    incompatible = profile != NULL &&
        !sixel_encoder_latest_profile_matches(context, profile, 1);
    profile_changed = profile != NULL &&
        !sixel_encoder_latest_profile_matches(context, profile, 0);
    if (profile == NULL || incompatible || context->own_sync ||
            context->own_required) {
        sixel_palette_snapshot_unref(context->selected_palette.snapshot);
        memset(&context->selected_palette, 0,
            sizeof(context->selected_palette));
        status = sixel_encoder_latest_join(context, SIXEL_OK);
        if (status != SIXEL_OK) {
            return status;
        }
        if (profile_changed) {
            sixel_palette_store_job_rebase(context->own_palette);
        }
        /* Re-select after own publication: this still excludes future jobs
         * and advances the frontier so the own result survives slot reuse. */
        status = sixel_palette_store_select(context->pipeline->palette_store,
            context->sequence, &context->selected_palette);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    /* The prepare-ahead owner repairs stale own predictions from its
     * pristine source before entering this transaction. Do not emit bytes
     * if construction nevertheless failed to provide the required key. */
    if (context->selected_palette.snapshot == NULL ||
            !sixel_encoder_latest_profile_matches(context,
                sixel_palette_snapshot_profile(
                    context->selected_palette.snapshot), 1)) {
        return SIXEL_LOGIC_ERROR;
    }
    context->palette_sequence = context->selected_palette.sequence;
    if (encoder->palette_test_hooks != NULL &&
            encoder->palette_test_hooks->selected != NULL) {
        encoder->palette_test_hooks->selected(
            encoder->palette_test_hooks->context, context->sequence,
            &context->selected_palette);
    }
    sixel_trace_topic_message("palette_latest",
        "LSXLATEST1|frame=%llu|palette=%llu|published=%llu|selected=%llu",
        (unsigned long long)context->sequence,
        (unsigned long long)context->palette_sequence,
        (unsigned long long)context->selected_palette.published,
        (unsigned long long)context->selected_palette.selected);
    return SIXEL_OK;
}

/* Run lookup, diffusion and output for a frame prepared above. */
static SIXELSTATUS
sixel_encoder_frame_job_emit(sixel_encoder_frame_job_t *job)
{
    sixel_encoder_t *encoder;
    sixel_encode_dag_context_t *context;
    sixel_palette_lease_t lease;
    sixel_thread_budget_scope_t policy_scope;
    sixel_thread_budget_scope_t budget_scope;
    sixel_thread_budget_scope_t build_scope;
    SIXELSTATUS status;
    int used[3];
    sixel_threading_snapshot_t work_policy;
    sixel_thread_budget_scope_t work_scope;
    int work_entered;

    work_entered = 0;
    context = &job->context;
    encoder = context->encoder;
    /* Latest selection requires the store admitted by the frame pipeline. */
    if (context->latest && (context->pipeline == NULL ||
            context->pipeline->palette_store == NULL)) {
        return SIXEL_LOGIC_ERROR;
    }
    memset(&lease, 0, sizeof(lease));
    encoder->sixdelta_refinement_needed = 0;
    encoder->sixdelta_painted_pixels = 0u;
    if (context->pipeline != NULL &&
            context->pipeline->palette_store != NULL &&
            (context->pipeline->playback != NULL || context->multiframe)) {
        if (!context->latest && !context->auto_eligible) {
            /* A real bypass cuts the epoch before the next admission.
             * Auto's ordinary frame period retains completed palettes;
             * latest_select validates their profile before any reuse. */
            sixel_palette_store_reset(context->pipeline->palette_store,
                context->sequence);
        }
        if (context->latest && !context->own_started && !context->own_sync) {
            status = sixel_palette_store_job_start(context->own_palette,
                &context->pipeline->palette_scheduler);
            context->own_started = status == SIXEL_OK;
        }
        if ((context->latest || context->pipeline->policy.options.palette !=
                SIXEL_THREADING_PALETTE_AUTO) &&
                !sixel_palette_scheduler_acquire(
                &context->pipeline->palette_scheduler,
                SIXEL_PALETTE_LANE_APPLY, 0, &lease)) {
            return SIXEL_LOGIC_ERROR;
        }
        if (lease.threads != 0) {
            sixel_palette_lease_enter(&lease, &policy_scope, &budget_scope);
        }
    }
    status = SIXEL_OK;
    if (context->latest) {
        if (!context->own_started) {
            /* No P grant, or thread creation failed: the exact same sample
             * runs in M and this frame must use its own completed palette. */
            context->own_sync = 1;
            sixel_thread_budget_enter(&build_scope,
                context->pipeline->palette_scheduler.prepare_limit);
            sixel_palette_store_job_run(context->own_palette);
            sixel_thread_budget_leave(&build_scope);
        }
        status = sixel_encoder_latest_select(context);
        if (status == SIXEL_OK) {
            /* Selection may have completed a retry. Re-enter the full M
             * budget before LUT setup fixes application geometry. CPU loans
             * are separate from this immutable allocator reservation. */
            sixel_thread_budget_leave(&budget_scope);
            sixel_thread_budget_leave(&policy_scope);
            sixel_palette_lease_release(&lease);
            if (!sixel_palette_scheduler_acquire(
                    &context->pipeline->palette_scheduler,
                    SIXEL_PALETTE_LANE_APPLY, 0, &lease)) {
                return SIXEL_LOGIC_ERROR;
            }
            sixel_palette_lease_enter(&lease, &policy_scope, &budget_scope);
            sixel_palette_scheduler_usage(lease.scheduler, used);
            job->planner.total_threads = lease.scheduler->policy.budget;
            job->planner.prepare_threads = lease.scheduler->prepare_limit;
            job->planner.palette_threads = used[SIXEL_PALETTE_LANE_BUILD];
            job->planner.next_prepare_threads =
                used[SIXEL_PALETTE_LANE_PREPARE];
            sixel_encoding_planner_plan_emit(&job->planner, encoder,
                context->frame);
            if (encoder->verbose) {
                sixel_encoding_planner_dump(&job->planner, encoder,
                    context->frame, 0);
            }
            work_policy = lease.scheduler->policy;
            work_policy.work = sixel_palette_scheduler_foreground;
            work_policy.work_context = lease.scheduler;
            work_policy.work_worker = 0;
            sixel_threading_policy_enter(&work_scope, &work_policy);
            sixel_thread_work_begin();
            work_entered = 1;
            status = sixel_palette_snapshot_clone(
                context->selected_palette.snapshot, &context->dither);
            if (status == SIXEL_OK) {
                /* Own construction/retry metadata still belongs to n;
                 * binding palette k must not replace that state. */
                status = sixel_encode_dag_node_palette_bind(context);
            }
            if (status == SIXEL_OK && encoder->palette_output != NULL &&
                    context->dither->use_rgb101_palette) {
                /* Native export captures the selected working palette;
                 * builder completion must never overwrite this capture. */
                status = sixel_encoder_capture_palette(encoder,
                    context->dither, encoder->working->space);
            }
        }
    }
    if (status == SIXEL_OK) {
        /* Frame mode already collected its palette in prepare. */
        if (!context->latest) {
            context->palette_sequence = context->sequence;
        }
        /* Diagnostics describe the emitting frame, never a helper's next
         * palette. The retained diagnostic reference has one ordered owner. */
        if (sixel_trace_topic_is_enabled("dither_contract")) {
            sixel_encoder_update_diagnostic_dither(encoder, context->dither);
        }
        job->nodes[SIXEL_DAG_NODE_DITHER_PLAN].deps = 0u;
        job->nodes[SIXEL_DAG_NODE_OUTPUT].deps = 1u;
        status = sixel_encode_dag_run_nodes(context,
            &job->nodes[SIXEL_DAG_NODE_DITHER_PLAN],
            SIXEL_DAG_NODE_COUNT - SIXEL_DAG_NODE_DITHER_PLAN);
    }
    if (context->auto_eligible) {
        context->emit_end = sixel_timer_monotonic();
    }
    if (work_entered) {
        sixel_thread_work_end();
        sixel_thread_budget_leave(&work_scope);
    }
    if (status == SIXEL_OK && context->latest &&
            encoder->palette_test_hooks != NULL &&
            encoder->palette_test_hooks->emitted != NULL) {
        encoder->palette_test_hooks->emitted(
            encoder->palette_test_hooks->context, context->sequence,
            &job->planner, context->dither);
    }
    if (lease.threads != 0) {
        sixel_thread_budget_leave(&budget_scope);
        sixel_thread_budget_leave(&policy_scope);
        sixel_palette_lease_release(&lease);
    }
    return status;
}

/* Only R publishes residual selection and revision bookkeeping. Cleanup may
 * join an own palette later on the dispatcher, without touching this state. */
static void
sixel_encoder_frame_job_publish(sixel_encoder_t *encoder)
{
    if (encoder->residual_state.pending) {
        memcpy(encoder->residual_state.age, encoder->residual_state.next_age,
            sizeof(encoder->residual_state.age));
        encoder->residual_state.width = encoder->residual_state.mask.width;
        encoder->residual_state.height = encoder->residual_state.mask.height;
        encoder->residual_state.refresh_frame =
            encoder->residual_state.refresh_next_frame;
        encoder->residual_state.refresh_origin_x =
            encoder->residual_state.refresh_next_origin_x;
        encoder->residual_state.refresh_origin_y =
            encoder->residual_state.refresh_next_origin_y;
        encoder->residual_state.refresh_valid =
            encoder->residual_state.refresh_next_valid;
        encoder->residual_state.pending = 0;
    }
    sixel_encoder_revision_advance(encoder, &encoder->history_revision);
    sixel_encoder_revision_advance(encoder, &encoder->ordinary_revision);
}

/* Release a prepared frame. PUBLISH=1 applies delta bookkeeping; 2 joins
 * source borrowers after R already published it. For either publication,
 * STATUS, the outcome of the whole frame, decides history validity. A frame
 * discarded before emission leaves the retained history untouched. */
static SIXELSTATUS
sixel_encoder_frame_job_release(sixel_encoder_frame_job_t *job,
                                SIXELSTATUS status,
                                int publish)
{
    sixel_encoder_t *encoder;
    sixel_frame_t *frame;
    sixel_encoding_planner_t *planner;
    sixel_palette_selection_t own;

    encoder = job->context.encoder;
    frame = job->frame;
    planner = job->context.planner;
    job->active = 0;
#if defined(HAVE_METAL)
    if (job->context.metal_pending) {
        sixel_palette_kmeans_metal_float32_discard(job->context.metal_slot);
        job->context.metal_pending = 0;
    }
    if (job->context.fs_byte_residual_lease) {
        sixel_fs_metal_8bit_release_residuals();
        job->context.fs_byte_residual_lease = 0;
    }
    if (job->context.fs_residual_lease) {
        sixel_fs_rgbf32_release_residuals();
        job->context.fs_residual_lease = 0;
    }
    if (job->context.atkinson_byte_residual_lease) {
        sixel_atkinson_metal_8bit_release_residuals();
        job->context.atkinson_byte_residual_lease = 0;
    }
    if (job->context.atkinson_residual_lease) {
        sixel_atkinson_rgbf32_release_residuals();
        job->context.atkinson_residual_lease = 0;
    }
    if (job->context.jajuni_byte_residual_lease) {
        sixel_jajuni_metal_8bit_release_residuals();
        job->context.jajuni_byte_residual_lease = 0;
    }
    if (job->context.jajuni_residual_lease) {
        sixel_jajuni_rgbf32_release_residuals();
        job->context.jajuni_residual_lease = 0;
    }
    if (job->context.stucki_byte_residual_lease) {
        sixel_stucki_metal_8bit_release_residuals();
        job->context.stucki_byte_residual_lease = 0;
    }
    if (job->context.stucki_residual_lease) {
        sixel_stucki_rgbf32_release_residuals();
        job->context.stucki_residual_lease = 0;
    }
    if (job->context.burkes_byte_residual_lease) {
        sixel_burkes_metal_8bit_release_residuals();
        job->context.burkes_byte_residual_lease = 0;
    }
    if (job->context.sierra1_byte_residual_lease) {
        sixel_sierra1_metal_8bit_release_residuals();
        job->context.sierra1_byte_residual_lease = 0;
    }
    if (job->context.sierra2_byte_residual_lease) {
        sixel_sierra2_metal_8bit_release_residuals();
        job->context.sierra2_byte_residual_lease = 0;
    }
    if (job->context.sierra3_byte_residual_lease) {
        sixel_sierra3_metal_8bit_release_residuals();
        job->context.sierra3_byte_residual_lease = 0;
    }
    if (job->context.lso2_byte_residual_lease) {
        sixel_lso2_metal_8bit_release_residuals();
        job->context.lso2_byte_residual_lease = 0;
    }
    if (job->context.burkes_residual_lease) {
        sixel_burkes_rgbf32_release_residuals();
        job->context.burkes_residual_lease = 0;
    }
    if (job->context.sierra1_residual_lease) {
        sixel_sierra1_rgbf32_release_residuals();
        job->context.sierra1_residual_lease = 0;
    }
    if (job->context.sierra2_residual_lease) {
        sixel_sierra2_rgbf32_release_residuals();
        job->context.sierra2_residual_lease = 0;
    }
    if (job->context.sierra3_residual_lease) {
        sixel_sierra3_rgbf32_release_residuals();
        job->context.sierra3_residual_lease = 0;
    }
    if (job->context.lso2_residual_lease) {
        sixel_lso2_rgbf32_release_residuals();
        job->context.lso2_residual_lease = 0;
    }
#endif
    if (job->context.own_palette != NULL) {
        if (!publish || status != SIXEL_OK) {
            sixel_palette_store_job_cancel(job->context.own_palette);
        }
        /* A discarded preparation only needs to join its borrowers.
         * Recovering its palette can publish a stale snapshot for the
         * same sequence and redo sampling before the real retry. */
        if (publish) {
            status = sixel_encoder_latest_join(&job->context, status);
            if (job->context.own_palette != NULL) {
                sixel_palette_store_job_result(job->context.own_palette, &own);
                if (own.snapshot != NULL) {
                    job->context.palette =
                        sixel_palette_snapshot_profile(own.snapshot)
                            ->construction;
                    sixel_palette_snapshot_unref(own.snapshot);
                }
            }
        }
        if (job->context.own_palette != NULL) {
            sixel_palette_store_job_release(job->context.own_palette);
            job->context.own_palette = NULL;
        }
    }
    sixel_output_dispose_deferred(&job->context.deferred);
    free(job->context.resident_body.serialized);
    job->context.resident_body.serialized = NULL;
    if (job->context.dither != NULL &&
            job->context.dither->pipeline_logger == job->context.job_logger)
        job->context.dither->pipeline_logger = NULL;
    sixel_timeline_logger_unref(job->context.job_logger);
    job->context.job_logger = NULL;
    sixel_palette_snapshot_unref(job->context.selected_palette.snapshot);
    job->context.selected_palette.snapshot = NULL;
    if (encoder != NULL && encoder->logger != NULL &&
            !job->context.independent) {
        sixel_timeline_logger_clear_frame_context(encoder->logger);
    }
    sixel_encoder_filter_plan_teardown(&job->context.pre_plan);
    sixel_encoder_filter_plan_teardown(&job->context.post_plan);
    sixel_sample_stream_dispose(&job->context.samples);
    if (job->context.palette_job_initialized != 0) {
        if (job->context.palette_job_started != 0
            && job->context.async_dither == NULL) {
            (void)sixel_encoder_palette_job_wait(&job->context.palette_job,
                                                 &job->context.async_dither);
        }
        if (job->context.async_dither != NULL && job->context.dither == NULL) {
            sixel_dither_unref(job->context.async_dither);
            job->context.async_dither = NULL;
        }
        sixel_encoder_palette_job_dispose(&job->context.palette_job);
    }
    sixel_encoder_trace_sampling_plan(&job->context.palette,
                                      planner,
                                      job->context.palette_ready);
    sixel_encoder_trace_palette_plan(&job->context.palette);
    if (job->context.output) {
        sixel_output_unref(job->context.output);
    }
    if (job->context.dither) {
        sixel_dither_unref(job->context.dither);
    }
    if (encoder != NULL && publish == 1 && status == SIXEL_OK) {
        sixel_encoder_frame_job_publish(encoder);
    } else if (encoder != NULL && publish == 1) {
        /* Ordinary output can fail after accepting a prefix. Until a new
         * baseline is established, repair must not trust that history. */
        (void)sixel_encoder_invalidate_6delta_plane_owned(encoder);
    }
    if (job->context.frame != frame && (job->context.resident_indexed ||
            (encoder != NULL && encoder->gamut_mapper != NULL))) {
        sixel_frame_unref(job->context.frame);
    }
    if (encoder) {
        sixel_encoder_unref(encoder);
    }

    return status;
}

static SIXELSTATUS
sixel_encoder_frame_job_finish(sixel_encoder_frame_job_t *job,
                               SIXELSTATUS status)
{
    return sixel_encoder_frame_job_release(job, status, 1);
}

static SIXELSTATUS
sixel_encoder_encode_frame_internal(
    sixel_encoder_t *encoder,
    sixel_frame_t   *frame,
    sixel_output_t  *output,
    sixel_encoder_frame_handoff_meta_t *metadata)
{
    sixel_encoder_frame_job_t job;
    SIXELSTATUS status;

    job.delta_alpha_key = -1;
    status = sixel_encoder_frame_job_prepare(&job, encoder, frame, output,
                                             metadata, NULL, 0);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_frame_job_emit(&job);
    } else if (encoder != NULL) {
        encoder->sixdelta_refinement_needed = 0;
        encoder->sixdelta_painted_pixels = 0u;
    }
    if (job.active == 0) {
        return status;
    }

    return sixel_encoder_frame_job_finish(&job, status);
}


/* Prepare the same geometry/alpha/colorspace stages as an ordinary frame,
 * without constructing or applying a palette. The private planner avoids
 * replacing the animation owner's scheduling state. The caller owns the
 * exclusive encoder access and publishes this snapshot only after success. */
SIXELSTATUS
sixel_encoder_prepare_repair(sixel_encoder_t *encoder,
                             sixel_frame_t const *source,
                             sixel_frame_t **prepared,
                             unsigned char **domain)
{
    SIXELSTATUS status;
    sixel_encode_dag_context_t context;
    sixel_encoding_planner_t planner;
    sixel_frame_pixels_view_t view;
    sixel_frame_transparency_t transparency;
    sixel_filter_colors_config_t colors;
    unsigned char *mask;
    size_t count;
    size_t i;

    if (encoder == NULL || source == NULL || prepared == NULL ||
            domain == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *prepared = NULL;
    *domain = NULL;
    if (encoder->working_icc != NULL) {
        sixel_helper_set_additional_message(
            "Progressive repair does not support ICC working coordinates.");
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_encoder_resolve_working_geometry(encoder, source);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    mask = NULL;
    memset(&context, 0, sizeof(context));
    context.encoder = encoder;
    sixel_encoder_filter_plan_init(&context.pre_plan);
    sixel_encoding_planner_init(&planner);
    context.planner = &planner;
    status = sixel_encoder_frame_clone(source, encoder->allocator,
                                       &context.frame);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    /* Repair snapshots always enter a typed float workspace and own a
     * separate domain mask. Packed-alpha normalization must not depend on
     * ordinary palette capacity, lookup, quantizer or GPU admission. */
    if (sixel_encoder_pixelformat_has_alpha(
            sixel_frame_format(context.frame)) &&
            sixel_frame_get_colorspace(context.frame) ==
                SIXEL_COLORSPACE_SRGB) {
        status = sixel_frame_unpack_alpha(context.frame, encoder->bgcolor,
            encoder->prefer_float32 ||
            encoder->output_color_definition ==
                SIXEL_PALETTE_OUTPUT_DISPLAY_P3 ||
            encoder->working->space != SIXEL_COLORSPACE_SRGB ||
            sixel_encoder_cluster_space(encoder) != SIXEL_COLORSPACE_SRGB, 0);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
    /* Output projection belongs to the repair palette, not the ordinary
     * encoder's P3/GPU combination rules. The shared source filters below
     * validate storage and geometry; bind prepares the output transform.
     * Ordinary encoding still uses validate_p3_frame at its own boundary. */
    status = sixel_encoder_promote_pal8_transparent_for_geometry(
        encoder, context.frame);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    sixel_encoding_planner_analyze(&planner, encoder, context.frame);
    sixel_encoding_planner_replan(&planner, encoder, context.frame, 0);
    context.current_pixelformat = sixel_frame_format(context.frame);
    context.current_colorspace = sixel_frame_get_colorspace(context.frame);
    context.clip_active = planner.clip_active;
    status = sixel_encode_dag_node_preplan(&context);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_encoder_frame_get_pixels_view(context.frame, &view);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_encoder_frame_get_transparency(context.frame,
                                                 &transparency);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (view.width <= 0 || view.height <= 0 ||
            (size_t)view.width > SIZE_MAX / (size_t)view.height / 12u) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    count = (size_t)view.width * (size_t)view.height;
    mask = sixel_allocator_malloc(encoder->allocator, count);
    if (mask == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    for (i = 0; i < count; ++i) {
        mask[i] = (unsigned char)(
            !sixel_encoder_frame_mask_covers_pixel(&transparency, count, i)
            && !sixel_encoder_frame_alpha_covers_pixel(&transparency,
                                                       &view, i)
            && !(view.pixelformat == SIXEL_PIXELFORMAT_PAL8 &&
                 transparency.transparent >= 0 &&
                 view.pixels[i] == transparency.transparent));
    }
    colors.target_layout = SIXEL_PIXELFORMAT_RGBFLOAT32;
    colors.target_colorspace = encoder->working->space;
    colors.gpu_policy = SIXEL_GPU_POLICY_OFF;
    colors.allow_large_srgb_frame = 0;
    status = sixel_filter_colors_convert(&colors, context.frame, NULL);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_encoder_frame_get_pixels_view(context.frame, &view);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (view.pixels_float32 == NULL) {
        status = SIXEL_LOGIC_ERROR;
        goto end;
    }
    for (i = 0; i < count * 3u; ++i) {
        if (!isfinite(view.pixels_float32[i])) {
            status = SIXEL_BAD_INPUT;
            goto end;
        }
    }
    *prepared = context.frame;
    context.frame = NULL;
    *domain = mask;
    mask = NULL;
    status = SIXEL_OK;
end:
    sixel_encoder_filter_plan_teardown(&context.pre_plan);
    sixel_frame_unref(context.frame);
    sixel_allocator_free(encoder->allocator, mask);
    return status;
}


/* create encoder object */
SIXELAPI SIXELSTATUS
sixel_encoder_new(
    sixel_encoder_t     /* out */ **ppencoder, /* encoder object to be created */
    sixel_allocator_t   /* in */  *allocator)  /* allocator, null if you use
                                                  default allocator */
{
    SIXELSTATUS status = SIXEL_FALSE;
    char const *env_default_bgcolor = NULL;
    int prefer_float32;
    int env_result;
    int policy_value;
    sixel_suboption_value_t env_value;
    char const *gpu_policy_environment;
    sixel_option_argument_schema_t const *gpu_policy_schema;
    sixel_option_argument_schema_t const *policy_schema;
    sixel_option_argument_resolution_t gpu_policy_resolution;
    sixel_option_argument_resolution_t update_policy_resolution;
    char const *update_policy_environment;

    memset(&update_policy_resolution, 0, sizeof(update_policy_resolution));
    policy_value = 0;
    memset(&env_value, 0, sizeof(env_value));
    gpu_policy_environment = NULL;
    gpu_policy_schema = NULL;
    policy_schema = NULL;
    memset(&gpu_policy_resolution, 0, sizeof(gpu_policy_resolution));

    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    } else {
        sixel_allocator_ref(allocator);
    }

    *ppencoder
        = (sixel_encoder_t *)sixel_allocator_malloc(allocator,
                                                    sizeof(sixel_encoder_t));
    if (*ppencoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_new: sixel_allocator_malloc() failed.");
        status = SIXEL_BAD_ALLOCATION;
        sixel_allocator_unref(allocator);
        goto end;
    }

    (*ppencoder)->refresh_spatial_state = NULL;
    (*ppencoder)->option_staging = 0;
    (*ppencoder)->option_clear_cache = 0;
    (*ppencoder)->option_invalidate_history = 0;
    (*ppencoder)->operation_playback = 0;
    (*ppencoder)->playback_attached = 0;
    (*ppencoder)->palette_test_hooks = NULL;
    (*ppencoder)->prepare_test_hooks = NULL;
    (*ppencoder)->solve_test_hooks = NULL;
    (*ppencoder)->playback_test_hooks = NULL;
    (*ppencoder)->active_callbacks = NULL;
    (*ppencoder)->operation_initialized = 0;
    (*ppencoder)->operation_active = 0;
    (*ppencoder)->operation_emitting = 0;
    (*ppencoder)->operation_waiters = 0;
    (*ppencoder)->history_revision = 1;
    (*ppencoder)->ordinary_revision = 1;
    (*ppencoder)->configuration_revision = 1;
    (*ppencoder)->revision_exhausted = 0;
    (*ppencoder)->progressive_context = NULL;
    memset(&(*ppencoder)->threading, 0,
           sizeof((*ppencoder)->threading));
    (*ppencoder)->ref                   = 1u;
    (*ppencoder)->reqcolors             = (-1);
    (*ppencoder)->reserved_palette_count = 0u;
    memset((*ppencoder)->reserved_palette, 0,
        sizeof((*ppencoder)->reserved_palette));
    (*ppencoder)->palette_sampling_policy = SIXEL_PALETTE_SAMPLING_AUTO;
    (*ppencoder)->palette_sampling_override = 0;
    (*ppencoder)->palette_binning_policy = SIXEL_PALETTE_BINNING_AUTO;
    (*ppencoder)->palette_binning_override = 0;
    (*ppencoder)->palette_range_strength = 100u;
    (*ppencoder)->palette_range_strength_override = 0;
    (*ppencoder)->palette_binning_origin =
        SIXEL_PALETTE_POLICY_ORIGIN_DEFAULT;
    (*ppencoder)->palette_sample_target = 0u;
    (*ppencoder)->palette_sample_override = 0;
    (*ppencoder)->palette_sample_solid = 1;
    (*ppencoder)->palette_sample_solid_override = 0;
    (*ppencoder)->force_palette         = 0;
    (*ppencoder)->mapfile               = NULL;
    (*ppencoder)->palette_output        = NULL;
    (*ppencoder)->loader_order          = NULL;
    (*ppencoder)->loader_start_frame_no = INT_MIN;
    (*ppencoder)->loader_start_frame_no_set = 0;
    (*ppencoder)->color_option          = SIXEL_COLOR_OPTION_DEFAULT;
    (*ppencoder)->builtin_palette       = 0;
    (*ppencoder)->method_for_diffuse    = SIXEL_DIFFUSE_AUTO;
    (*ppencoder)->diffusion_deadzone = 5.0;
    (*ppencoder)->diffusion_deadzone_override = 0;
    (*ppencoder)->diffusion_perturb = 0.0f;
    (*ppencoder)->diffusion_perturb_override = 0;
    (*ppencoder)->diffusion_perturb_seed = 0;
    (*ppencoder)->diffusion_perturb_seed_override = 0;
    (*ppencoder)->dither_parallel_band_overwrap_override = 0;
    (*ppencoder)->dither_parallel_band_overwrap = 0u;
    (*ppencoder)->dither_parallel_band_width_override = 0;
    (*ppencoder)->dither_parallel_band_width = 0u;
    (*ppencoder)->a_dither_strength_override = 0;
    (*ppencoder)->a_dither_strength = 0.150f;
    (*ppencoder)->x_dither_strength_override = 0;
    (*ppencoder)->x_dither_strength = 0.100f;
    (*ppencoder)->bluenoise_strength_override = 0;
    (*ppencoder)->bluenoise_strength = 0.055f;
    (*ppencoder)->bluenoise_phase_override = 0;
    (*ppencoder)->bluenoise_phase_x = 0;
    (*ppencoder)->bluenoise_phase_y = 0;
    (*ppencoder)->bluenoise_seed_override = 0;
    (*ppencoder)->bluenoise_seed = 0;
    (*ppencoder)->bluenoise_channel_override = 0;
    (*ppencoder)->bluenoise_channel_rgb = 0;
    (*ppencoder)->bluenoise_size_override = 0;
    (*ppencoder)->bluenoise_size = 64;
    (*ppencoder)->bluenoise_gradient_factor_override = 0;
    (*ppencoder)->bluenoise_gradient_factor = 0.0f;
    (*ppencoder)->lso2_gain = SIXEL_LSO2_GAIN_STANDARD;
    (*ppencoder)->lso2_gain_override = 0;
    (*ppencoder)->method_for_scan       = SIXEL_SCAN_AUTO;
    (*ppencoder)->method_for_largest    = SIXEL_LARGE_AUTO;
    (*ppencoder)->method_for_largest_override = 0;
    (*ppencoder)->method_for_rep        = SIXEL_REP_AUTO;
    (*ppencoder)->quality_mode          = SIXEL_QUALITY_AUTO;
    (*ppencoder)->quantize_model        = SIXEL_QUANTIZE_MODEL_AUTO;
    (*ppencoder)->quantize_model_heckbert_profile
        = SIXEL_HECKBERT_PROFILE_COMPAT;
    (*ppencoder)->heckbert_cut = 0;
    (*ppencoder)->heckbert_cut_override = 0;
    (*ppencoder)->heckbert_order = 0;
    (*ppencoder)->heckbert_order_override = 0;
    (*ppencoder)->heckbert_weights_override = 0;
    memset((*ppencoder)->heckbert_weights, 0,
        sizeof((*ppencoder)->heckbert_weights));
    (*ppencoder)->quantize_model_kmeans_backend_override = 0;
    (*ppencoder)->quantize_model_kmeans_backend =
        SIXEL_PALETTE_KMEANS_BACKEND_CPU;
    (*ppencoder)->quantize_model_kmeans_init_override = 0;
    (*ppencoder)->quantize_model_kmeans_init_type = SIXEL_PALETTE_KMEANS_INIT_AUTO;
    (*ppencoder)->quantize_model_kmeans_threshold_override = 0;
    (*ppencoder)->quantize_model_kmeans_threshold = 0.125;
    (*ppencoder)->quantize_model_kmeans_binbits_override = 0;
    (*ppencoder)->quantize_model_kmeans_binbits = 6u;
    (*ppencoder)->quantize_model_kmeans_mapping_override = 0;
    (*ppencoder)->quantize_model_kmeans_mapping_mode
        = SIXEL_PALETTE_KMEANS_MAPPING_UNIFORM;
    (*ppencoder)->quantize_model_kmeans_softdist_override = 0;
    (*ppencoder)->quantize_model_kmeans_softdist_mode
        = SIXEL_PALETTE_KMEANS_SOFTDIST_TRILINEAR;
    (*ppencoder)->quantize_model_kmeans_feedback_override = 0;
    (*ppencoder)->quantize_model_kmeans_feedback_mode
        = SIXEL_PALETTE_KMEANS_FEEDBACK_OFF;
    (*ppencoder)->quantize_model_kmeans_prune_override = 0;
    (*ppencoder)->quantize_model_kmeans_prune_policy
        = SIXEL_PALETTE_KMEANS_PRUNE_AUTO;
    (*ppencoder)->quantize_model_kmeans_seed_override = 0;
    (*ppencoder)->quantize_model_kmeans_seed = 0u;
    (*ppencoder)->quantize_model_kmeans_restarts_override = 0;
    (*ppencoder)->quantize_model_kmeans_restarts = 1u;
    (*ppencoder)->quantize_model_kmeans_iter_override = 0;
    (*ppencoder)->quantize_model_kmeans_iter = 0u;
    (*ppencoder)->quantize_model_kmeans_iter_max_override = 0;
    (*ppencoder)->quantize_model_kmeans_iter_max = 20u;
    (*ppencoder)->quantize_model_kmeans_miniter_override = 0;
    (*ppencoder)->quantize_model_kmeans_miniter = 0u;
    (*ppencoder)->quantize_model_kmeans_polish_iter_override = 0;
    (*ppencoder)->quantize_model_kmeans_polish_iter = 0u;
    (*ppencoder)->quantize_model_kmeans_feedback_slots_override = 0;
    (*ppencoder)->quantize_model_kmeans_feedback_slots = 1u;
    (*ppencoder)->quantize_model_kmeans_feedback_interval_override = 0;
    (*ppencoder)->quantize_model_kmeans_feedback_interval = 1u;
    (*ppencoder)->quantize_model_kmedoids_algo_override = 0;
    (*ppencoder)->quantize_model_kmedoids_algo
        = SIXEL_PALETTE_KMEDOIDS_ALGO_AUTO;
    (*ppencoder)->quantize_model_kmedoids_seed_override = 0;
    (*ppencoder)->quantize_model_kmedoids_seed = 1u;
    (*ppencoder)->quantize_model_kmedoids_iter_override = 0;
    (*ppencoder)->quantize_model_kmedoids_iter = 0u;
    (*ppencoder)->quantize_model_kmedoids_sample_override = 0;
    (*ppencoder)->quantize_model_kmedoids_sample = 0u;
    (*ppencoder)->quantize_model_kmedoids_clara_trials_override = 0;
    (*ppencoder)->quantize_model_kmedoids_clara_trials = 0u;
    (*ppencoder)->quantize_model_kmedoids_clara_sample_override = 0;
    (*ppencoder)->quantize_model_kmedoids_clara_sample = 0u;
    (*ppencoder)->quantize_model_kmedoids_clarans_local_override = 0;
    (*ppencoder)->quantize_model_kmedoids_clarans_local = 0u;
    (*ppencoder)->quantize_model_kmedoids_clarans_neighbors_override = 0;
    (*ppencoder)->quantize_model_kmedoids_clarans_neighbors = 0u;
    (*ppencoder)->quantize_model_kmedoids_bandit_iter_override = 0;
    (*ppencoder)->quantize_model_kmedoids_bandit_iter = 0u;
    (*ppencoder)->quantize_model_kmedoids_bandit_candidates_override = 0;
    (*ppencoder)->quantize_model_kmedoids_bandit_candidates = 0u;
    (*ppencoder)->quantize_model_kmedoids_bandit_batch_override = 0;
    (*ppencoder)->quantize_model_kmedoids_bandit_batch = 0u;
    (*ppencoder)->quantize_model_kmedoids_histbits_override = 0;
    (*ppencoder)->quantize_model_kmedoids_histbits = 0u;
    (*ppencoder)->quantize_model_kmedoids_point_budget_override = 0;
    (*ppencoder)->quantize_model_kmedoids_point_budget = 0u;
    (*ppencoder)->quantize_model_kmedoids_rare_keep_override = 0;
    (*ppencoder)->quantize_model_kmedoids_rare_keep = 0u;
    (*ppencoder)->quantize_model_kmedoids_prune_mass_override = 0;
    (*ppencoder)->quantize_model_kmedoids_prune_mass = 0.0;
    (*ppencoder)->quantize_model_kmedoids_auction_override = 0;
    (*ppencoder)->quantize_model_kmedoids_auction = 0;
    (*ppencoder)->quantize_model_kmedoids_auction_shortlist_override = 0;
    (*ppencoder)->quantize_model_kmedoids_auction_shortlist = 4u;
    (*ppencoder)->quantize_model_kcenter_algo_override = 0;
    (*ppencoder)->quantize_model_kcenter_algo
        = SIXEL_PALETTE_KCENTER_ALGO_AUTO;
    (*ppencoder)->quantize_model_kcenter_profile_override = 0;
    (*ppencoder)->quantize_model_kcenter_profile
        = SIXEL_PALETTE_KCENTER_PROFILE_LEGACY;
    (*ppencoder)->quantize_model_kcenter_seed_override = 0;
    (*ppencoder)->quantize_model_kcenter_seed = 1u;
    (*ppencoder)->quantize_model_kcenter_restarts_override = 0;
    (*ppencoder)->quantize_model_kcenter_restarts = 1u;
    (*ppencoder)->quantize_model_kcenter_init_seeds_override = 0;
    (*ppencoder)->quantize_model_kcenter_init_seeds = 1u;
    (*ppencoder)->quantize_model_kcenter_iter_override = 0;
    (*ppencoder)->quantize_model_kcenter_iter = 16u;
    (*ppencoder)->quantize_model_kcenter_histbits_override = 0;
    (*ppencoder)->quantize_model_kcenter_histbits = 5u;
    (*ppencoder)->quantize_model_kcenter_point_budget_override = 0;
    (*ppencoder)->quantize_model_kcenter_point_budget = 0u;
    (*ppencoder)->quantize_model_kcenter_auto_policy_override = 0;
    (*ppencoder)->quantize_model_kcenter_auto_policy
        = SIXEL_PALETTE_KCENTER_AUTO_POLICY_LEGACY;
    (*ppencoder)->quantize_model_kcenter_auto_fft_threshold_override = 0;
    (*ppencoder)->quantize_model_kcenter_auto_fft_threshold = 2048u;
    (*ppencoder)->quantize_model_kcenter_space_policy_override = 0;
    (*ppencoder)->quantize_model_kcenter_space_policy
        = SIXEL_PALETTE_KCENTER_SPACE_POLICY_LEGACY;
    (*ppencoder)->quantize_model_kcenter_candidate_policy_override = 0;
    (*ppencoder)->quantize_model_kcenter_candidate_policy
        = SIXEL_PALETTE_KCENTER_CANDIDATE_POLICY_LEGACY;
    (*ppencoder)->quantize_model_kcenter_rare_keep_override = 0;
    (*ppencoder)->quantize_model_kcenter_rare_keep = 0u;
    (*ppencoder)->quantize_model_kcenter_budget_policy_override = 0;
    (*ppencoder)->quantize_model_kcenter_budget_policy
        = SIXEL_PALETTE_KCENTER_BUDGET_POLICY_LEGACY;
    (*ppencoder)->quantize_model_kcenter_budget_scale_override = 0;
    (*ppencoder)->quantize_model_kcenter_budget_scale = 1.0;
    (*ppencoder)->quantize_model_kcenter_swap_topk_override = 0;
    (*ppencoder)->quantize_model_kcenter_swap_topk = 1u;
    (*ppencoder)->quantize_model_kcenter_swap_update_override = 0;
    (*ppencoder)->quantize_model_kcenter_swap_update
        = SIXEL_PALETTE_KCENTER_SWAP_UPDATE_FULL;
    (*ppencoder)->quantize_model_kcenter_swap_patience_override = 0;
    (*ppencoder)->quantize_model_kcenter_swap_patience = 0u;
    (*ppencoder)->quantize_model_kcenter_swap_min_gain_override = 0;
    (*ppencoder)->quantize_model_kcenter_swap_min_gain = 0.0;
    (*ppencoder)->quantize_model_kcenter_prune_mass_override = 0;
    (*ppencoder)->quantize_model_kcenter_prune_mass = 0.995;
    (*ppencoder)->merge_policy_override = 0;
    (*ppencoder)->final_merge_mode = SIXEL_FINAL_MERGE_AUTO;
    (*ppencoder)->merge_policy_oversplit_override = 0;
    (*ppencoder)->merge_policy_oversplit = 1.81;
    (*ppencoder)->merge_policy_lloyd_override = 0;
    (*ppencoder)->merge_policy_lloyd = 3u;
    (*ppencoder)->merge_policy_channel_factor_l_override = 0;
    (*ppencoder)->merge_policy_channel_factor_l = 1.0 / 3.0;
    (*ppencoder)->cover_policy_override = 0;
    (*ppencoder)->cover_policy_grow_override = 0;
    (*ppencoder)->cover_policy_grow = 0;
    (*ppencoder)->cover_policy_mode_override = 0;
    (*ppencoder)->cover_policy_mode = SIXEL_PALETTE_COVER_MODE_SOFT;
    (*ppencoder)->cover_policy = SIXEL_PALETTE_COVER_AUTO;
    (*ppencoder)->clamp_policy = SIXEL_DITHER_CLAMP_AUTO;
    (*ppencoder)->clamp_policy_override = 0;
    (*ppencoder)->clamp_threshold = SIXEL_DITHER_CLAMP_THRESHOLD;
    (*ppencoder)->clamp_threshold_override = 0;
    (*ppencoder)->snap_policy_override = 0;
    (*ppencoder)->snap_policy =
        SIXEL_PALETTE_SNAP_POLICY_NONE;
    (*ppencoder)->snap_policy_grid_override = 0;
    (*ppencoder)->snap_policy_grid = 0;
    (*ppencoder)->snap_policy_timing_override = 0;
    (*ppencoder)->snap_policy_timing =
        SIXEL_PALETTE_SNAP_TIMING_ONCE;
    (*ppencoder)->snap_policy_approach_rate_override = 0;
    (*ppencoder)->snap_policy_approach_rate = 1.0;
    (*ppencoder)->snap_policy_channel_factor_l_override = 0;
    (*ppencoder)->snap_policy_channel_factor_l = 0.85;
    (*ppencoder)->lut_policy            = SIXEL_LUT_POLICY_AUTO;
    (*ppencoder)->lut_policy_override   = 0;
    (*ppencoder)->lut_policy_shared_instance_override = 0;
    (*ppencoder)->lut_policy_shared_instance = 0;
    (*ppencoder)->lut_policy_packing_override = 0;
    (*ppencoder)->lut_policy_packing = SIXEL_LOOKUP_PACK_LINEAR;
    (*ppencoder)->lut_policy_fhedt_resolution_override = 0;
    (*ppencoder)->lut_policy_fhedt_resolution = 64;
    (*ppencoder)->lut_policy_fhedt_refine_override = 0;
    (*ppencoder)->lut_policy_fhedt_refine = 1;
    (*ppencoder)->lut_policy_fhedt_weights_override = 0;
    memset((*ppencoder)->lut_policy_fhedt_weights, 0,
           sizeof((*ppencoder)->lut_policy_fhedt_weights));
    (*ppencoder)->lut_policy_fhedt_shared_override = 0;
    (*ppencoder)->lut_policy_fhedt_shared = 1;
    (*ppencoder)->lut_policy_fhedt_use_dist2_override = 0;
    (*ppencoder)->lut_policy_fhedt_use_dist2 = 0;
    (*ppencoder)->lut_policy_fhedt_use_cache_override = 0;
    (*ppencoder)->lut_policy_fhedt_use_cache = 0;
    (*ppencoder)->lut_policy_fhedt_tile_xy_override = 0;
    (*ppencoder)->lut_policy_fhedt_tile_xy = 0u;
    (*ppencoder)->lut_policy_fhedt_tile_depth_override = 0;
    (*ppencoder)->lut_policy_fhedt_tile_depth = 0u;
    (*ppencoder)->lut_policy_fhedt_first_touch_override = 0;
    (*ppencoder)->lut_policy_fhedt_first_touch = 0;
    (*ppencoder)->gpu_policy            = SIXEL_GPU_POLICY_OFF;
    (*ppencoder)->gpu_palette_threshold_override = 0;
    (*ppencoder)->gpu_palette_threshold =
        (size_t)SIXEL_GPU_PALETTE_AUTO_THRESHOLD_DEFAULT;
    (*ppencoder)->gpu_body_threshold_override = 0;
    (*ppencoder)->gpu_body_threshold =
        (size_t)SIXEL_GPU_BODY_AUTO_THRESHOLD_DEFAULT;
    (*ppencoder)->method_for_resampling = SIXEL_RES_BILINEAR;
    (*ppencoder)->loop_mode             = SIXEL_LOOP_AUTO;
    (*ppencoder)->palette_type          = SIXEL_PALETTETYPE_AUTO;
    (*ppencoder)->f8bit                 = 0;
    (*ppencoder)->has_gri_arg_limit     = 0;
    (*ppencoder)->finvert               = 0;
    (*ppencoder)->fuse_macro            = 0;
    (*ppencoder)->fdrcs                 = 0;
    (*ppencoder)->fignore_delay         = 0;
    (*ppencoder)->fstatic               = 0;
    (*ppencoder)->animation_hide_cursor = 0;
    (*ppencoder)->animation_hide_cursor_override = 0;
    (*ppencoder)->cell_width            = 0;
    (*ppencoder)->cell_height           = 0;
    (*ppencoder)->pixelwidth            = (-1);
    (*ppencoder)->pixelheight           = (-1);
    (*ppencoder)->percentwidth          = (-1);
    (*ppencoder)->percentheight         = (-1);
    (*ppencoder)->clipx                 = 0;
    (*ppencoder)->clipy                 = 0;
    (*ppencoder)->clipwidth             = 0;
    (*ppencoder)->clipheight            = 0;
    (*ppencoder)->clipfirst             = 0;
    (*ppencoder)->macro_number          = (-1);
    (*ppencoder)->verbose               = 0;
    (*ppencoder)->penetrate_multiplexer = 0;
    (*ppencoder)->encode_policy         = SIXEL_ENCODEPOLICY_AUTO;
    (*ppencoder)->clustering_override = NULL;
    (*ppencoder)->clustering_icc = NULL;
    (*ppencoder)->working_icc = NULL;
    (*ppencoder)->working_linear = NULL;
    (*ppencoder)->working = sixel_color_geometry(SIXEL_COLORSPACE_SRGB);
    (*ppencoder)->working_override = NULL;
    (*ppencoder)->output_colorspace     = SIXEL_COLORSPACE_SRGB;
    (*ppencoder)->output_bpc            = 0;
    (*ppencoder)->output_bpc_black      = 0.0;
    (*ppencoder)->output_color_definition = SIXEL_PALETTE_OUTPUT_LEGACY;
    (*ppencoder)->output_icc = NULL;
    (*ppencoder)->output_gamut = SIXEL_GAMUT_AUTO;
    (*ppencoder)->output_gamut_diffusion = SIXEL_TARGET_COLOR_AIM_SOURCE;
    (*ppencoder)->output_gamut_samples = SIXEL_TARGET_COLOR_CLUSTER_SOURCE;
    (*ppencoder)->output_gamut_aim_method = SIXEL_TARGET_COLOR_METHOD_EXACT;
    (*ppencoder)->gamut_mapper = NULL;
    (*ppencoder)->precision_prefer_float32 = 0;
    (*ppencoder)->precision_requested = SIXEL_OPTION_PRECISION_AUTO;
    (*ppencoder)->prefer_float32        = 0;
    (*ppencoder)->ormode                = 0;
    (*ppencoder)->transparent_policy = SIXEL_ALPHA_POLICY_AUTO;
    (*ppencoder)->transparent_policy_override = 0;
    (*ppencoder)->background_policy =
        SIXEL_BACKGROUND_POLICY_FILE_FIRST;
    (*ppencoder)->background_policy_override = 0;
    (*ppencoder)->transparent_offset_left = 0;
    (*ppencoder)->transparent_offset_top = 0;
    (*ppencoder)->retained_plane = NULL;
    (*ppencoder)->accumulation_pixels   = NULL;
    (*ppencoder)->accumulation_pixels_size = 0;
    (*ppencoder)->accumulation_valid_mask = NULL;
    (*ppencoder)->accumulation_valid_mask_size = 0;
    (*ppencoder)->accumulation_mask     = NULL;
    (*ppencoder)->accumulation_mask_size = 0;
    (*ppencoder)->accumulation_width    = 0;
    (*ppencoder)->accumulation_height   = 0;
    (*ppencoder)->accumulation_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    (*ppencoder)->accumulation_color_definition =
        SIXEL_PALETTE_OUTPUT_LEGACY;
    (*ppencoder)->accumulation_colorspace = SIXEL_COLORSPACE_SRGB;
    (*ppencoder)->update_policy = SIXEL_UPDATE_POLICY_FULL;
    (*ppencoder)->progressive_enabled = 0;
    (*ppencoder)->progressive_override = 0;
    (*ppencoder)->progressive_stop_threshold = SIXEL_OPTION_DOUBLE_AUTO;
    (*ppencoder)->progressive_max_passes = 0;
    (*ppencoder)->progressive_max_seconds =
        SIXEL_PRESENTATION_DEFAULT_MAX_SECONDS;
    (*ppencoder)->progressive_stop_override = 0;
    (*ppencoder)->progressive_passes_override = 0;
    (*ppencoder)->progressive_seconds_override = 0;
    (*ppencoder)->presentation = NULL;
    (*ppencoder)->sixdelta_enabled      = 0;
    (*ppencoder)->sixdelta_threshold    = 0u;
    sixel_encoder_residual_defaults(*ppencoder);
    memset(&(*ppencoder)->residual_state, 0,
           sizeof((*ppencoder)->residual_state));
    (*ppencoder)->sixdelta_threshold_limit = 255u;
    (*ppencoder)->sixdelta_refinement_needed = 0;
    (*ppencoder)->sixdelta_painted_pixels = 0u;
    (*ppencoder)->sixdelta_threshold_override = 0;
    (*ppencoder)->sixdelta_error_mode   = SIXEL_6DELTA_ERROR_DIFFUSE;
    (*ppencoder)->sixdelta_error_mode_override = 0;
    (*ppencoder)->sixdelta_plane_width  = 0;
    (*ppencoder)->sixdelta_plane_height = 0;
    (*ppencoder)->sixdelta_origin_x     = 0;
    (*ppencoder)->sixdelta_origin_y     = 0;
    (*ppencoder)->accumulation_valid    = 0;
    (*ppencoder)->pipe_mode             = 0;
    (*ppencoder)->bgcolor               = NULL;
    (*ppencoder)->bgcolor_source        = SIXEL_LOADER_BGCOLOR_SOURCE_EXPLICIT;
    (*ppencoder)->outfd                 = STDOUT_FILENO;
    (*ppencoder)->tile_outfd            = (-1);
    (*ppencoder)->finsecure             = 0;
    (*ppencoder)->cancel_flag           = NULL;
    (*ppencoder)->cancel_function       = NULL;
    (*ppencoder)->cancel_context        = NULL;
    (*ppencoder)->dither_cache          = NULL;
    (*ppencoder)->fixed_palette_source  = NULL;
    (*ppencoder)->fixed_palette_colorspace = SIXEL_COLORSPACE_SRGB;
    (*ppencoder)->fixed_palette_working = NULL;
    (*ppencoder)->fixed_palette_output = SIXEL_COLORSPACE_SRGB;
    (*ppencoder)->fixed_palette_definition = SIXEL_PALETTE_OUTPUT_LEGACY;
    (*ppencoder)->fixed_palette_hls = 0;
    (*ppencoder)->diagnostic_dither     = NULL;
    (*ppencoder)->drcs_charset_no       = 1u;
    (*ppencoder)->drcs_mmv              = 2;
    (*ppencoder)->capture_palette       = NULL;
    (*ppencoder)->capture_palette_size  = 0;
    (*ppencoder)->capture_ncolors       = 0;
    (*ppencoder)->capture_valid         = 0;
    (*ppencoder)->output_is_png         = 0;
    (*ppencoder)->output_png_to_stdout  = 0;
    (*ppencoder)->png_output_path       = NULL;
    (*ppencoder)->sixel_output_path     = NULL;
    (*ppencoder)->defer_sixel_outfile   = 0;
    (*ppencoder)->cli_input_count       = 0;
    (*ppencoder)->cli_inputs            = NULL;
    (*ppencoder)->clipboard_output_active = 0;
    (*ppencoder)->clipboard_output_format[0] = '\0';
    (*ppencoder)->clipboard_output_path = NULL;
    (*ppencoder)->logger                = NULL;
    (*ppencoder)->parallel_job_id       = -1;
    (*ppencoder)->palette_job_enabled   = 1;
    sixel_encoding_planner_init(&(*ppencoder)->planner);
    (*ppencoder)->allocator             = allocator;

    /* Registry defaults are applied before explicit CLI/API options. */
    prefer_float32 = 0;
    env_result = sixel_option_resolve_scalar_environment(
        SIXEL_OPTION_SCHEMA_PRECISION,
        &env_value,
        NULL,
        0u);
    if (env_result == SIXEL_OPTION_ENVIRONMENT_MATCH) {
        (*ppencoder)->precision_requested = env_value.int_value;
        prefer_float32 =
            env_value.int_value == SIXEL_OPTION_PRECISION_FLOAT32;
    }
    (*ppencoder)->precision_prefer_float32 = prefer_float32;
    (*ppencoder)->prefer_float32 = prefer_float32;

    env_result = sixel_option_resolve_scalar_environment(
        SIXEL_OPTION_SCHEMA_LUT_POLICY,
        &env_value,
        NULL,
        0u);
    if (env_result == SIXEL_OPTION_ENVIRONMENT_MATCH) {
        (*ppencoder)->lut_policy = env_value.int_value;
        (*ppencoder)->lut_policy_override = 1;
        (*ppencoder)->lut_policy_shared_instance_override = 0;
        (*ppencoder)->lut_policy_shared_instance = 0;
    }

    gpu_policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_GPU_POLICY);
    sixel_option_apply_suboption_environment(
        gpu_policy_schema,
        NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    gpu_policy_environment = sixel_option_resolve_argument_environment(
        SIXEL_OPTION_SCHEMA_GPU_POLICY);
    if (gpu_policy_environment != NULL &&
        SIXEL_SUCCEEDED(sixel_option_parse_argument_with_suboptions(
            gpu_policy_environment,
            gpu_policy_schema,
            SIXEL_OPTION_SCOPE_ENCODER,
            &gpu_policy_resolution,
            NULL,
            0u)) &&
        gpu_policy_resolution.assignment_count == 0u) {
        (*ppencoder)->gpu_policy =
            gpu_policy_resolution.resolved_base_value;
    }
    sixel_option_free_argument_resolution(&gpu_policy_resolution);

    /* The base environment selects a policy; tuning alone never enables it. */
    policy_schema = sixel_option_registry_get(SIXEL_OPTION_SCHEMA_UPDATE_POLICY);
    update_policy_environment = sixel_option_resolve_argument_environment(
        SIXEL_OPTION_SCHEMA_UPDATE_POLICY);
    if (update_policy_environment != NULL &&
        SIXEL_SUCCEEDED(sixel_option_parse_argument_with_suboptions(
            update_policy_environment, policy_schema,
            SIXEL_OPTION_SCOPE_ENCODER, &update_policy_resolution,
            NULL, 0u)) &&
        update_policy_resolution.assignment_count == 0u) {
        (*ppencoder)->update_policy =
            update_policy_resolution.resolved_base_value;
        (*ppencoder)->sixdelta_enabled =
            (*ppencoder)->update_policy != SIXEL_UPDATE_POLICY_FULL;
        (*ppencoder)->progressive_enabled =
            (*ppencoder)->update_policy == SIXEL_UPDATE_POLICY_PROGRESSIVE;
        sixel_option_apply_suboption_environment(
            policy_schema, update_policy_resolution.base_def,
            SIXEL_OPTION_SCOPE_ENCODER, *ppencoder,
            SIXEL_SUBOPTION_TARGET_ENCODER);
    }
    sixel_option_free_argument_resolution(&update_policy_resolution);

    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_QUANTIZE_MODEL);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_SAMPLING_POLICY);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_SAMPLING_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            &policy_value)) {
        (*ppencoder)->palette_sampling_policy = policy_value;
        (*ppencoder)->palette_sampling_override = 1;
    }

    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_BINNING_POLICY);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_BINNING_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            &policy_value)) {
        (*ppencoder)->palette_binning_policy = policy_value;
        (*ppencoder)->palette_binning_override = 1;
        (*ppencoder)->palette_binning_origin =
            SIXEL_PALETTE_POLICY_ORIGIN_ENVIRONMENT;
    }

    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_MERGE_POLICY);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_MERGE_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            &policy_value)) {
        (*ppencoder)->merge_policy_override = 1;
        (*ppencoder)->final_merge_mode = policy_value;
    }

    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_COVER_POLICY);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_COVER_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            &policy_value)) {
        (*ppencoder)->cover_policy = policy_value;
        (*ppencoder)->cover_policy_override = 1;
    }

    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_CLAMP_POLICY);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_CLAMP_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            &policy_value)) {
        (*ppencoder)->clamp_policy = policy_value;
        (*ppencoder)->clamp_policy_override = 1;
    }

    policy_schema = sixel_option_registry_get(
        SIXEL_OPTION_SCHEMA_SNAP_POLICY);
    sixel_option_apply_suboption_environment(
        policy_schema,
        policy_schema != NULL ? policy_schema->values : NULL,
        SIXEL_OPTION_SCOPE_ENCODER,
        *ppencoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (sixel_option_resolve_registered_base_environment(
            SIXEL_OPTION_SCHEMA_SNAP_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            &policy_value)) {
        (*ppencoder)->snap_policy = policy_value;
        (*ppencoder)->snap_policy_override = 1;
    }

    env_default_bgcolor = sixel_option_resolve_argument_environment(
        SIXEL_OPTION_SCHEMA_BGCOLOR);
    if (env_default_bgcolor != NULL) {
        status = sixel_parse_x_colorspec(&(*ppencoder)->bgcolor,
                                         env_default_bgcolor,
                                         allocator);
        if (SIXEL_FAILED(status)) {
            goto error;
        }
        (*ppencoder)->bgcolor_source = SIXEL_LOADER_BGCOLOR_SOURCE_ENV;
    }

    env_result = sixel_option_resolve_scalar_environment(
        SIXEL_OPTION_SCHEMA_COLORS,
        &env_value,
        NULL,
        0u);
    if (env_result == SIXEL_OPTION_ENVIRONMENT_MATCH) {
        (*ppencoder)->reqcolors = (int)env_value.uint_value;
    }

#if SIXEL_ENABLE_THREADS
    status = sixel_mutex_init(&(*ppencoder)->operation_mutex);
    if (status != SIXEL_OK) {
        goto error;
    }
    status = sixel_cond_init(&(*ppencoder)->operation_cond);
    if (status != SIXEL_OK) {
        sixel_mutex_destroy(&(*ppencoder)->operation_mutex);
        goto error;
    }
    (*ppencoder)->operation_initialized = 1;
#endif

    status = sixel_encoder_validate_residual(*ppencoder, 0);
    if (status != SIXEL_OK) goto error;

    /* Common output tuning applies even when -U is omitted. The default
     * endpoint is still sRGB; an ICC path never selects ICC on its own. */
    status = sixel_encoder_set_output_color(*ppencoder, "srgb");
    if (SIXEL_FAILED(status)) {
        goto error;
    }

    goto end;

error:
    /* Environment settings may already own storage when synchronization
     * setup fails. All destructor fields are initialized before this path. */
    sixel_encoder_unref(*ppencoder);
    *ppencoder = NULL;

end:
    return status;
}


/* create encoder object (deprecated version) */
SIXELAPI /* deprecated */ sixel_encoder_t *
sixel_encoder_create(void)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_encoder_t *encoder = NULL;

    status = sixel_encoder_new(&encoder, NULL);
    if (SIXEL_FAILED(status)) {
        return NULL;
    }

    return encoder;
}


/* destroy encoder object */
static void
sixel_encoder_destroy(sixel_encoder_t *encoder)
{
    sixel_allocator_t *allocator;

    if (encoder) {
        allocator = encoder->allocator;
        sixel_refresh_spatial_free(encoder->refresh_spatial_state);
        sixel_cdef_free(encoder->clustering_icc);
        sixel_cdef_free(encoder->working_icc);
        sixel_cdef_free(encoder->working_linear);
        sixel_cdef_free(encoder->output_icc);
        sixel_gamut_free(encoder->gamut_mapper);
        sixel_allocator_free(allocator, encoder->mapfile);
        sixel_allocator_free(allocator, encoder->palette_output);
        sixel_allocator_free(allocator, encoder->loader_order);
        sixel_allocator_free(allocator, encoder->bgcolor);
        sixel_encoder_clear_dither_cache(encoder);
        sixel_dither_unref((sixel_dither_t *)encoder->diagnostic_dither);
        if (encoder->outfd >= 0
            && encoder->outfd != STDOUT_FILENO
            && encoder->outfd != STDERR_FILENO) {
            (void)sixel_compat_close(encoder->outfd);
        }
        if (encoder->tile_outfd >= 0
            && encoder->tile_outfd != encoder->outfd
            && encoder->tile_outfd != STDOUT_FILENO
            && encoder->tile_outfd != STDERR_FILENO) {
            (void)sixel_compat_close(encoder->tile_outfd);
        }
        if (encoder->clipboard_output_path != NULL) {
            (void)sixel_compat_unlink(encoder->clipboard_output_path);
            encoder->clipboard_output_path = NULL;
        }
        encoder->clipboard_output_active = 0;
        encoder->clipboard_output_format[0] = '\0';
        if (encoder->retained_plane != NULL) {
            encoder->retained_plane->vtbl->unref(encoder->retained_plane);
        }
        sixel_allocator_free(allocator, encoder->accumulation_mask);
        sixel_allocator_free(allocator, encoder->capture_palette);
        sixel_allocator_free(allocator, encoder->png_output_path);
        sixel_allocator_free(allocator, encoder->sixel_output_path);
        if (encoder->operation_initialized) {
            sixel_cond_destroy(&encoder->operation_cond);
            sixel_mutex_destroy(&encoder->operation_mutex);
        }
        sixel_allocator_free(allocator, encoder);
        sixel_allocator_unref(allocator);
    }
}


/* increase reference count of encoder object (thread-safe) */
SIXELAPI void
sixel_encoder_ref(sixel_encoder_t *encoder)
{
    if (encoder == NULL) {
        return;
    }

    (void)sixel_atomic_fetch_add_u32(&encoder->ref, 1u);
}


/* decrease reference count of encoder object (thread-safe) */
SIXELAPI void
sixel_encoder_unref(sixel_encoder_t *encoder)
{
    unsigned int previous;

    if (encoder == NULL) {
        return;
    }

    previous = sixel_atomic_fetch_sub_u32(&encoder->ref, 1u);
    if (previous == 1u) {
        sixel_encoder_destroy(encoder);
    }
}


/* set cancel state flag to encoder object */
static SIXELSTATUS
sixel_encoder_set_cancel_flag_owned(
    sixel_encoder_t /* in */ *encoder,
    int             /* in */ *cancel_flag
)
{
    SIXELSTATUS status = SIXEL_OK;

    encoder->cancel_flag = cancel_flag;

    return status;
}

/* set cancel callback to encoder object */
static SIXELSTATUS
sixel_encoder_set_cancel_callback_owned(
    sixel_encoder_t       /* in */ *encoder,
    sixel_cancel_function /* in */ cancel_function,
    void                  /* in */ *cancel_context
)
{
    SIXELSTATUS status;

    status = SIXEL_OK;
    if (encoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_cancel_callback: encoder is null.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    encoder->cancel_function = cancel_function;
    encoder->cancel_context = cancel_context;

end:
    return status;
}

static SIXELSTATUS
sixel_encoder_set_6delta_plane_size_owned(
    sixel_encoder_t /* in */ *encoder,
    int             /* in */ width,
    int             /* in */ height)
{
    if (encoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_6delta_plane_size: encoder is null.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (width < 0 || height < 0) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_6delta_plane_size: "
            "plane extents must not be negative.");
        return SIXEL_BAD_ARGUMENT;
    }
    if ((width == 0) != (height == 0)) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_6delta_plane_size: "
            "pass zero for both extents to restore the default plane.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (width != 0 &&
            sixel_encoder_6delta_plane_rgb_bytes(width, height) == 0u) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_6delta_plane_size: plane is too large.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->sixdelta_plane_width == width &&
        encoder->sixdelta_plane_height == height) {
        return SIXEL_OK;
    }
    encoder->sixdelta_plane_width = width;
    encoder->sixdelta_plane_height = height;

    sixel_encoder_revision_advance(encoder, &encoder->configuration_revision);
    return sixel_encoder_invalidate_6delta_plane_owned(encoder);
}


static SIXELSTATUS
sixel_encoder_set_6delta_plane_origin_owned(
    sixel_encoder_t /* in */ *encoder,
    int             /* in */ x,
    int             /* in */ y)
{
    if (encoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_6delta_plane_origin: encoder is null.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (x < 0 || y < 0) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_6delta_plane_origin: "
            "origin must not be negative.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (!sixel_encoder_refresh_enabled(encoder) &&
            (encoder->sixdelta_origin_x != x ||
            encoder->sixdelta_origin_y != y)) {
        memset(&encoder->residual_state, 0, sizeof(encoder->residual_state));
    }
    encoder->sixdelta_origin_x = x;
    encoder->sixdelta_origin_y = y;

    return SIXEL_OK;
}


SIXELSTATUS
sixel_encoder_invalidate_6delta_plane_owned(
    sixel_encoder_t /* in */ *encoder)
{
    if (encoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_invalidate_6delta_plane: encoder is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    if (encoder->option_staging) {
        encoder->option_invalidate_history = 1;
        return SIXEL_OK;
    }

    memset(&encoder->residual_state, 0, sizeof(encoder->residual_state));
    sixel_encoder_revision_advance(encoder, &encoder->history_revision);
    if (encoder->retained_plane != NULL) {
        encoder->retained_plane->vtbl->unref(encoder->retained_plane);
        encoder->retained_plane = NULL;
    }
    encoder->accumulation_valid_mask = NULL;
    encoder->accumulation_valid_mask_size = 0;
    encoder->accumulation_pixels = NULL;
    encoder->accumulation_pixels_size = 0u;
    encoder->accumulation_width = 0;
    encoder->accumulation_height = 0;
    encoder->accumulation_pixelformat = SIXEL_PIXELFORMAT_RGB888;
    encoder->accumulation_color_definition =
        encoder->output_color_definition;
    encoder->accumulation_colorspace = encoder->output_colorspace;
    encoder->accumulation_valid = 0;
    encoder->sixdelta_refinement_needed = 0;
    encoder->sixdelta_painted_pixels = 0u;


    return SIXEL_OK;
}

void
sixel_encoder_commit_repair(sixel_encoder_t *encoder,
    sixel_repair_commit_t const *records, size_t count)
{
    size_t i;

    if (SIXEL_FAILED(sixel_retained_plane_legacy_map(encoder->retained_plane,
            &encoder->accumulation_pixels,
            &encoder->accumulation_valid_mask))) {
        (void)sixel_encoder_invalidate_6delta_plane_owned(encoder);
        return;
    }
    for (i = 0; i < count; ++i) {
        memcpy(encoder->accumulation_pixels + records[i].position * 3,
               records[i].rgb, 3);
        encoder->accumulation_valid_mask[records[i].position] = 1;
    }
    sixel_retained_plane_legacy_unmap(encoder->retained_plane);
    sixel_encoder_revision_advance(encoder, &encoder->history_revision);
    encoder->sixdelta_painted_pixels = count;
    /* This reports the latest frame's approximate early keeps, not whether
     * the whole repair domain has reached its completion threshold. */
    encoder->sixdelta_refinement_needed = 0;
}

static SIXELSTATUS
sixel_encoder_set_6delta_threshold_limit_owned(sixel_encoder_t *encoder,
                                        unsigned int threshold)
{
    if (encoder == NULL || threshold > 255u) {
        return SIXEL_BAD_ARGUMENT;
    }
    encoder->sixdelta_threshold_limit = threshold;
    return SIXEL_OK;
}

static int
sixel_encoder_needs_6delta_refinement_owned(sixel_encoder_t const *encoder)
{
    return encoder != NULL && encoder->sixdelta_enabled &&
        encoder->accumulation_valid && encoder->sixdelta_refinement_needed;
}

static size_t
sixel_encoder_get_6delta_painted_pixels_owned(sixel_encoder_t const *encoder)
{
    return encoder != NULL && encoder->sixdelta_enabled &&
        encoder->accumulation_valid ? encoder->sixdelta_painted_pixels : 0u;
}


static SIXELSTATUS
sixel_encoder_set_accumulation_buffer_owned(
    sixel_encoder_t     /* in */ *encoder,
    unsigned char const /* in */ *pixels,
    int                 /* in */ width,
    int                 /* in */ height,
    int                 /* in */ pixelformat)
{
    SIXELSTATUS status;
    unsigned char *rgb;
    size_t rgb_size;

    status = SIXEL_FALSE;
    rgb = NULL;
    rgb_size = 0u;
    if (encoder == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_set_accumulation_buffer: encoder is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    if (pixels == NULL) {
        if (encoder->retained_plane != NULL) {
            encoder->retained_plane->vtbl->unref(encoder->retained_plane);
            encoder->retained_plane = NULL;
        }
        sixel_allocator_free(encoder->allocator,
                             encoder->accumulation_mask);
        encoder->accumulation_pixels = NULL;
        encoder->accumulation_pixels_size = 0u;
        encoder->accumulation_valid_mask = NULL;
        encoder->accumulation_valid_mask_size = 0u;
        encoder->accumulation_mask = NULL;
        encoder->accumulation_mask_size = 0u;
        encoder->accumulation_width = 0;
        encoder->accumulation_height = 0;
        encoder->accumulation_pixelformat = SIXEL_PIXELFORMAT_RGB888;
        encoder->accumulation_color_definition =
            encoder->output_color_definition;
        encoder->accumulation_colorspace = encoder->output_colorspace;
        encoder->accumulation_valid = 0;
        memset(&encoder->residual_state, 0, sizeof(encoder->residual_state));
        sixel_encoder_revision_advance(encoder, &encoder->history_revision);
        return SIXEL_OK;
    }

    status = sixel_encoder_normalize_pixels_to_rgb888(encoder->allocator,
                                                      pixels,
                                                      width,
                                                      height,
                                                      pixelformat,
                                                      &rgb,
                                                      &rgb_size);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    status = sixel_encoder_reset_6delta_plane(encoder, width, height);
    if (SIXEL_FAILED(status)) goto end;
    status = sixel_retained_plane_legacy_map(encoder->retained_plane,
        &encoder->accumulation_pixels, &encoder->accumulation_valid_mask);
    if (SIXEL_FAILED(status)) goto end;
    memcpy(encoder->accumulation_pixels, rgb, rgb_size);
    memset(encoder->accumulation_valid_mask, 1, rgb_size / 3u);
    sixel_retained_plane_legacy_unmap(encoder->retained_plane);
    encoder->accumulation_valid = 1;
    /*
     * The supplied buffer is the retained plane, so it also defines the plane
     * geometry.  Otherwise a previously declared plane size would immediately
     * invalidate the buffer the caller just seeded.
     */
    encoder->sixdelta_plane_width = width;
    encoder->sixdelta_plane_height = height;
    memset(&encoder->residual_state, 0, sizeof(encoder->residual_state));
    sixel_encoder_revision_advance(encoder, &encoder->history_revision);
    status = SIXEL_OK;

end:
    sixel_allocator_free(encoder->allocator, rgb);
    return status;
}


static int
is_png_target(char const *path)
{
    size_t len;
    int matched;

    /*
     * Detect PNG requests from explicit prefixes or a ".png" suffix:
     *
     *   argument
     *   |
     *   v
     *   .............. . p n g
     *   ^             ^^^^^^^^^
     *   |             +-- case-insensitive suffix comparison
     *   +-- accepts the "png:" inline prefix used for stdout capture
     */

    len = 0;
    matched = 0;

    if (path == NULL) {
        return 0;
    }

    if (strncmp(path, "png:", 4) == 0) {
        return path[4] != '\0';
    }

    len = strlen(path);
    if (len >= 4) {
        matched = (tolower((unsigned char)path[len - 4]) == '.')
            && (tolower((unsigned char)path[len - 3]) == 'p')
            && (tolower((unsigned char)path[len - 2]) == 'n')
            && (tolower((unsigned char)path[len - 1]) == 'g');
    }

    return matched;
}


static char const *
png_target_payload_view(char const *argument)
{
    /*
     * Inline PNG targets split into either a prefix/payload pair or rely on
     * a simple file-name suffix:
     *
     *   +--------------+------------+-------------+
     *   | form         | payload    | destination |
     *   +--------------+------------+-------------+
     *   | png:         | -          | stdout      |
     *   | png:         | filename   | filesystem  |
     *   | *.png        | filename   | filesystem  |
     *   +--------------+------------+-------------+
     *
     * The caller only needs the payload column, so we expose it here.  When
     * the user omits the prefix we simply echo the original pointer so the
     * caller can copy the value verbatim.
     */
    if (argument == NULL) {
        return NULL;
    }
    if (strncmp(argument, "png:", 4) == 0) {
        return argument + 4;
    }

    return argument;
}

static int
sixel_encoder_parse_crop_geometry(char const *value,
                                  int *width,
                                  int *height,
                                  int *offset_x,
                                  int *offset_y)
{
    long parsed;
    char *endptr;
    char const *cursor;

    parsed = 0L;
    endptr = NULL;
    cursor = NULL;

    if (value == NULL || width == NULL || height == NULL ||
        offset_x == NULL || offset_y == NULL) {
        return 0;
    }

    /*
     * Crop geometry uses a fixed grammar:
     *
     *   <width>x<height>+<x>+<y>
     *
     * The parser walks each token with strtol() and validates the expected
     * delimiter so MSVCRT avoids sscanf_s() constraints.
     */
    cursor = value;
    errno = 0;
    parsed = strtol(cursor, &endptr, 10);
    if (endptr == cursor || errno == ERANGE ||
        parsed <= 0L || parsed > (long)INT_MAX) {
        return 0;
    }
    if (*endptr != 'x') {
        return 0;
    }
    *width = (int)parsed;

    cursor = endptr + 1;
    errno = 0;
    parsed = strtol(cursor, &endptr, 10);
    if (endptr == cursor || errno == ERANGE ||
        parsed <= 0L || parsed > (long)INT_MAX) {
        return 0;
    }
    if (*endptr != '+') {
        return 0;
    }
    *height = (int)parsed;

    cursor = endptr + 1;
    errno = 0;
    parsed = strtol(cursor, &endptr, 10);
    if (endptr == cursor || errno == ERANGE ||
        parsed < 0L || parsed > (long)INT_MAX) {
        return 0;
    }
    if (*endptr != '+') {
        return 0;
    }
    *offset_x = (int)parsed;

    cursor = endptr + 1;
    errno = 0;
    parsed = strtol(cursor, &endptr, 10);
    if (endptr == cursor || errno == ERANGE ||
        parsed < 0L || parsed > (long)INT_MAX) {
        return 0;
    }
    if (*endptr != '\0') {
        return 0;
    }
    *offset_y = (int)parsed;

    return 1;
}

static int
sixel_encoder_parse_dimension_value(char const *value,
                                    long *number,
                                    char const **suffix)
{
    long parsed;
    char *endptr;

    parsed = 0L;
    endptr = NULL;

    if (value == NULL || number == NULL || suffix == NULL) {
        return 0;
    }

    errno = 0;
    parsed = strtol(value, &endptr, 10);
    if (endptr == value || errno == ERANGE) {
        return 0;
    }

    *number = parsed;
    *suffix = endptr;
    return 1;
}

static SIXELSTATUS
sixel_encoder_parse_quantize_model_argument(
    char const *value,
    sixel_option_argument_list_resolution_t *resolution,
    char *diagnostic,
    size_t diagnostic_size)
{
    SIXELSTATUS status;

    status = SIXEL_OK;
    if (resolution == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_option_parse_argument_list_with_suboptions(
        value,
        sixel_option_registry_get(SIXEL_OPTION_SCHEMA_QUANTIZE_MODEL),
        SIXEL_OPTION_SCOPE_ENCODER,
        resolution,
        diagnostic,
        diagnostic_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (resolution->item_count != 1u || resolution->has_trailing_bang) {
        sixel_helper_set_additional_message(
            "-Q expects exactly one MODEL[:KEY=VALUE] item.");
        sixel_option_free_argument_list_resolution(resolution);
        return SIXEL_BAD_ARGUMENT;
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_parse_diffusion_argument(
    char const *value,
    sixel_option_argument_resolution_t *resolution,
    char *diagnostic,
    size_t diagnostic_size)
{
    SIXELSTATUS status;

    status = SIXEL_OK;
    if (resolution == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_option_parse_argument_with_suboptions(
        value,
        sixel_option_registry_get(SIXEL_OPTION_SCHEMA_DIFFUSION),
        SIXEL_OPTION_SCOPE_ENCODER,
        resolution,
        diagnostic,
        diagnostic_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_apply_bound_suboptions(
    sixel_encoder_t *encoder,
    sixel_option_argument_schema_t const *schema,
    sixel_option_argument_resolution_t const *resolution)
{
    if (encoder == NULL || schema == NULL || resolution == NULL ||
        resolution->base_def == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    sixel_option_apply_suboption_environment(
        schema,
        resolution->base_def,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    if (!sixel_option_apply_suboption_assignments(
            resolution,
            encoder,
            SIXEL_SUBOPTION_TARGET_ENCODER)) {
        sixel_helper_set_additional_message(
            "suboption registry contains an invalid encoder binding.");
        return SIXEL_BAD_ARGUMENT;
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_apply_diffusion_resolution(
    sixel_encoder_t *encoder,
    sixel_option_argument_resolution_t const *resolution)
{
    sixel_option_argument_schema_t const *schema;

    schema = sixel_option_registry_get(SIXEL_OPTION_SCHEMA_DIFFUSION);
    if (encoder == NULL || resolution == NULL ||
        resolution->base_def == NULL || schema == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    /*
     * Reset every option-owned field before applying environment and CLI
     * values.  Individual suboption names never enter this application path.
     */
    encoder->method_for_diffuse = resolution->resolved_base_value;
    encoder->method_for_scan = SIXEL_SCAN_AUTO;
    encoder->diffusion_deadzone = 5.0;
    encoder->diffusion_perturb = 0.0f;
    encoder->diffusion_perturb_seed = 0;
    encoder->dither_parallel_band_overwrap = 0u;
    encoder->dither_parallel_band_width = 0u;
    encoder->a_dither_strength = 0.150f;
    encoder->x_dither_strength = 0.100f;
    encoder->bluenoise_strength = 0.055f;
    encoder->bluenoise_gradient_factor = 0.0f;
    encoder->lso2_gain = SIXEL_LSO2_GAIN_STANDARD;
    encoder->lso2_gain_override = 0;
    encoder->bluenoise_phase_x = 0;
    encoder->bluenoise_phase_y = 0;
    encoder->bluenoise_seed = 0;
    encoder->bluenoise_channel_rgb = 0;
    encoder->bluenoise_size = 64;
    sixel_option_reset_suboption_overrides(
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);

    return sixel_encoder_apply_bound_suboptions(
        encoder,
        schema,
        resolution);
}

static SIXELSTATUS
sixel_encoder_apply_quantize_resolution(
    sixel_encoder_t *encoder,
    sixel_option_argument_resolution_t const *resolution)
{
    SIXELSTATUS status;
    sixel_option_argument_schema_t const *schema;

    status = SIXEL_OK;
    schema = sixel_option_registry_get(SIXEL_OPTION_SCHEMA_QUANTIZE_MODEL);
    if (encoder == NULL || resolution == NULL || schema == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    encoder->quantize_model = resolution->resolved_base_value;
    encoder->quantize_model_heckbert_profile =
        SIXEL_HECKBERT_PROFILE_COMPAT;
    sixel_option_reset_suboption_overrides(
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    status = sixel_encoder_apply_bound_suboptions(
        encoder,
        schema,
        resolution);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    sixel_encoder_apply_heckbert_profile_defaults(encoder);
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_set_geometry_icc(sixel_encoder_t *encoder, int option,
                               char const *path)
{
    static double const neutral[3] = {0.5, 0.5, 0.5};
    sixel_color_def_t *profile;
    double encoded[3];
    SIXELSTATUS status;

    status = sixel_color_read_icc(path, &profile);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    /* Independent device curves require an invertible colorant matrix and
     * a separable relative transform in both directions. */
    if (!sixel_cdef_transfer(profile, neutral, encoded, 1)) {
        sixel_cdef_free(profile);
        sixel_helper_set_additional_message(
            option == SIXEL_OPTFLAG_WORKING_COLORSPACE
                ? "-W icc requires a matrix/TRC RGB profile."
                : "-X icc requires a matrix/TRC RGB profile.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (option == SIXEL_OPTFLAG_WORKING_COLORSPACE) {
        encoder->working_linear = sixel_color_def_new_named("srgb-linear");
        if (!encoder->working_linear) {
            sixel_cdef_free(profile);
            return SIXEL_BAD_ALLOCATION;
        }
        encoder->working_icc = profile;
        encoder->working_override = sixel_color_geometry(
            SIXEL_COLORSPACE_SRGB_LINEAR);
        encoder->working = encoder->working_override;
        sixel_encoder_update_precision(encoder);
        return SIXEL_OK;
    }
    encoder->clustering_icc = profile;
    /* Stage clustering through linear sRGB FP32. The ICC profile affects
     * construction coordinates without modifying the application frame. */
    encoder->clustering_override =
        sixel_color_geometry(SIXEL_COLORSPACE_SRGB_LINEAR);
    /* Cached animation palettes have already finished construction.
     * Generated palettes use the new option on their next build. */
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_set_output_color(sixel_encoder_t *encoder, char const *value)
{
    sixel_color_file_options_t suboptions;
    sixel_color_def_t *candidate;
    sixel_color_def_t *named;
    sixel_gamut_t *mapper;
    int base;
    int gamut;
    int bpc;
    double black;
    SIXELSTATUS status;

    candidate = NULL;
    mapper = NULL;
    black = 0.0;
    memset(&suboptions, 0, sizeof(suboptions));
    status = sixel_color_option_parse(value, 0, &base, &candidate,
                                      &suboptions);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    gamut = suboptions.gamut;
    bpc = suboptions.bpc;
    if (bpc && !sixel_cdef_black_y(candidate, &black)) {
        sixel_helper_set_additional_message(
            "ICC output bpc=1 requires a usable relative output black.");
        sixel_cdef_free(candidate);
        return SIXEL_BAD_ARGUMENT;
    }
    if (gamut == SIXEL_GAMUT_LOCAL_MINDE ||
            gamut == SIXEL_GAMUT_EDGE_SEEKER ||
            gamut == SIXEL_GAMUT_RAY_TRACE) {
        named = base < 0 && candidate == NULL
            ? sixel_cdef_name(sixel_cdef_named_name(-base)) : NULL;
        if (base < 0 && candidate == NULL && named == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
        status = sixel_gamut_new(&mapper,
            candidate != NULL ? candidate : named, base, gamut,
            encoder->allocator);
        sixel_cdef_free(named);
        if (SIXEL_FAILED(status)) {
            sixel_cdef_free(candidate);
            return status;
        }
    }
    /* Named/legacy caches already compare their definition/transfer keys,
     * and repeated options must preserve seeded history and lookup owners.
     * Custom ICCs share one key; gamut policy changes also alter samples.
     * Both require a reset after validating the replacement. */
    if (candidate != NULL || encoder->output_icc != NULL ||
            gamut != encoder->output_gamut ||
            suboptions.diffusion != encoder->output_gamut_diffusion ||
            suboptions.samples != encoder->output_gamut_samples ||
            suboptions.aim_method != encoder->output_gamut_aim_method) {
        sixel_encoder_clear_dither_cache(encoder);
        (void)sixel_encoder_invalidate_6delta_plane_owned(encoder);
    }
    /* A staged option borrows the old endpoint until the commit. */
    if (!encoder->option_staging) {
        sixel_cdef_free(encoder->output_icc);
        sixel_gamut_free(encoder->gamut_mapper);
    }
    encoder->output_icc = candidate;
    encoder->gamut_mapper = mapper;
    encoder->output_gamut = gamut;
    encoder->output_gamut_diffusion = suboptions.diffusion;
    encoder->output_gamut_samples = suboptions.samples;
    encoder->output_gamut_aim_method = suboptions.aim_method;
    encoder->output_bpc = bpc;
    encoder->output_bpc_black = black;
    encoder->output_color_definition = base < 0
        ? -base : SIXEL_PALETTE_OUTPUT_LEGACY;
    encoder->output_colorspace = base < 0 ? SIXEL_COLORSPACE_SRGB : base;
    sixel_encoder_update_precision(encoder);
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_apply_registered_policy_argument(
    sixel_encoder_t *encoder,
    sixel_option_schema_id_t option_id,
    char const *value,
    int *policy,
    int *override,
    char *diagnostic,
    size_t diagnostic_size)
{
    SIXELSTATUS status;
    sixel_option_argument_schema_t const *schema;
    sixel_option_argument_resolution_t resolution;

    status = SIXEL_OK;
    schema = sixel_option_registry_get(option_id);
    memset(&resolution, 0, sizeof(resolution));
    if (encoder == NULL || schema == NULL || policy == NULL ||
        override == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_option_parse_argument_with_suboptions(
        value,
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        &resolution,
        diagnostic,
        diagnostic_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (option_id == SIXEL_OPTION_SCHEMA_CLAMP_POLICY) {
        encoder->clamp_threshold = SIXEL_DITHER_CLAMP_THRESHOLD;
    }
    sixel_option_reset_suboption_overrides(
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    sixel_option_apply_suboption_environment(
        schema,
        schema->values,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    *policy = resolution.resolved_base_value;
    *override = 1;
    status = sixel_encoder_apply_bound_suboptions(
        encoder,
        schema,
        &resolution);
    sixel_option_free_argument_resolution(&resolution);
    return status;
}

static SIXELSTATUS
sixel_encoder_apply_lut_policy_argument(
    sixel_encoder_t *encoder,
    char const *value,
    char *diagnostic,
    size_t diagnostic_size)
{
    SIXELSTATUS status;
    sixel_option_argument_schema_t const *schema;
    sixel_option_argument_resolution_t resolution;

    status = SIXEL_OK;
    schema = sixel_option_registry_get(SIXEL_OPTION_SCHEMA_LUT_POLICY);
    resolution.resolved_base_value = 0;
    resolution.base_def = NULL;
    resolution.assignments = NULL;
    resolution.assignment_count = 0u;
    if (encoder == NULL || schema == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_option_parse_argument_with_suboptions(
        value,
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        &resolution,
        diagnostic,
        diagnostic_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    encoder->lut_policy = resolution.resolved_base_value;
    encoder->lut_policy_override = 1;
    encoder->lut_policy_shared_instance = 0;
    encoder->lut_policy_packing = SIXEL_LOOKUP_PACK_LINEAR;
    encoder->lut_policy_fhedt_resolution = 64;
    encoder->lut_policy_fhedt_refine = 1;
    memset(encoder->lut_policy_fhedt_weights, 0,
           sizeof(encoder->lut_policy_fhedt_weights));
    encoder->lut_policy_fhedt_shared = 1;
    encoder->lut_policy_fhedt_use_dist2 = 0;
    encoder->lut_policy_fhedt_use_cache = 0;
    encoder->lut_policy_fhedt_tile_xy = 0u;
    encoder->lut_policy_fhedt_tile_depth = 0u;
    encoder->lut_policy_fhedt_first_touch = 0;
    sixel_option_reset_suboption_overrides(
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    status = sixel_encoder_apply_bound_suboptions(
        encoder,
        schema,
        &resolution);
    sixel_option_free_argument_resolution(&resolution);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (encoder->dither_cache != NULL) {
        sixel_encoder_copy_lookup_options(
            encoder,
            (sixel_dither_t *)encoder->dither_cache);
    }

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_apply_gpu_policy_argument(sixel_encoder_t *encoder,
                                        char const *value,
                                        char *diagnostic,
                                        size_t diagnostic_size)
{
    SIXELSTATUS status;
    sixel_option_argument_schema_t const *schema;
    sixel_option_argument_resolution_t resolution;

    status = SIXEL_OK;
    schema = sixel_option_registry_get(SIXEL_OPTION_SCHEMA_GPU_POLICY);
    memset(&resolution, 0, sizeof(resolution));
    if (encoder == NULL || schema == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_option_parse_argument_with_suboptions(
        value,
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        &resolution,
        diagnostic,
        diagnostic_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    encoder->gpu_policy = resolution.resolved_base_value;
    encoder->gpu_palette_threshold =
        (size_t)SIXEL_GPU_PALETTE_AUTO_THRESHOLD_DEFAULT;
    encoder->gpu_body_threshold =
        (size_t)SIXEL_GPU_BODY_AUTO_THRESHOLD_DEFAULT;
    sixel_option_reset_suboption_overrides(
        schema,
        SIXEL_OPTION_SCOPE_ENCODER,
        encoder,
        SIXEL_SUBOPTION_TARGET_ENCODER);
    status = sixel_encoder_apply_bound_suboptions(
        encoder,
        schema,
        &resolution);
    sixel_option_free_argument_resolution(&resolution);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    if (encoder->dither_cache != NULL) {
        ((sixel_dither_t *)encoder->dither_cache)->gpu_policy =
            encoder->gpu_policy;
        ((sixel_dither_t *)encoder->dither_cache)
            ->gpu_palette_threshold = encoder->gpu_palette_threshold;
    }

    return SIXEL_OK;
}

typedef struct sixel_encoder_setopt_context {
    sixel_option_argument_list_resolution_t q_list_resolution;
} sixel_encoder_setopt_context_t;

static void
sixel_encoder_setopt_context_init(sixel_encoder_setopt_context_t *context)
{
    if (context == NULL) {
        return;
    }

    sixel_option_init_argument_list_resolution(&context->q_list_resolution);
}

static void
sixel_encoder_setopt_context_dispose(
    sixel_encoder_setopt_context_t *context)
{
    if (context == NULL) {
        return;
    }

    sixel_option_free_argument_list_resolution(&context->q_list_resolution);
}

static SIXELSTATUS
sixel_encoder_parse_choice_argument(
    char const *value,
    sixel_option_choice_t const *choices,
    size_t choice_count,
    char const *invalid_message,
    int *match_value_out)
{
    sixel_option_choice_result_t match_result;
    int match_value;
    char match_detail[128];
    char match_message[256];

    match_result = SIXEL_OPTION_CHOICE_NONE;
    match_value = 0;
    if (choices == NULL || choice_count == 0u ||
        invalid_message == NULL || match_value_out == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    match_result = sixel_option_match_choice(value,
                                             choices,
                                             choice_count,
                                             &match_value,
                                             match_detail,
                                             sizeof(match_detail));
    if (match_result == SIXEL_OPTION_CHOICE_MATCH) {
        *match_value_out = match_value;
        return SIXEL_OK;
    }

    if (match_result == SIXEL_OPTION_CHOICE_AMBIGUOUS) {
        sixel_option_report_ambiguous_prefix(value,
                                             match_detail,
                                             match_message,
                                             sizeof(match_message));
    } else {
        sixel_option_report_invalid_choice(invalid_message,
                                           match_detail,
                                           match_message,
                                           sizeof(match_message));
    }

    return SIXEL_BAD_ARGUMENT;
}


/* Both selectors resolve the same named geometries. AUTO is represented
 * by an absent override, outside the geometry table. */
static SIXELSTATUS
sixel_encoder_parse_geometry(char const *value, int arg,
                             sixel_color_geometry_t const **out)
{
    sixel_option_choice_t choices[SIXEL_COLORSPACE_DIN99D + 2];
    sixel_color_geometry_t const *geometry;
    char const *label;
    char lowered[16];
    char message[96];
    size_t len;
    size_t i;
    size_t count;
    int space;
    SIXELSTATUS status;

    label = arg == SIXEL_OPTFLAG_CLUSTERING_COLORSPACE
        ? "clustering" : "working";
    if (value == NULL) {
        (void)snprintf(message, sizeof(message),
            "%s-colorspace requires an argument.", label);
        sixel_helper_set_additional_message(message);
        return SIXEL_BAD_ARGUMENT;
    }
    len = strlen(value);
    if (len >= sizeof(lowered)) {
        (void)snprintf(message, sizeof(message),
            "specified %s colorspace name is too long.", label);
        sixel_helper_set_additional_message(message);
        return SIXEL_BAD_ARGUMENT;
    }
    for (i = 0; i < len; ++i) {
        lowered[i] = (char)tolower((unsigned char)value[i]);
    }
    lowered[len] = '\0';

    choices[0].name = "auto";
    choices[0].value = -1;
    count = 1;
    for (space = 0; space <= SIXEL_COLORSPACE_DIN99D; ++space) {
        geometry = sixel_color_geometry(space);
        if (geometry != NULL) {
            choices[count].name = geometry->name;
            choices[count++].value = space;
        }
    }
    (void)snprintf(message, sizeof(message),
        "unsupported %s colorspace specified.", label);
    status = sixel_encoder_parse_choice_argument(lowered, choices, count,
                                                 message, &space);
    if (SIXEL_SUCCEEDED(status)) {
        *out = sixel_color_geometry(space);
    }
    return status;
}

static SIXELSTATUS
sixel_encoder_parse_transparent_offset(char const *value,
                                       int *left_out,
                                       int *top_out)
{
    char *endptr;
    char const *top_text;
    long parsed_left;
    long parsed_top;

    endptr = NULL;
    top_text = NULL;
    parsed_left = 0L;
    parsed_top = 0L;

    if (value == NULL || value[0] == '\0' ||
        left_out == NULL || top_out == NULL) {
        sixel_helper_set_additional_message(
            "transparent-offset requires LEFT,TOP.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (value[0] == '-') {
        sixel_helper_set_additional_message(
            "transparent-offset must be non-negative.");
        return SIXEL_BAD_ARGUMENT;
    }

    errno = 0;
    parsed_left = strtol(value, &endptr, 10);
    if (errno == ERANGE || endptr == value ||
        endptr == NULL || *endptr != ',') {
        sixel_helper_set_additional_message(
            "transparent-offset requires LEFT,TOP.");
        return SIXEL_BAD_ARGUMENT;
    }

    top_text = endptr + 1;
    if (top_text[0] == '\0' || top_text[0] == '-') {
        sixel_helper_set_additional_message(
            "transparent-offset must be non-negative.");
        return SIXEL_BAD_ARGUMENT;
    }

    errno = 0;
    parsed_top = strtol(top_text, &endptr, 10);
    if (errno == ERANGE || endptr == top_text ||
        endptr == NULL || *endptr != '\0') {
        sixel_helper_set_additional_message(
            "transparent-offset requires LEFT,TOP.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (parsed_left < 0L || parsed_top < 0L ||
        parsed_left > INT_MAX || parsed_top > INT_MAX) {
        sixel_helper_set_additional_message(
            "transparent-offset is out of range.");
        return SIXEL_BAD_ARGUMENT;
    }

    *left_out = (int)parsed_left;
    *top_out = (int)parsed_top;
    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_apply_transparent_offset_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    SIXELSTATUS status;
    int left;
    int top;

    status = sixel_encoder_parse_transparent_offset(value, &left, &top);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    encoder->transparent_offset_left = left;
    encoder->transparent_offset_top = top;
    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_apply_colors_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    SIXELSTATUS status;
    char *endptr;
    long parsed_reqcolors;
    int forced_palette;
    sixel_suboption_value_t parsed;

    status = SIXEL_OK;
    endptr = NULL;
    parsed_reqcolors = 0L;
    forced_palette = 0;
    memset(&parsed, 0, sizeof(parsed));
    errno = 0;
    if (*value == '!' && value[1] == '\0') {
        /*
         * Force the default palette size even when the median cut
         * finished early.
         *
         *   requested colors
         *          |
         *          v
         *        [ 256 ]  <--- "-p!" triggers this shortcut
         */
        parsed_reqcolors = SIXEL_PALETTE_MAX;
        forced_palette = 1;
    } else if (strchr(value, '!') == NULL) {
        status = sixel_option_parse_scalar_argument(
            SIXEL_OPTION_SCHEMA_COLORS,
            SIXEL_OPTION_SCOPE_ENCODER,
            value,
            &parsed,
            NULL,
            0u);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        parsed_reqcolors = (long)parsed.uint_value;
    } else {
        if (value[0] == '-') {
            /*
             * Reject negative palettes explicitly instead of relying on
             * platform-specific strtol() details.
             */
            sixel_helper_set_additional_message(
                "-p/--colors parameter must be 1 or more.");
            return SIXEL_BAD_ARGUMENT;
        }
        parsed_reqcolors = strtol(value, &endptr, 10);
        if (endptr != NULL && *endptr == '!') {
            forced_palette = 1;
            ++endptr;
        }
        if (errno == ERANGE || endptr == value) {
            sixel_helper_set_additional_message(
                "cannot parse -p/--colors option.");
            return SIXEL_BAD_ARGUMENT;
        }
        if (endptr != NULL && *endptr != '\0') {
            sixel_helper_set_additional_message(
                "cannot parse -p/--colors option.");
            return SIXEL_BAD_ARGUMENT;
        }
    }

    if (parsed_reqcolors < 1) {
        sixel_helper_set_additional_message(
            "-p/--colors parameter must be 1 or more.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (parsed_reqcolors > SIXEL_PALETTE_MAX) {
        sixel_helper_set_additional_message(
            "-p/--colors parameter must be less then or equal to 256.");
        return SIXEL_BAD_ARGUMENT;
    }

    encoder->reqcolors = (int)parsed_reqcolors;
    encoder->force_palette = forced_palette;
    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_apply_crop_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    int geometry_ok;

    geometry_ok = sixel_encoder_parse_crop_geometry(value,
                                                    &encoder->clipwidth,
                                                    &encoder->clipheight,
                                                    &encoder->clipx,
                                                    &encoder->clipy);
    if (geometry_ok == 0) {
        return SIXEL_BAD_ARGUMENT;
    }
    encoder->clipfirst = 0;
    return SIXEL_OK;
}


static size_t
sixel_encoder_bounded_strlen(
    char const *text,
    size_t limit)
{
    size_t length;

    /* Some strict C environments expose strnlen() without declaring it. */
    length = 0;
    while (length < limit && text[length] != '\0') {
        ++length;
    }
    return length;
}


static void
sixel_encoder_set_cell_probe_error(
    char const *base_message,
    char const *prefix_message)
{
    size_t prefix_length;
    size_t detail_length;
    char message[256];
    char const *detail;

    detail = sixel_helper_get_additional_message();
    if (detail == NULL || detail[0] == '\0') {
        sixel_helper_set_additional_message(base_message);
        return;
    }

    /* Reserve the terminator before measuring either copy. */
    prefix_length = sixel_encoder_bounded_strlen(prefix_message,
                                                sizeof(message) - 1u);
    detail_length = sixel_encoder_bounded_strlen(
        detail, sizeof(message) - 1u - prefix_length);
    memcpy(message, prefix_message, prefix_length);
    memcpy(message + prefix_length, detail, detail_length);
    message[prefix_length + detail_length] = '\0';
    sixel_helper_set_additional_message(message);
}


static SIXELSTATUS
sixel_encoder_apply_dimension_option(
    sixel_encoder_t *encoder,
    char const *value,
    int *pixel_target,
    int *percent_target,
    int clip_value,
    int cell_scale,
    char const *parse_error,
    char const *percent_error,
    char const *cells_error,
    char const *pixel_error,
    char const *cell_probe_error,
    char const *cell_probe_prefix)
{
    SIXELSTATUS status;
    int number;
    long parsed_value;
    char const *suffix;

    status = SIXEL_OK;
    number = 0;
    parsed_value = 0L;
    suffix = NULL;
    if (strcmp(value, "auto") == 0) {
        *pixel_target = (-1);
        *percent_target = (-1);
        return SIXEL_OK;
    }

    if (!sixel_encoder_parse_dimension_value(value, &parsed_value, &suffix)) {
        sixel_helper_set_additional_message(parse_error);
        return SIXEL_BAD_ARGUMENT;
    }
    if (parsed_value > (long)INT_MAX) {
        sixel_helper_set_additional_message(parse_error);
        return SIXEL_BAD_ARGUMENT;
    }

    number = (int)parsed_value;
    if (suffix[0] == '%' && suffix[1] == '\0') {
        if (number <= 0) {
            sixel_helper_set_additional_message(percent_error);
            return SIXEL_BAD_ARGUMENT;
        }
        *pixel_target = (-1);
        *percent_target = number;
    } else if (suffix[0] == 'c' && suffix[1] == '\0') {
        status = sixel_encoder_ensure_cell_size(encoder);
        if (SIXEL_FAILED(status)) {
            sixel_encoder_set_cell_probe_error(cell_probe_error,
                                               cell_probe_prefix);
            return status;
        }
        if (number <= 0) {
            sixel_helper_set_additional_message(cells_error);
            return SIXEL_BAD_ARGUMENT;
        }
        *pixel_target = number * cell_scale;
        *percent_target = (-1);
    } else if (suffix[0] == '\0'
               || (suffix[0] == 'p'
                   && suffix[1] == 'x'
                   && suffix[2] == '\0')) {
        if (number <= 0) {
            sixel_helper_set_additional_message(pixel_error);
            return SIXEL_BAD_ARGUMENT;
        }
        *pixel_target = number;
        *percent_target = (-1);
    } else {
        sixel_helper_set_additional_message(parse_error);
        return SIXEL_BAD_ARGUMENT;
    }

    if (clip_value != 0) {
        encoder->clipfirst = 1;
    }
    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_apply_width_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    return sixel_encoder_apply_dimension_option(
        encoder,
        value,
        &encoder->pixelwidth,
        &encoder->percentwidth,
        encoder->clipwidth,
        encoder->cell_width,
        "cannot parse -w/--width option.",
        "-w/--width percent must be 1 or more.",
        "-w/--width cells must be 1 or more.",
        "-w/--width must be 1 or more.",
        "cannot determine terminal cell size for -w/--width option.",
        "cannot determine terminal cell size for -w/--width option: ");
}


static SIXELSTATUS
sixel_encoder_apply_height_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    return sixel_encoder_apply_dimension_option(
        encoder,
        value,
        &encoder->pixelheight,
        &encoder->percentheight,
        encoder->clipheight,
        encoder->cell_height,
        "cannot parse -h/--height option.",
        "-h/--height percent must be 1 or more.",
        "-h/--height cells must be 1 or more.",
        "-h/--height must be 1 or more.",
        "cannot determine terminal cell size for -h/--height option.",
        "cannot determine terminal cell size for -h/--height option: ");
}


static SIXELSTATUS
sixel_encoder_apply_start_frame_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    SIXELSTATUS status;
    sixel_suboption_value_t parsed;

    memset(&parsed, 0, sizeof(parsed));
    status = sixel_option_parse_scalar_argument(
        SIXEL_OPTION_SCHEMA_START_FRAME,
        SIXEL_OPTION_SCOPE_ENCODER,
        value,
        &parsed,
        NULL,
        0u);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    encoder->loader_start_frame_no = parsed.int_value;
    encoder->loader_start_frame_no_set = 1;
    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_apply_macro_number_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    char *endptr;
    long parsed_value;

    endptr = NULL;
    parsed_value = 0L;
    errno = 0;
    parsed_value = strtol(value, &endptr, 10);
    if (endptr == value || *endptr != '\0' || errno == ERANGE ||
        parsed_value < 0L || parsed_value > (long)INT_MAX) {
        return SIXEL_BAD_ARGUMENT;
    }
    /* Validate before replacing the existing ID or suppressing invocation. */
    if (SIXEL_FAILED(sixel_encoder_validate_delta_macro(
            encoder->sixdelta_enabled, encoder->fuse_macro,
            (int)parsed_value))) {
        return SIXEL_BAD_ARGUMENT;
    }
    encoder->macro_number = (int)parsed_value;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_apply_update_policy_option(
    sixel_encoder_t *encoder,
    char const *value,
    char *detail,
    size_t detail_size)
{
    SIXELSTATUS status;
    sixel_option_argument_schema_t const *schema;
    sixel_option_argument_resolution_t resolution;

    memset(&resolution, 0, sizeof(resolution));
    schema = sixel_option_registry_get(SIXEL_OPTION_SCHEMA_UPDATE_POLICY);
    /* Parse the entire argument before changing any retained-plane state. */
    status = sixel_option_parse_argument_with_suboptions(
        value, schema, SIXEL_OPTION_SCOPE_ENCODER, &resolution,
        detail, detail_size);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    status = sixel_encoder_validate_delta_palette(
        resolution.resolved_base_value != SIXEL_UPDATE_POLICY_FULL,
        encoder->color_option);
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_validate_delta_or(
            resolution.resolved_base_value != SIXEL_UPDATE_POLICY_FULL,
            encoder->ormode);
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_validate_delta_drcs(
            resolution.resolved_base_value != SIXEL_UPDATE_POLICY_FULL,
            encoder->fdrcs);
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_validate_delta_macro(
            resolution.resolved_base_value != SIXEL_UPDATE_POLICY_FULL,
            encoder->fuse_macro, encoder->macro_number);
    }
    if (SIXEL_SUCCEEDED(status)) {
        status = sixel_encoder_validate_delta_png(
            resolution.resolved_base_value != SIXEL_UPDATE_POLICY_FULL,
            encoder->output_is_png);
    }
    if (SIXEL_FAILED(status)) {
        sixel_option_free_argument_resolution(&resolution);
        return status;
    }

    /* Each selection starts from defaults, then environment, then suffixes. */
    encoder->progressive_enabled = 0;
    encoder->progressive_override = 0;
    encoder->progressive_stop_threshold = SIXEL_OPTION_DOUBLE_AUTO;
    encoder->progressive_max_passes = 0;
    encoder->progressive_max_seconds = SIXEL_PRESENTATION_DEFAULT_MAX_SECONDS;
    encoder->progressive_stop_override = 0;
    encoder->progressive_passes_override = 0;
    encoder->progressive_seconds_override = 0;
    encoder->sixdelta_threshold = 0u;
    encoder->sixdelta_threshold_override = 0;
    sixel_encoder_residual_defaults(encoder);
    encoder->sixdelta_error_mode = SIXEL_6DELTA_ERROR_DIFFUSE;
    encoder->sixdelta_error_mode_override = 0;
    status = sixel_encoder_apply_bound_suboptions(encoder, schema, &resolution);
    if (SIXEL_SUCCEEDED(status)) {
        encoder->update_policy = resolution.resolved_base_value;
        if (encoder->refresh_spatial != 0u) {
            /* Spatial refresh is a complete frame-based policy. Supply its
             * defaults only for fields absent from the environment and
             * argument. In particular, J0 still explicitly disables it. */
            if (!encoder->refresh_frames_override)
                encoder->refresh_frames = 1u;
            if (!encoder->refresh_floor_override)
                encoder->refresh_floor = 4u;
            if (!encoder->refresh_curve_override)
                encoder->refresh_curve = 1u;
        }
        if (encoder->update_policy == SIXEL_UPDATE_POLICY_PROGRESSIVE) {
            encoder->progressive_enabled = 1;
        }
        encoder->sixdelta_enabled =
            resolution.resolved_base_value != SIXEL_UPDATE_POLICY_FULL;
        if (!encoder->sixdelta_enabled) {
            /* Full output breaks the relationship to the retained plane. */
            sixel_encoder_invalidate_6delta_plane_owned(encoder);
        }
    }
    sixel_option_free_argument_resolution(&resolution);
    return status;
}


static char const *
sixel_encoder_get_palette_option_name(
    int color_option)
{
    switch (color_option) {
    case SIXEL_COLOR_OPTION_MAPFILE:
        return "-m, --mapfile";
    case SIXEL_COLOR_OPTION_MONOCHROME:
        return "-e, --monochrome";
    case SIXEL_COLOR_OPTION_HIGHCOLOR:
        return "-I, --high-color";
    case SIXEL_COLOR_OPTION_BUILTIN:
        return "-b, --builtin-palette";
    default:
        break;
    }

    return NULL;
}


static int
sixel_encoder_color_option_uses_fixed_palette(int color_option)
{
    return color_option == SIXEL_COLOR_OPTION_MAPFILE
        || color_option == SIXEL_COLOR_OPTION_MONOCHROME
        || color_option == SIXEL_COLOR_OPTION_BUILTIN;
}


static SIXELSTATUS
sixel_encoder_report_option_conflict(char const *new_option_name,
                                     char const *current_option_name)
{
    char message[128];

    message[0] = '\0';
    (void)sixel_compat_snprintf(message,
                                sizeof(message),
                                "option %s conflicts with %s.",
                                new_option_name,
                                current_option_name);
    sixel_helper_set_additional_message(message);
    return SIXEL_BAD_ARGUMENT;
}


static SIXELSTATUS
sixel_encoder_check_cover_policy_conflict(sixel_encoder_t const *encoder)
{
    char const *current_option_name;

    current_option_name = NULL;
    if (encoder == NULL
            || !sixel_encoder_color_option_uses_fixed_palette(
                encoder->color_option)) {
        return SIXEL_OK;
    }

    current_option_name = sixel_encoder_get_palette_option_name(
        encoder->color_option);
    return sixel_encoder_report_option_conflict(
        "-a, --cover-policy",
        current_option_name);
}


static SIXELSTATUS
sixel_encoder_check_palette_option_conflict(
    sixel_encoder_t *encoder,
    int new_color_option,
    char const *new_option_name)
{
    char const *current_option_name;

    current_option_name = NULL;
    if (encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT
            && encoder->color_option != new_color_option) {
        /*
         * Fixed palette and high-color options select mutually exclusive
         * encoder output modes. Reject the second selector immediately so
         * option order never silently replaces the first selector.
         */
        current_option_name = sixel_encoder_get_palette_option_name(
            encoder->color_option);
        if (current_option_name != NULL) {
            return sixel_encoder_report_option_conflict(
                new_option_name,
                current_option_name);
        }
    }

    /* Cover repair has no construction stage on supplied fixed palettes. */
    if (sixel_encoder_color_option_uses_fixed_palette(new_color_option)
            && encoder->cover_policy_override != 0) {
        return sixel_encoder_report_option_conflict(
            new_option_name,
            "-a, --cover-policy");
    }

    return SIXEL_OK;
}


static SIXELSTATUS
sixel_encoder_apply_mapfile_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    SIXELSTATUS status;
    char const *mapfile_view;
    char *mapfile_copy;
    char *mapfile_copy_view;
    char *mapfile_normalized;
    char *libc_buffer;
    char const *libc_path;
    size_t mapfile_offset;
    size_t mapfile_length;
    size_t mapfile_full_length;
    size_t libc_buffer_size;
    unsigned int path_flags;
    int path_check;
    char mapfile_message[256];

    status = SIXEL_OK;
    mapfile_view = NULL;
    mapfile_copy = NULL;
    mapfile_copy_view = NULL;
    mapfile_normalized = NULL;
    libc_buffer = NULL;
    libc_path = NULL;
    mapfile_offset = 0u;
    mapfile_length = 0u;
    mapfile_full_length = 0u;
    libc_buffer_size = 0u;
    path_flags = 0u;
    path_check = 0;
    mapfile_message[0] = '\0';
    if (value == NULL || *value == '\0') {
        sixel_helper_set_additional_message(
            "sixel_encoder_setopt: no mapfile specified.");
        return SIXEL_BAD_ARGUMENT;
    }

    mapfile_view = sixel_palette_strip_prefix(value, NULL);
    if (mapfile_view == NULL) {
        mapfile_view = value;
    }
    /*
     * A recognized TYPE: prefix without PATH still names the exact token the
     * user provided.  Reject it here so platform-specific path probes cannot
     * let the late palette import collapse it into a generic empty path.
     */
    if (mapfile_view != value && *mapfile_view == '\0') {
        sixel_compat_snprintf(mapfile_message,
                              sizeof(mapfile_message),
                              "path \"%s\" not found.",
                              value);
        sixel_helper_set_additional_message(mapfile_message);
        return SIXEL_BAD_ARGUMENT;
    }
    mapfile_length = strlen(value);
    mapfile_offset = (size_t)(mapfile_view - value);
    mapfile_copy = arg_strdup(value, encoder->allocator);
    if (mapfile_copy == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_setopt: sixel_allocator_malloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    if (mapfile_offset < mapfile_length) {
        mapfile_copy_view = mapfile_copy + mapfile_offset;
    } else {
        mapfile_copy_view = mapfile_copy;
    }

    /*
     * Normalize only the filesystem payload part. Prefixes such as
     * "rgb:" remain in place so diagnostics still reflect user input.
     */
    libc_buffer_size = sixel_path_to_libc_buffer_size(mapfile_copy_view);
    if (libc_buffer_size > 0u) {
        libc_buffer = (char *)sixel_allocator_malloc(encoder->allocator,
                                                     libc_buffer_size);
        if (libc_buffer == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_setopt: sixel_allocator_malloc() failed "
                "for mapfile path buffer.");
            sixel_allocator_free(encoder->allocator, mapfile_copy);
            return SIXEL_BAD_ALLOCATION;
        }

        libc_path = sixel_path_to_libc(mapfile_copy_view,
                                       libc_buffer,
                                       libc_buffer_size);
        if (libc_path == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_setopt: invalid mapfile path.");
            sixel_allocator_free(encoder->allocator, libc_buffer);
            sixel_allocator_free(encoder->allocator, mapfile_copy);
            return SIXEL_BAD_ARGUMENT;
        }
        if (libc_buffer_size > SIZE_MAX - mapfile_offset) {
            sixel_helper_set_additional_message(
                "sixel_encoder_setopt: mapfile path is too long.");
            sixel_allocator_free(encoder->allocator, libc_buffer);
            sixel_allocator_free(encoder->allocator, mapfile_copy);
            return SIXEL_BAD_ALLOCATION;
        }
        mapfile_full_length = mapfile_offset + libc_buffer_size;
        mapfile_normalized = (char *)sixel_allocator_malloc(
            encoder->allocator, mapfile_full_length);
        if (mapfile_normalized == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_setopt: sixel_allocator_malloc() failed "
                "for mapfile normalization.");
            sixel_allocator_free(encoder->allocator, libc_buffer);
            sixel_allocator_free(encoder->allocator, mapfile_copy);
            return SIXEL_BAD_ALLOCATION;
        }

        memcpy(mapfile_normalized, mapfile_copy, mapfile_offset);
        memcpy(mapfile_normalized + mapfile_offset,
               libc_path,
               libc_buffer_size);
        sixel_allocator_free(encoder->allocator, libc_buffer);
        sixel_allocator_free(encoder->allocator, mapfile_copy);
        mapfile_copy = mapfile_normalized;
        mapfile_normalized = NULL;
        mapfile_copy_view = mapfile_copy + mapfile_offset;
    }

    path_flags = SIXEL_OPTION_PATH_ALLOW_STDIN
        | SIXEL_OPTION_PATH_ALLOW_CLIPBOARD
        | SIXEL_OPTION_PATH_ALLOW_REMOTE
        | SIXEL_OPTION_PATH_ALLOW_EMPTY;
    path_check = sixel_option_validate_filesystem_path(value,
                                                       mapfile_copy_view,
                                                       path_flags);
    if (path_check != 0) {
        sixel_allocator_free(encoder->allocator, mapfile_copy);
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_encoder_check_palette_option_conflict(
        encoder,
        SIXEL_COLOR_OPTION_MAPFILE,
        "-m, --mapfile");
    if (SIXEL_FAILED(status)) {
        sixel_allocator_free(encoder->allocator, mapfile_copy);
        return status;
    }

    if (encoder->mapfile != NULL) {
        sixel_allocator_free(encoder->allocator, encoder->mapfile);
    }
    sixel_encoder_clear_dither_cache(encoder);
    encoder->mapfile = mapfile_copy;
    encoder->color_option = SIXEL_COLOR_OPTION_MAPFILE;
    return status;
}


static SIXELSTATUS
sixel_encoder_apply_mapfile_output_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    char *opt_copy;

    opt_copy = NULL;
    if (value == NULL || *value == '\0') {
        sixel_helper_set_additional_message(
            "sixel_encoder_setopt: mapfile-output path is empty.");
        return SIXEL_BAD_ARGUMENT;
    }

    opt_copy = arg_strdup(value, encoder->allocator);
    if (opt_copy == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_setopt: sixel_allocator_malloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }

    sixel_allocator_free(encoder->allocator, encoder->palette_output);
    encoder->palette_output = opt_copy;
    return SIXEL_OK;
}


/* The CLI owns the argument vector for the lifetime of its encoder. */
SIXEL_INTERNAL_API void
sixel_encoder_defer_sixel_outfile(sixel_encoder_t *encoder,
                                  int input_count, char *const *inputs)
{
    encoder->defer_sixel_outfile = 1;
    encoder->cli_input_count = input_count;
    encoder->cli_inputs = inputs;
}

static SIXELSTATUS
sixel_encoder_check_outfile_inputs(sixel_encoder_t const *encoder,
                                   int fd, char const *path)
{
    int i;
    char const *input;

    /* With no positional arguments, the sole input is standard input. */
    i = 0;
    do {
        input = encoder->cli_input_count == 0 ? NULL : encoder->cli_inputs[i];
        if (sixel_compat_same_file(fd, path, input)) {
            sixel_helper_set_additional_message(
                "Input and output refer to the same file.");
            return SIXEL_BAD_ARGUMENT;
        }
        ++i;
    } while (i < encoder->cli_input_count);
    return SIXEL_OK;
}

static int
sixel_encoder_require_new_outfile(sixel_encoder_t const *encoder)
{
#if HAVE_WASI_API_H
    int i;
# if HAVE_FSTAT
    struct stat input;
# endif

    if (!encoder->defer_sixel_outfile) {
        return 0;
    }
    for (i = 0; i < encoder->cli_input_count; ++i) {
        if (strcmp(encoder->cli_inputs[i], "-") == 0) {
            break;
        }
    }
    if (encoder->cli_input_count != 0 && i == encoder->cli_input_count) {
        return 0;
    }
    /* WASI can expose redirected stdin as an opaque stream, even when
     * fstat succeeds. Only a regular file with an inode can be compared. */
# if HAVE_FSTAT
    if (fstat(STDIN_FILENO, &input) == 0 && S_ISREG(input.st_mode) &&
            input.st_ino != 0) {
        return 0;
    }
# endif
    return 1;
#else
    (void)encoder;
    return 0;
#endif
}

static SIXELSTATUS
sixel_encoder_reject_unverified_outfile(void)
{
    sixel_helper_set_additional_message(
        "Cannot overwrite an existing output file when standard input "
        "cannot be identified.");
    return SIXEL_BAD_ARGUMENT;
}

static SIXELSTATUS
sixel_encoder_open_sixel_outfile(sixel_encoder_t *encoder)
{
    SIXELSTATUS status;
    char const *path;
    int flags;
    int fd;
    int require_new;
#if HAVE_WASI_API_H && HAVE_FSTAT
    struct stat output;
#endif

    path = encoder->sixel_output_path;
    require_new = sixel_encoder_require_new_outfile(encoder);
    flags = O_RDWR | O_CREAT;
#if defined(LIBSIXEL_OPENVMS) && SIXEL_HAVE_FD_TRUNCATE
    if (encoder->defer_sixel_outfile) {
        /* RMS can deny the writer open while redirected stdin holds the
         * file. Check its identity before acquiring the writer lock too. */
        status = sixel_encoder_check_outfile_inputs(encoder, -1, path);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    }
#endif
    if (require_new) {
        flags |= O_EXCL;
    } else if (!encoder->defer_sixel_outfile || !SIXEL_HAVE_FD_TRUNCATE) {
        if (encoder->defer_sixel_outfile) {
            status = sixel_encoder_check_outfile_inputs(encoder, -1, path);
            if (SIXEL_FAILED(status)) {
                return status;
            }
        }
        flags |= O_TRUNC;
    }
#if defined(O_BINARY)
    flags |= O_BINARY;
#endif
    fd = sixel_compat_open(path, flags, S_IRUSR | S_IWUSR);
#if HAVE_WASI_API_H && HAVE_FSTAT
    if (fd < 0 && require_new && errno == EEXIST &&
            strcmp(path, "/dev/null") == 0) {
        /* Open the discard device without creation or truncation. Check the
         * descriptor itself in case a guest maps a file at this path. */
        fd = sixel_compat_open(path, O_WRONLY | O_NONBLOCK);
        if (fd >= 0 && (fstat(fd, &output) != 0 ||
                        !S_ISCHR(output.st_mode))) {
            (void)sixel_compat_close(fd);
            fd = -1;
        }
        if (fd < 0) {
            errno = EEXIST;
        }
    }
#endif
    if (fd < 0) {
        if (require_new && errno == EEXIST) {
            return sixel_encoder_reject_unverified_outfile();
        }
        sixel_helper_set_additional_message(
            "sixel_encoder_setopt: failed to open output path.");
        return SIXEL_LIBC_ERROR | (errno & 0xff);
    }

    if (!require_new && encoder->defer_sixel_outfile &&
            SIXEL_HAVE_FD_TRUNCATE) {
        /* Validate the descriptor that will be truncated, even if the
         * output pathname was redirected between opening and writing. */
        status = sixel_encoder_check_outfile_inputs(encoder, fd, path);
        if (SIXEL_SUCCEEDED(status) && sixel_compat_truncate_output(fd) < 0) {
            status = SIXEL_LIBC_ERROR | (errno & 0xff);
            sixel_helper_set_additional_message(
                "Failed to truncate the output file.");
        }
        if (SIXEL_FAILED(status)) {
            (void)sixel_compat_close(fd);
            return status;
        }
    }
    encoder->outfd = fd;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_apply_outfile_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    SIXELSTATUS status;
    sixel_clipboard_spec_t clipboard_spec;
    SIXELSTATUS clip_status;
    char *spool_path;
    int spool_fd;
    int png_argument_has_prefix;
    size_t png_path_length;
    size_t libc_buffer_size;
    char *libc_buffer;
    char const *png_path_view;
    char const *libc_path;

    status = SIXEL_OK;
    clip_status = SIXEL_OK;
    spool_path = NULL;
    spool_fd = (-1);
    png_argument_has_prefix = 0;
    png_path_length = 0u;
    libc_buffer_size = 0u;
    libc_buffer = NULL;
    png_path_view = NULL;
    libc_path = NULL;
    clipboard_spec.is_clipboard = 0;
    clipboard_spec.format[0] = '\0';
    if (value == NULL || *value == '\0') {
        sixel_helper_set_additional_message(
            "no file name specified.");
        return SIXEL_BAD_ARGUMENT;
    }

    if (is_png_target(value)) {
        /* Reject before replacing output paths or descriptor ownership. */
        status = sixel_encoder_validate_delta_png(encoder->sixdelta_enabled,
            1);
        if (SIXEL_FAILED(status)) {
            return status;
        }
        encoder->output_is_png = 1;
        png_argument_has_prefix = (strncmp(value, "png:", 4) == 0);
        png_path_view = png_target_payload_view(value);
        if (png_argument_has_prefix
            && (png_path_view == NULL || png_path_view[0] == '\0')) {
            sixel_helper_set_additional_message(
                "sixel_encoder_setopt: missing target after the \"png:\" "
                "prefix. use png:- or png:<path> with a non-empty payload."
            );
            return SIXEL_BAD_ARGUMENT;
        }
        encoder->output_png_to_stdout =
            (png_path_view != NULL) && (strcmp(png_path_view, "-") == 0);
        sixel_allocator_free(encoder->allocator, encoder->png_output_path);
        encoder->png_output_path = NULL;
        sixel_allocator_free(encoder->allocator, encoder->sixel_output_path);
        encoder->sixel_output_path = NULL;
        if (!encoder->output_png_to_stdout) {
            /*
             * Store only the payload path so downstream writers never have to
             * parse the "png:" pseudo-scheme.
             */
            png_path_view = value;
            if (strncmp(value, "png:", 4) == 0) {
                png_path_view = value + 4;
            }
            if (png_path_view[0] == '\0') {
                sixel_helper_set_additional_message(
                    "sixel_encoder_setopt: PNG output path is empty.");
                return SIXEL_BAD_ARGUMENT;
            }
            png_path_length = strlen(png_path_view);
            encoder->png_output_path = (char *)sixel_allocator_malloc(
                encoder->allocator, png_path_length + 1u);
            if (encoder->png_output_path == NULL) {
                sixel_helper_set_additional_message(
                    "sixel_encoder_setopt: sixel_allocator_malloc() "
                    "failed for PNG output path.");
                return SIXEL_BAD_ALLOCATION;
            }
            (void)sixel_compat_strcpy(encoder->png_output_path,
                                      png_path_length + 1u,
                                      png_path_view);
            libc_buffer_size = sixel_path_to_libc_buffer_size(
                encoder->png_output_path);
            if (libc_buffer_size > 0u) {
                libc_buffer = (char *)sixel_allocator_malloc(
                    encoder->allocator, libc_buffer_size);
                if (libc_buffer == NULL) {
                    sixel_helper_set_additional_message(
                        "sixel_encoder_setopt: sixel_allocator_malloc() "
                        "failed for PNG path buffer.");
                    return SIXEL_BAD_ALLOCATION;
                }
                libc_path = sixel_path_to_libc(encoder->png_output_path,
                                               libc_buffer,
                                               libc_buffer_size);
                if (libc_path == NULL) {
                    sixel_helper_set_additional_message(
                        "sixel_encoder_setopt: invalid PNG output path.");
                    sixel_allocator_free(encoder->allocator, libc_buffer);
                    return SIXEL_BAD_ARGUMENT;
                }
                if (libc_path == libc_buffer) {
                    sixel_allocator_free(encoder->allocator,
                                         encoder->png_output_path);
                    encoder->png_output_path = libc_buffer;
                    libc_buffer = NULL;
                }
                if (libc_buffer != NULL) {
                    sixel_allocator_free(encoder->allocator, libc_buffer);
                    libc_buffer = NULL;
                }
            }
        }
    } else {
        encoder->output_is_png = 0;
        encoder->output_png_to_stdout = 0;
        sixel_allocator_free(encoder->allocator, encoder->png_output_path);
        encoder->png_output_path = NULL;
        sixel_allocator_free(encoder->allocator, encoder->sixel_output_path);
        encoder->sixel_output_path = NULL;
        if (encoder->clipboard_output_path != NULL) {
            (void)sixel_compat_unlink(encoder->clipboard_output_path);
            sixel_allocator_free(encoder->allocator,
                                 encoder->clipboard_output_path);
            encoder->clipboard_output_path = NULL;
        }
        encoder->clipboard_output_active = 0;
        encoder->clipboard_output_format[0] = '\0';

        if (sixel_clipboard_parse_spec(value, &clipboard_spec)
            && clipboard_spec.is_clipboard) {
            clip_status = clipboard_create_spool(encoder->allocator,
                                                 "clipboard-out",
                                                 &spool_path,
                                                 &spool_fd);
            if (SIXEL_FAILED(clip_status)) {
                return clip_status;
            }
            clipboard_select_format(encoder->clipboard_output_format,
                                    sizeof(encoder->clipboard_output_format),
                                    clipboard_spec.format,
                                    "sixel");
            if (encoder->outfd
                && encoder->outfd != STDOUT_FILENO
                && encoder->outfd != STDERR_FILENO) {
                (void)sixel_compat_close(encoder->outfd);
            }
            encoder->outfd = spool_fd;
            spool_fd = (-1);
            encoder->sixel_output_path = spool_path;
            encoder->clipboard_output_path = spool_path;
            spool_path = NULL;
            encoder->clipboard_output_active = 1;
            return SIXEL_OK;
        }

        if (spool_fd >= 0) {
            (void)sixel_compat_close(spool_fd);
            spool_fd = (-1);
        }
        if (spool_path != NULL) {
            sixel_allocator_free(encoder->allocator, spool_path);
            spool_path = NULL;
        }

        if (strcmp(value, "-") != 0) {
            encoder->sixel_output_path = (char *)sixel_allocator_malloc(
                encoder->allocator, strlen(value) + 1u);
            if (encoder->sixel_output_path == NULL) {
                sixel_helper_set_additional_message(
                    "sixel_encoder_setopt: malloc() failed for output path.");
                return SIXEL_BAD_ALLOCATION;
            }
            (void)sixel_compat_strcpy(encoder->sixel_output_path,
                                      strlen(value) + 1u,
                                      value);
        }
    }

    if (encoder->sixel_output_path != NULL &&
            !encoder->clipboard_output_active) {
        /* A pending CLI path has no descriptor until final validation. */
        if (encoder->defer_sixel_outfile) {
            encoder->outfd = -1;
        } else {
            return sixel_encoder_open_sixel_outfile(encoder);
        }
    }

    return status;
}


static SIXELSTATUS
sixel_encoder_apply_drcs_option(
    sixel_encoder_t *encoder,
    char const *value)
{
    SIXELSTATUS status;
    char const *drcs_arg_delim;
    char const *drcs_arg_charset;
    char const *drcs_arg_second_delim;
    char const *drcs_arg_path;
    size_t drcs_arg_path_length;
    size_t drcs_segment_length;
    char drcs_segment[32];
    char *endptr;
    int drcs_mmv_value;
    int tile_open_flags;
    long drcs_charset_value;
    unsigned int drcs_charset_limit;

    /* Reject before changing glyph settings or opening/truncating PATH. */
    status = sixel_encoder_validate_delta_drcs(encoder->sixdelta_enabled, 1);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    drcs_arg_delim = NULL;
    drcs_arg_charset = NULL;
    drcs_arg_second_delim = NULL;
    drcs_arg_path = NULL;
    drcs_arg_path_length = 0u;
    drcs_segment_length = 0u;
    endptr = NULL;
    drcs_mmv_value = 2;
    tile_open_flags = 0;
    drcs_charset_value = 1L;
    drcs_charset_limit = 0u;
    encoder->fdrcs = 1;

    if (value != NULL && *value != '\0') {
        drcs_arg_delim = strchr(value, ':');
        if (drcs_arg_delim == NULL) {
            drcs_segment_length = strlen(value);
            if (drcs_segment_length >= sizeof(drcs_segment)) {
                sixel_helper_set_additional_message(
                    "DRCS mapping revision is too long.");
                return SIXEL_BAD_ARGUMENT;
            }
            memcpy(drcs_segment, value, drcs_segment_length);
            drcs_segment[drcs_segment_length] = '\0';
            errno = 0;
            endptr = NULL;
            drcs_mmv_value = (int)strtol(drcs_segment, &endptr, 10);
            if (errno != 0 || endptr == drcs_segment || *endptr != '\0') {
                sixel_helper_set_additional_message(
                    "cannot parse DRCS option.");
                return SIXEL_BAD_ARGUMENT;
            }
        } else {
            if (drcs_arg_delim != value) {
                drcs_segment_length = (size_t)(drcs_arg_delim - value);
                if (drcs_segment_length >= sizeof(drcs_segment)) {
                    sixel_helper_set_additional_message(
                        "DRCS mapping revision is too long.");
                    return SIXEL_BAD_ARGUMENT;
                }
                memcpy(drcs_segment, value, drcs_segment_length);
                drcs_segment[drcs_segment_length] = '\0';
                errno = 0;
                endptr = NULL;
                drcs_mmv_value = (int)strtol(drcs_segment, &endptr, 10);
                if (errno != 0 || endptr == drcs_segment
                    || *endptr != '\0') {
                    sixel_helper_set_additional_message(
                        "cannot parse DRCS option.");
                    return SIXEL_BAD_ARGUMENT;
                }
            }
            drcs_arg_charset = drcs_arg_delim + 1;
            drcs_arg_second_delim = strchr(drcs_arg_charset, ':');
            if (drcs_arg_second_delim != NULL) {
                if (drcs_arg_second_delim != drcs_arg_charset) {
                    drcs_segment_length =
                        (size_t)(drcs_arg_second_delim - drcs_arg_charset);
                    if (drcs_segment_length >= sizeof(drcs_segment)) {
                        sixel_helper_set_additional_message(
                            "DRCS charset number is too long.");
                        return SIXEL_BAD_ARGUMENT;
                    }
                    memcpy(drcs_segment,
                           drcs_arg_charset,
                           drcs_segment_length);
                    drcs_segment[drcs_segment_length] = '\0';
                    errno = 0;
                    endptr = NULL;
                    drcs_charset_value = strtol(drcs_segment, &endptr, 10);
                    if (errno != 0 || endptr == drcs_segment
                        || *endptr != '\0') {
                        sixel_helper_set_additional_message(
                            "cannot parse DRCS charset number.");
                        return SIXEL_BAD_ARGUMENT;
                    }
                }
                drcs_arg_path = drcs_arg_second_delim + 1;
                drcs_arg_path_length = strlen(drcs_arg_path);
                if (drcs_arg_path_length == 0u) {
                    drcs_arg_path = NULL;
                }
            } else if (*drcs_arg_charset != '\0') {
                drcs_segment_length = strlen(drcs_arg_charset);
                if (drcs_segment_length >= sizeof(drcs_segment)) {
                    sixel_helper_set_additional_message(
                        "DRCS charset number is too long.");
                    return SIXEL_BAD_ARGUMENT;
                }
                memcpy(drcs_segment, drcs_arg_charset, drcs_segment_length);
                drcs_segment[drcs_segment_length] = '\0';
                errno = 0;
                endptr = NULL;
                drcs_charset_value = strtol(drcs_segment, &endptr, 10);
                if (errno != 0 || endptr == drcs_segment
                    || *endptr != '\0') {
                    sixel_helper_set_additional_message(
                        "cannot parse DRCS charset number.");
                    return SIXEL_BAD_ARGUMENT;
                }
            }
        }
    }

    if (drcs_mmv_value < 0 || drcs_mmv_value > 3) {
        sixel_helper_set_additional_message(
            "unknown DRCS unicode mapping version.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (drcs_mmv_value == 0) {
        drcs_charset_limit = 126u;
    } else if (drcs_mmv_value == 1) {
        drcs_charset_limit = 63u;
    } else if (drcs_mmv_value == 2) {
        drcs_charset_limit = 158u;
    } else {
        drcs_charset_limit = 697u;
    }
    if (drcs_charset_value < 1
        || (unsigned long)drcs_charset_value > drcs_charset_limit) {
        sixel_helper_set_additional_message(
            "DRCS charset number is out of range.");
        return SIXEL_BAD_ARGUMENT;
    }

    encoder->drcs_mmv = drcs_mmv_value;
    encoder->drcs_charset_no = (unsigned short)drcs_charset_value;
    if (encoder->option_staging) {
        /* The complete candidate must pass cross-option validation before
         * any tile destination can be opened or truncated. */
        return SIXEL_OK;
    }
    if (encoder->tile_outfd >= 0
        && encoder->tile_outfd != encoder->outfd
        && encoder->tile_outfd != STDOUT_FILENO
        && encoder->tile_outfd != STDERR_FILENO) {
        (void)sixel_compat_close(encoder->tile_outfd);
    }
    encoder->tile_outfd = (-1);
    if (drcs_arg_path != NULL) {
        if (strcmp(drcs_arg_path, "-") == 0) {
            encoder->tile_outfd = STDOUT_FILENO;
        } else {
            tile_open_flags = O_RDWR | O_CREAT | O_TRUNC;
#if defined(O_BINARY)
            tile_open_flags |= O_BINARY;
#endif
            encoder->tile_outfd = sixel_compat_open(drcs_arg_path,
                                                    tile_open_flags,
                                                    S_IRUSR | S_IWUSR);
            if (encoder->tile_outfd < 0) {
                sixel_helper_set_additional_message(
                    "sixel_encoder_setopt: failed to open tile"
                    " output path.");
                return SIXEL_RUNTIME_ERROR;
            }
        }
    }

    return status;
}

/* Release only the setting's replaced ownership. On failure OLD is the
 * private candidate; on success OLD is live state about to be replaced.
 * Clipboard paths may alias the SIXEL path and must be freed only once. */
static void
sixel_encoder_option_release_replaced(sixel_encoder_t *old,
                                      sixel_encoder_t const *next, int arg)
{
    switch (arg) {
    case SIXEL_OPTFLAG_WORKING_COLORSPACE:
        if (old->working_icc != next->working_icc) {
            sixel_cdef_free(old->working_icc);
        }
        if (old->working_linear != next->working_linear) {
            sixel_cdef_free(old->working_linear);
        }
        break;
    case SIXEL_OPTFLAG_CLUSTERING_COLORSPACE:
        if (old->clustering_icc != next->clustering_icc) {
            sixel_cdef_free(old->clustering_icc);
        }
        break;
    case SIXEL_OPTFLAG_OUTPUT_COLORSPACE:
        if (old->output_icc != next->output_icc) {
            sixel_cdef_free(old->output_icc);
        }
        if (old->gamut_mapper != next->gamut_mapper) {
            sixel_gamut_free(old->gamut_mapper);
        }
        break;
    case SIXEL_OPTFLAG_MAPFILE:
        if (old->mapfile != next->mapfile) {
            sixel_allocator_free(old->allocator, old->mapfile);
        }
        break;
    case SIXEL_OPTFLAG_MAPFILE_OUTPUT:
        if (old->palette_output != next->palette_output) {
            sixel_allocator_free(old->allocator, old->palette_output);
        }
        break;
    case SIXEL_OPTFLAG_LOADERS:
        if (old->loader_order != next->loader_order) {
            sixel_allocator_free(old->allocator, old->loader_order);
        }
        break;
    case SIXEL_OPTFLAG_BGCOLOR:
        if (old->bgcolor != next->bgcolor) {
            sixel_allocator_free(old->allocator, old->bgcolor);
        }
        break;
    case SIXEL_OPTFLAG_OUTFILE:
        if (old->outfd >= 0 && old->outfd != next->outfd &&
                old->outfd != STDOUT_FILENO &&
                old->outfd != STDERR_FILENO) {
            (void)sixel_compat_close(old->outfd);
        }
        if (old->clipboard_output_path != NULL &&
                old->clipboard_output_path != next->clipboard_output_path) {
            (void)sixel_compat_unlink(old->clipboard_output_path);
            if (old->clipboard_output_path != old->sixel_output_path) {
                sixel_allocator_free(old->allocator,
                                     old->clipboard_output_path);
            }
        }
        if (old->sixel_output_path != next->sixel_output_path) {
            sixel_allocator_free(old->allocator, old->sixel_output_path);
        }
        if (old->png_output_path != next->png_output_path) {
            sixel_allocator_free(old->allocator, old->png_output_path);
        }
        break;
    case SIXEL_OPTFLAG_DRCS:
        if (old->tile_outfd >= 0 && old->tile_outfd != next->tile_outfd &&
                old->tile_outfd != old->outfd &&
                old->tile_outfd != STDOUT_FILENO &&
                old->tile_outfd != STDERR_FILENO) {
            (void)sixel_compat_close(old->tile_outfd);
        }
        break;
    default:
        break;
    }
}


/* set an option flag to encoder object */
static SIXELSTATUS
sixel_encoder_setopt_owned(
    sixel_encoder_t /* in */ *encoder,
    int             /* in */ arg,
    char const      /* in */ *value)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_color_geometry_t const *geometry;
    sixel_encoder_setopt_context_t setopt_context;
    sixel_encoder_t candidate;
    sixel_encoder_t *destination;
    size_t settings_offset;
    int external_option;
    int match_value;
    sixel_option_argument_resolution_t d_resolution;
    sixel_option_argument_resolution_t const *q_resolution;
    char match_detail[128];
    sixel_suboption_value_t scalar_value;

    /* Never copy the atomic refcount or synchronization objects. Runtime
     * pointers in the settings region stay borrowed; destructive effects
     * are deferred, and the selected owned resource starts detached. */
    destination = encoder;
    settings_offset = offsetof(sixel_encoder_t, reqcolors);
    memset(&candidate, 0, sizeof(candidate));
    candidate.allocator = encoder->allocator;
    memcpy((char *)&candidate + settings_offset,
           (char const *)encoder + settings_offset,
           sizeof(candidate) - settings_offset);
    candidate.option_staging = 1;
    encoder = &candidate;
    external_option = 0;
    switch (arg) {
    case SIXEL_OPTFLAG_MAPFILE:
        encoder->mapfile = NULL;
        break;
    case SIXEL_OPTFLAG_MAPFILE_OUTPUT:
        encoder->palette_output = NULL;
        break;
    case SIXEL_OPTFLAG_LOADERS:
        encoder->loader_order = NULL;
        break;
    case SIXEL_OPTFLAG_BGCOLOR:
        encoder->bgcolor = NULL;
        break;
    case SIXEL_OPTFLAG_OUTFILE:
        encoder->png_output_path = NULL;
        encoder->sixel_output_path = NULL;
        encoder->clipboard_output_path = NULL;
        encoder->clipboard_output_active = 0;
        encoder->clipboard_output_format[0] = '\0';
        encoder->outfd = STDOUT_FILENO;
        break;
    case SIXEL_OPTFLAG_DRCS:
        encoder->tile_outfd = -1;
        break;
    default:
        break;
    }
    sixel_encoder_setopt_context_init(&setopt_context);
    d_resolution.resolved_base_value = 0;
    d_resolution.base_def = NULL;
    d_resolution.assignments = NULL;
    d_resolution.assignment_count = 0u;
    memset(&scalar_value, 0, sizeof(scalar_value));
    switch(arg) {
    case SIXEL_OPTFLAG_OUTFILE:
        encoder->output_is_png = is_png_target(value);
        external_option = arg;
        break;
    case SIXEL_OPTFLAG_7BIT_MODE:  /* 7 */
        encoder->f8bit = 0;
        break;
    case SIXEL_OPTFLAG_8BIT_MODE:  /* 8 */
        encoder->f8bit = 1;
        break;
    case SIXEL_OPTFLAG_HAS_GRI_ARG_LIMIT:  /* R */
        encoder->has_gri_arg_limit = 1;
        break;
    case SIXEL_OPTFLAG_PRECISION_POLICY:  /* . */
        status = sixel_option_parse_scalar_argument(
            SIXEL_OPTION_SCHEMA_PRECISION,
            SIXEL_OPTION_SCOPE_ENCODER,
            value,
            &scalar_value,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_encoder_apply_precision_override(
            encoder,
            (sixel_option_precision_mode_t)scalar_value.int_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_THREADING_POLICY:
        external_option = arg;
        break;
    case SIXEL_OPTFLAG_RUNTIME_POLICY:
        external_option = arg;
        break;
    case SIXEL_OPTFLAG_DIAGNOSTICS:
        external_option = arg;
        break;
    case SIXEL_OPTFLAG_LOG_PATH:
        external_option = arg;
        break;
    case SIXEL_OPTFLAG_CLIPBOARD_POLICY:
        external_option = arg;
        break;
    case SIXEL_OPTFLAG_TERMINAL_POLICY:  /* z */
        status = sixel_option_parse_scalar_argument(
            SIXEL_OPTION_SCHEMA_TERMINAL_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            value,
            &scalar_value,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->animation_hide_cursor = scalar_value.int_value;
        encoder->animation_hide_cursor_override = 1;
        break;
    case SIXEL_OPTFLAG_COLORS:  /* p */
        status = sixel_encoder_apply_colors_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_MAPFILE:  /* m */
        status = sixel_encoder_apply_mapfile_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_MAPFILE_OUTPUT:  /* M */
        status = sixel_encoder_apply_mapfile_output_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_MONOCHROME:  /* e */
        status = sixel_encoder_check_palette_option_conflict(
            encoder,
            SIXEL_COLOR_OPTION_MONOCHROME,
            "-e, --monochrome");
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_encoder_validate_delta_palette(
            encoder->sixdelta_enabled, SIXEL_COLOR_OPTION_MONOCHROME);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        sixel_encoder_clear_dither_cache(encoder);
        encoder->color_option = SIXEL_COLOR_OPTION_MONOCHROME;
        break;
    case SIXEL_OPTFLAG_HIGH_COLOR:  /* I */
        status = sixel_encoder_check_palette_option_conflict(
            encoder,
            SIXEL_COLOR_OPTION_HIGHCOLOR,
            "-I, --high-color");
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->color_option = SIXEL_COLOR_OPTION_HIGHCOLOR;
        break;
    case SIXEL_OPTFLAG_BUILTIN_PALETTE:  /* b */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_builtin_palette,
            sizeof(g_option_choices_builtin_palette) /
                sizeof(g_option_choices_builtin_palette[0]),
            "cannot parse builtin palette option.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_encoder_check_palette_option_conflict(
            encoder,
            SIXEL_COLOR_OPTION_BUILTIN,
            "-b, --builtin-palette");
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        sixel_encoder_clear_dither_cache(encoder);
        encoder->builtin_palette = match_value;
        encoder->color_option = SIXEL_COLOR_OPTION_BUILTIN;
        break;
    case SIXEL_OPTFLAG_DIFFUSION:  /* d */
        status = sixel_encoder_parse_diffusion_argument(
            value,
            &d_resolution,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_encoder_apply_diffusion_resolution(
            encoder,
            &d_resolution);
        sixel_option_free_argument_resolution(&d_resolution);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_FIND_LARGEST:  /* f */
        if (value != NULL) {
            status = sixel_encoder_parse_choice_argument(
                value,
                g_option_choices_find_largest,
                sizeof(g_option_choices_find_largest) /
                sizeof(g_option_choices_find_largest[0]),
                "specified finding method is not supported.",
                &match_value);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            encoder->method_for_largest = match_value;
            encoder->method_for_largest_override = 1;
        }
        break;
    case SIXEL_OPTFLAG_SELECT_COLOR:  /* s */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_select_color,
            sizeof(g_option_choices_select_color) /
                sizeof(g_option_choices_select_color[0]),
            "specified finding method is not supported.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->method_for_rep = match_value;
        break;
    case SIXEL_OPTFLAG_QUANTIZE_MODEL:  /* Q */
        status = sixel_encoder_parse_quantize_model_argument(
            value,
            &setopt_context.q_list_resolution,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        q_resolution =
            &setopt_context.q_list_resolution.items[0].resolution;
        status = sixel_encoder_apply_quantize_resolution(
            encoder,
            q_resolution);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_SAMPLING_POLICY:
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_SAMPLING_POLICY,
            value,
            &encoder->palette_sampling_policy,
            &encoder->palette_sampling_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_BINNING_POLICY:
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_BINNING_POLICY,
            value,
            &encoder->palette_binning_policy,
            &encoder->palette_binning_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->palette_binning_origin =
            SIXEL_PALETTE_POLICY_ORIGIN_EXPLICIT;
        break;
    case SIXEL_OPTFLAG_MERGE_POLICY:  /* F */
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_MERGE_POLICY,
            value,
            &encoder->final_merge_mode,
            &encoder->merge_policy_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_COVER_POLICY:  /* a */
        status = sixel_encoder_check_cover_policy_conflict(encoder);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_COVER_POLICY,
            value,
            &encoder->cover_policy,
            &encoder->cover_policy_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_CLAMP_POLICY:  /* 0 */
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_CLAMP_POLICY,
            value,
            &encoder->clamp_policy,
            &encoder->clamp_policy_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_SNAP_POLICY:  /* _ */
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_SNAP_POLICY,
            value,
            &encoder->snap_policy,
            &encoder->snap_policy_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_CROP:  /* c */
        status = sixel_encoder_apply_crop_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_WIDTH:  /* w */
        status = sixel_encoder_apply_width_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_HEIGHT:  /* h */
        status = sixel_encoder_apply_height_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_RESAMPLING:  /* r */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_resampling,
            sizeof(g_option_choices_resampling) /
            sizeof(g_option_choices_resampling[0]),
            "specified desampling method is not supported.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->method_for_resampling = match_value;
        break;
    case SIXEL_OPTFLAG_QUALITY:  /* q */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_quality,
            sizeof(g_option_choices_quality) /
            sizeof(g_option_choices_quality[0]),
            "cannot parse quality option.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->quality_mode = match_value;
        break;
    case SIXEL_OPTFLAG_LOOPMODE:  /* l */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_loopmode,
            sizeof(g_option_choices_loopmode) /
            sizeof(g_option_choices_loopmode[0]),
            "cannot parse loop-control option.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->loop_mode = match_value;
        break;
    case SIXEL_OPTFLAG_START_FRAME:  /* T */
        status = sixel_encoder_apply_start_frame_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_PALETTE_TYPE:  /* t */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_palette_type,
            sizeof(g_option_choices_palette_type) /
            sizeof(g_option_choices_palette_type[0]),
            "cannot parse palette type option.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        if (encoder->output_icc != NULL &&
            (encoder->palette_type == SIXEL_PALETTETYPE_HLS) !=
            (match_value == SIXEL_PALETTETYPE_HLS)) {
            encoder->option_invalidate_history = 1;
            memset(&encoder->residual_state, 0,
                   sizeof(encoder->residual_state));
        }
        encoder->palette_type = match_value;
        break;
    case SIXEL_OPTFLAG_BGCOLOR:  /* B */
        /* parse --bgcolor option */
        status = sixel_option_parse_scalar_argument(
            SIXEL_OPTION_SCHEMA_BGCOLOR,
            SIXEL_OPTION_SCOPE_ENCODER,
            value,
            &scalar_value,
            NULL,
            0u);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        if (encoder->bgcolor) {
            sixel_allocator_free(encoder->allocator, encoder->bgcolor);
            encoder->bgcolor = NULL;
        }
        status = sixel_parse_x_colorspec(&encoder->bgcolor,
                                         value,
                                         encoder->allocator);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "cannot parse bgcolor option.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
        encoder->bgcolor_source = SIXEL_LOADER_BGCOLOR_SOURCE_EXPLICIT;
        break;
    case SIXEL_OPTFLAG_ALPHA_POLICY:  /* A */
        status = sixel_option_parse_scalar_argument(
            SIXEL_OPTION_SCHEMA_ALPHA_POLICY,
            SIXEL_OPTION_SCOPE_ENCODER,
            value,
            &scalar_value,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->transparent_policy = scalar_value.int_value;
        encoder->transparent_policy_override = 1;
        break;
    case SIXEL_OPTFLAG_BACKGROUND_POLICY:
        status = sixel_encoder_apply_registered_policy_argument(
            encoder,
            SIXEL_OPTION_SCHEMA_BACKGROUND_POLICY,
            value,
            &encoder->background_policy,
            &encoder->background_policy_override,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_TRANSPARENT_OFFSET:  /* + */
        status = sixel_encoder_apply_transparent_offset_option(encoder,
                                                               value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_UPDATE_POLICY:  /* Z */
        status = sixel_encoder_apply_update_policy_option(
            encoder, value, match_detail, sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_INSECURE:  /* k */
        encoder->finsecure = 1;
        break;
    case SIXEL_OPTFLAG_INVERT:  /* i */
        if (encoder->color_option == SIXEL_COLOR_OPTION_MONOCHROME) {
            sixel_encoder_clear_dither_cache(encoder);
        }
        encoder->finvert = 1;
        break;
    case SIXEL_OPTFLAG_USE_MACRO:  /* u */
        status = sixel_encoder_validate_delta_macro(encoder->sixdelta_enabled,
            1, encoder->macro_number);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->fuse_macro = 1;
        break;
    case SIXEL_OPTFLAG_MACRO_NUMBER:  /* n */
        status = sixel_encoder_apply_macro_number_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_IGNORE_DELAY:  /* g */
        encoder->fignore_delay = 1;
        break;
    case SIXEL_OPTFLAG_VERBOSE:  /* v */
        encoder->verbose = 1;
        break;
    case SIXEL_OPTFLAG_LOADERS:  /* L */
        if (encoder->loader_order != NULL) {
            sixel_allocator_free(encoder->allocator,
                                 encoder->loader_order);
            encoder->loader_order = NULL;
        }
        status = sixel_encoder_parse_loader_order(encoder->allocator,
                                                  value,
                                                  &encoder->loader_order);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_STATIC:  /* S */
        encoder->fstatic = 1;
        break;
    case SIXEL_OPTFLAG_DRCS:  /* @ */
        status = sixel_encoder_apply_drcs_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_PENETRATE:  /* P */
        encoder->penetrate_multiplexer = 1;
        break;
    case SIXEL_OPTFLAG_ENCODE_POLICY:  /* E */
        status = sixel_encoder_parse_choice_argument(
            value,
            g_option_choices_encode_policy,
            sizeof(g_option_choices_encode_policy) /
            sizeof(g_option_choices_encode_policy[0]),
            "cannot parse encode policy option.",
            &match_value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->encode_policy = match_value;
        break;
    case SIXEL_OPTFLAG_LUT_POLICY:  /* ~ */
        status = sixel_encoder_apply_lut_policy_argument(
            encoder,
            value,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_GPU_POLICY:  /* G */
        status = sixel_encoder_apply_gpu_policy_argument(
            encoder,
            value,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_CLUSTERING_COLORSPACE:  /* X */
    case SIXEL_OPTFLAG_WORKING_COLORSPACE:     /* W */
        if (value != NULL && strncmp(value, "icc:", 4) == 0) {
            status = sixel_encoder_set_geometry_icc(encoder, arg, value + 4);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            break;
        }
        status = sixel_encoder_parse_geometry(value, arg, &geometry);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        if (arg == SIXEL_OPTFLAG_CLUSTERING_COLORSPACE) {
            /* Clustering changes the solver's coordinates only. Fixed
             * palettes bypass construction, so do not promote application. */
            encoder->clustering_icc = NULL;
            encoder->clustering_override = geometry;
        } else {
            encoder->working_icc = NULL;
            encoder->working_linear = NULL;
            encoder->working_override = geometry;
            encoder->working = geometry != NULL ? geometry
                : sixel_color_geometry(SIXEL_COLORSPACE_SRGB);
            sixel_encoder_update_precision(encoder);
        }
        break;
    case SIXEL_OPTFLAG_OUTPUT_COLORSPACE:  /* U */
        status = sixel_encoder_set_output_color(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_ORMODE:  /* O */
        status = sixel_encoder_validate_delta_or(encoder->sixdelta_enabled, 1);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        encoder->ormode = 1;
        break;
    case SIXEL_OPTFLAG_COMPLEXION_SCORE:  /* C */
        (void)value;  /* deprecated no-op option */
        break;
    case SIXEL_OPTFLAG_PIPE_MODE:  /* D */
        encoder->pipe_mode = 1;
        break;
    case '?':  /* unknown option */
    default:
        /* exit if unknown options are specified */
        sixel_helper_set_additional_message(
            "unknown option is specified.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    status = sixel_encoder_validate_reserved_palette(encoder,
        encoder->reserved_palette_count);
    if (status != SIXEL_OK) {
        goto end;
    }

    /* detects arguments conflictions */
    if (encoder->reqcolors != (-1)) {
        switch (encoder->color_option) {
        case SIXEL_COLOR_OPTION_MAPFILE:
            sixel_helper_set_additional_message(
                "option -p, --colors conflicts with -m, --mapfile.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        case SIXEL_COLOR_OPTION_MONOCHROME:
            sixel_helper_set_additional_message(
                "option -e, --monochrome conflicts with -p, --colors.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        case SIXEL_COLOR_OPTION_HIGHCOLOR:
            sixel_helper_set_additional_message(
                "option -p, --colors conflicts with -I, --high-color.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        case SIXEL_COLOR_OPTION_BUILTIN:
            sixel_helper_set_additional_message(
                "option -p, --colors conflicts with -b, --builtin-palette.");
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        default:
            break;
        }
    }

    /* 8bit output option(-8) conflicts width GNU Screen integration(-P) */
    if (encoder->f8bit && encoder->penetrate_multiplexer) {
        sixel_helper_set_additional_message(
            "option -8 --8bit-mode conflicts"
            " with -P, --penetrate.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    status = sixel_encoder_validate_alpha_feature_policy(encoder);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    status = sixel_presentation_validate(encoder);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (destination->progressive_context != NULL) {
        status = sixel_repair_validate_output(encoder);
        if (status != SIXEL_OK) {
            goto end;
        }
    }
    status = sixel_encoder_validate_residual(encoder,
        destination->progressive_context != NULL);
    if (status != SIXEL_OK) goto end;

    /* All candidate state is valid now. Resource preparation can still
     * fail, but it owns no live descriptor/path. No fallible work follows
     * a successful external side effect and the subsequent publication. */
    if (arg == SIXEL_OPTFLAG_DRCS) {
        encoder->option_staging = 0;
        status = sixel_encoder_apply_drcs_option(encoder, value);
        encoder->option_staging = 1;
        if (status != SIXEL_OK) {
            goto end;
        }
    }
    switch (external_option) {
    case SIXEL_OPTFLAG_OUTFILE:  /* o */
        status = sixel_encoder_apply_outfile_option(encoder, value);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        /* A dash preserves the current descriptor, including a previous
         * file destination. Transfer it only after all fallible work: the
         * detached candidate must not close a live descriptor on failure. */
        if (strcmp(value, "-") == 0) {
            encoder->outfd = destination->outfd;
            if (destination->defer_sixel_outfile && encoder->outfd < 0) {
                encoder->sixel_output_path = destination->sixel_output_path;
            }
        }
        break;
    case SIXEL_OPTFLAG_THREADING_POLICY:  /* = */
        status = sixel_option_apply_threading_policy_argument(
            &encoder->threading, value,
            SIXEL_OPTION_SCOPE_ENCODER,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_RUNTIME_POLICY:  /* j */
        status = sixel_option_apply_runtime_policy_argument(
            value,
            SIXEL_OPTION_SCOPE_ENCODER,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_DIAGNOSTICS:  /* x */
        status = sixel_option_apply_diagnostics_argument(
            value,
            SIXEL_OPTION_SCOPE_ENCODER,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_LOG_PATH:  /* J */
        status = sixel_option_apply_log_path_argument(
            value,
            SIXEL_OPTION_SCOPE_ENCODER,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    case SIXEL_OPTFLAG_CLIPBOARD_POLICY:  /* y */
        status = sixel_option_apply_clipboard_policy_argument(
            value,
            SIXEL_OPTION_SCOPE_ENCODER,
            match_detail,
            sizeof(match_detail));
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        break;
    default:
        break;
    }

    status = SIXEL_OK;

end:
    if (status == SIXEL_OK) {
        /* Reapplying the same effective policy preserves persistence. */
        if (encoder->sixdelta_compare != destination->sixdelta_compare ||
                encoder->byte_weight != destination->byte_weight ||
                encoder->refresh_frames != destination->refresh_frames ||
                memcmp(encoder->refresh_periods, destination->refresh_periods,
                    sizeof(encoder->refresh_periods)) != 0 ||
                encoder->refresh_mask != destination->refresh_mask ||
                encoder->refresh_floor != destination->refresh_floor ||
                encoder->refresh_curve != destination->refresh_curve ||
                encoder->refresh_spatial != destination->refresh_spatial ||
                encoder->residual_enabled != destination->residual_enabled ||
                sixel_encoder_delta_metric(encoder) !=
                    sixel_encoder_delta_metric(destination) ||
                (encoder->residual_enabled &&
                 (encoder->residual_threshold !=
                    destination->residual_threshold ||
                  encoder->residual_keep_threshold !=
                    destination->residual_keep_threshold ||
                  encoder->residual_frames != destination->residual_frames ||
                  encoder->working != destination->working ||
                  encoder->output_colorspace !=
                    destination->output_colorspace))) {
            memset(&encoder->residual_state, 0,
                   sizeof(encoder->residual_state));
        }
        /* The staging geometry can stay linear when the ICC changes.
         * Drop its application cache while retaining the fixed source. */
        if (arg == SIXEL_OPTFLAG_WORKING_COLORSPACE &&
                encoder->working_icc != destination->working_icc) {
            sixel_dither_unref(destination->dither_cache);
            encoder->dither_cache = NULL;
        }
        sixel_encoder_option_release_replaced(destination, encoder, arg);
        memcpy((char *)destination + settings_offset,
               (char const *)encoder + settings_offset,
               sizeof(candidate) - settings_offset);
        if (encoder->option_clear_cache) {
            sixel_encoder_clear_dither_cache(destination);
        }
        if (encoder->option_invalidate_history) {
            (void)sixel_encoder_invalidate_6delta_plane_owned(destination);
        }
        sixel_encoder_revision_advance(destination,
                                       &destination->configuration_revision);
    } else {
        sixel_encoder_option_release_replaced(encoder, destination, arg);
    }
    sixel_encoder_setopt_context_dispose(&setopt_context);

    return status;
}


static void
sixel_encoder_frame_pipeline_request_stop_locked(
    sixel_encoder_frame_pipeline_t *pipeline,
    SIXELSTATUS status,
    sixel_encoder_handoff_trace_reason_t reason)
{
    SIXELSTATUS effective_status;

    effective_status = status;

    if (pipeline == NULL) {
        return;
    }

    if (pipeline->worker_status == SIXEL_OK && status != SIXEL_OK) {
        pipeline->worker_status = status;
    }
    if (pipeline->worker_status != SIXEL_OK) {
        effective_status = pipeline->worker_status;
    }
    pipeline->loader_done = 1;
    sixel_cond_broadcast(&pipeline->cond);

    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_PIPELINE_STOP,
        -1,
        -1,
        effective_status,
        reason);

    return;
}


static void
sixel_encoder_frame_pipeline_request_stop(
    sixel_encoder_frame_pipeline_t *pipeline,
    SIXELSTATUS status,
    sixel_encoder_handoff_trace_reason_t reason)
{
    if (pipeline == NULL || pipeline->initialized == 0) {
        return;
    }

    sixel_mutex_lock(&pipeline->mutex);
    sixel_encoder_frame_pipeline_request_stop_locked(pipeline,
                                                     status,
                                                     reason);
    sixel_mutex_unlock(&pipeline->mutex);
}


/* Keep the loader's composed source immutable until bind snapshots it.
 * The repair loop owns separate bounded operations, never the frame gate. */
static SIXELSTATUS
sixel_encoder_present_frame(sixel_encoder_t *encoder, sixel_frame_t *frame,
    sixel_encoder_frame_handoff_meta_t *metadata,
    sixel_presentation_t *presentation)
{
    sixel_frame_t *work_frame;
    SIXELSTATUS status;

    work_frame = NULL;
    presentation->video_pair =
        encoder->update_policy == SIXEL_UPDATE_POLICY_DELTA &&
        !encoder->fstatic && !encoder->fignore_delay &&
        (metadata != NULL ? metadata->multiframe
            : sixel_frame_get_multiframe(frame)) &&
        (metadata != NULL ? metadata->delay : sixel_frame_get_delay(frame)) > 0;
    if (encoder->verbose && presentation->generation == 0) {
        fprintf(stderr,
            "progressive: playback paired=%d delay=%d static=%d ignore=%d\n",
            presentation->video_pair,
            metadata != NULL ? metadata->delay : sixel_frame_get_delay(frame),
            encoder->fstatic, encoder->fignore_delay);
    }
    status = sixel_presentation_before_frame(presentation);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_operation_enter(encoder,
        SIXEL_ENCODER_OPERATION_PLAYBACK);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_frame_clone(frame, encoder->allocator, &work_frame);
    if (status == SIXEL_OK) {
        encoder->presentation = presentation;
        sixel_output_ref(presentation->output);
        status = sixel_encoder_encode_frame_internal(encoder, work_frame,
            presentation->output, metadata);
        encoder->presentation = NULL;
    }
    if (status == SIXEL_OK) {
        status = sixel_presentation_bind_owned(presentation, frame);
    }
    if (status != SIXEL_OK) {
        (void)sixel_encoder_invalidate_6delta_plane_owned(encoder);
    }
    sixel_frame_unref(work_frame);
    sixel_encoder_operation_leave(encoder);
    if (status == SIXEL_OK) {
        status = sixel_presentation_after_frame(presentation,
            metadata != NULL ? metadata->delay : sixel_frame_get_delay(frame),
            metadata != NULL ? metadata->multiframe
                : sixel_frame_get_multiframe(frame));
    }
    return status;
}


/*
 * Playback queue state.  Admission counters and statistics are guarded by
 * the frame pipeline mutex, which also orders the queue they describe.  A
 * slot is occupied from reservation or admission until the completion
 * callback of its frame has returned.
 */
struct sixel_playback {
    sixel_allocator_t *allocator;
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_encoder_frame_pipeline_t pipeline;
    sixel_playback_done_function done;
    void *done_context;
    unsigned int capacity;
    unsigned int admitted;          /* reservations, queued and running */
    unsigned int reserved;
    uint64_t next_ticket;
    uint64_t next_sequence;
    uint64_t submitted;
    uint64_t cancelled_through; /* includes the speculative preparation slot */
    uint64_t completed;
    uint64_t rejected;
    double last_processing_seconds;
    sixel_playback_stage_sample_t last_stages;
    sixel_playback_pipeline_sample_t last_pipeline;
    double stage_completed;
    uint64_t stage_sequence;
    uint64_t stage_cancelled_through;
    uint64_t stage_revision;
    int stage_geometry[6];
    SIXELSTATUS failure;            /* first failure of synchronous playback */
    int threaded;
};

/* Claim an admitted frame for ordered encoding. A speculative helper may
 * already have removed it from the queue when cancel records its watermark.
 * This mutex is the start/cancel ordering point; an already claimed frame
 * finishes normally, while later admissions exceed the cancellation mark. */
static int
sixel_encoder_playback_frame_cancelled(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_frame_handoff_meta_t *meta)
{
    if (pipeline->playback != NULL && pipeline->playback->threaded) {
        sixel_mutex_lock(&pipeline->mutex);
        meta->cancelled |= meta->sequence <=
            pipeline->playback->cancelled_through;
        sixel_mutex_unlock(&pipeline->mutex);
    }
    return meta->cancelled;
}

/* Apply the submission-time 6delta controls of a playback frame. */
static SIXELSTATUS
sixel_encoder_playback_frame_begin(sixel_encoder_frame_pipeline_t *pipeline,
                                   sixel_encoder_frame_handoff_meta_t *meta)
{
    SIXELSTATUS status;

    status = SIXEL_OK;
    if (pipeline->playback == NULL) {
        return SIXEL_OK;
    }
    if (meta->started_at == 0) meta->started_at = sixel_timer_now();
    if ((meta->option_flags & SIXEL_PLAYBACK_OPTION_ORIGIN) != 0) {
        status = sixel_encoder_set_6delta_plane_origin_owned(
            pipeline->encoder, meta->origin_x, meta->origin_y);
    }
    if (SIXEL_SUCCEEDED(status) &&
            (meta->option_flags & SIXEL_PLAYBACK_OPTION_THRESHOLD_LIMIT) != 0) {
        status = sixel_encoder_set_6delta_threshold_limit_owned(
            pipeline->encoder, meta->threshold_limit);
    }

    return status;
}

/*
 * Report a playback frame and free its slot.  ENCODED means the frame went
 * through output, so the encoder's per-frame delta results describe it.
 * The callback runs before the slot is freed, so a drained queue has also
 * delivered every callback.
 */
static void
sixel_encoder_playback_frame_done(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_frame_handoff_meta_t const *meta,
    SIXELSTATUS status,
    int encoded)
{
    sixel_playback_t *playback;
    sixel_playback_result_t result;
    double now;

    playback = pipeline->playback;
    if (playback == NULL) {
        return;
    }
    now = sixel_timer_now();
    memset(&result, 0, sizeof(result));
    result.struct_size = sizeof(result);
    result.user_tag = meta->user_tag;
    result.sequence = meta->sequence;
    result.status = status;
    if (encoded != 0 && status == SIXEL_OK) {
        if (meta->pipeline_sample.valid & SIXEL_PLAYBACK_PIPELINE_INDEPENDENT) {
            result.painted_pixels = meta->painted_pixels;
            result.needs_6delta_refinement = meta->refinement_needed;
        } else {
            result.painted_pixels = pipeline->encoder->sixdelta_painted_pixels;
            result.needs_6delta_refinement =
                pipeline->encoder->sixdelta_refinement_needed;
        }
    }
    /* Selection survives a later output/own-build failure. A queued or
     * pre-application failure has never selected a palette. */
    result.palette_sequence = meta->palette_sequence;
    if (meta->started_at > 0.0) {
        result.queued_seconds = meta->started_at - meta->admitted_at;
        result.processing_seconds = now - meta->started_at;
    } else {
        result.queued_seconds = now - meta->admitted_at;
    }
    /* Publish before the callback and outside its encoder reentry guard.
     * Unknown intervals remain invalid rather than masquerading as zeros. */
    if (playback->threaded) sixel_mutex_lock(&pipeline->mutex);
    /* A geometry/configuration transition starts a new timing generation.
     * Cancellation also breaks it, even when no sequence was skipped. */
    if (playback->stage_revision != meta->stage_revision ||
            memcmp(playback->stage_geometry, meta->stage_geometry,
                sizeof(meta->stage_geometry)) != 0)
        playback->stage_completed = 0;
    playback->stage_revision = meta->stage_revision;
    memcpy(playback->stage_geometry, meta->stage_geometry,
        sizeof(meta->stage_geometry));
    playback->last_stages = meta->stages;
    playback->last_stages.struct_size = sizeof(playback->last_stages);
    playback->last_stages.sequence = meta->sequence;
    if (status == SIXEL_OK && playback->stage_completed > 0 &&
            playback->stage_sequence + 1 == meta->sequence &&
            playback->stage_cancelled_through == playback->cancelled_through) {
        playback->last_stages.completion_interval_seconds =
            sixel_timer_monotonic() - playback->stage_completed;
        playback->last_stages.valid |= SIXEL_PLAYBACK_STAGE_COMPLETION_INTERVAL;
    }
    playback->last_pipeline = meta->pipeline_sample;
    playback->last_pipeline.struct_size = sizeof(playback->last_pipeline);
    playback->last_pipeline.sequence = meta->sequence;
    playback->last_pipeline.palette_sequence = meta->palette_sequence;
    if (playback->last_stages.valid &
            SIXEL_PLAYBACK_STAGE_COMPLETION_INTERVAL) {
        playback->last_pipeline.completion_interval_seconds =
            playback->last_stages.completion_interval_seconds;
        playback->last_pipeline.valid |=
            SIXEL_PLAYBACK_PIPELINE_COMPLETION_INTERVAL;
    }
    playback->stage_completed = status == SIXEL_OK
        ? sixel_timer_monotonic() : 0;
    playback->stage_sequence = meta->sequence;
    playback->stage_cancelled_through = playback->cancelled_through;
    if (playback->threaded) sixel_mutex_unlock(&pipeline->mutex);
    /* Sample construction has joined, including cancellation/failure.
     * Release the wrapper before the caller recycles its borrowed pixels. */
    sixel_frame_unref(meta->palette_source.packed_full);
    sixel_frame_unref(meta->palette_source.packed_grid);
    sixel_frame_unref(meta->palette_source.frame);
    if (playback->done != NULL) {
        playback->done(&result, playback->done_context);
    }

    if (playback->threaded != 0) {
        sixel_mutex_lock(&pipeline->mutex);
    }
    --playback->admitted;
    ++playback->completed;
    if (meta->started_at > 0.0) {
        playback->last_processing_seconds = result.processing_seconds;
    }
    if (playback->threaded != 0) {
        sixel_cond_broadcast(&pipeline->cond);
        sixel_mutex_unlock(&pipeline->mutex);
    }
}

/* Measure completion-to-completion intervals on the ordered emission lane.
 * Completion includes output writes, own-build join and frame cleanup. The
 * next interval consequently includes queue/prepare waits and a transition's
 * lost overlap. The first completion only establishes an origin. Helpers
 * receive the next predetermined probe mode by value, never reading the
 * controller. Only the final decision boundary suppresses read-ahead. */
static void
sixel_encoder_auto_complete(sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_frame_job_t *job, SIXELSTATUS status, double completed)
{
    sixel_planner_palette_t *state;
    struct sixel_encoder_palette_test_hooks const *hooks;
    double interval;
    int probe;

    if (pipeline->policy.options.palette != SIXEL_THREADING_PALETTE_AUTO) {
        return;
    }
    state = &pipeline->palette_auto;
    if (status != SIXEL_OK) {
        return; /* The session stops; a helper may still own its inputs. */
    }
    if (!job->context.auto_eligible) {
        sixel_trace_topic_message("palette_auto",
            "LSXAUTO1|frame=%llu|palette_effective=frame|auto_state=disabled|"
            "interval=0|palette_wait=0|decision=frame-fallback",
            (unsigned long long)job->context.sequence);
        sixel_planner_feedback_palette_init(state);
        pipeline->auto_completed_at = 0.0;
        pipeline->auto_emit_end = 0.0;
        return;
    }
    interval = pipeline->auto_completed_at > 0.0 && completed > 0.0
        ? completed - pipeline->auto_completed_at : 0.0;
    probe = state->probe;
    hooks = pipeline->encoder->palette_test_hooks;
    if (hooks != NULL && hooks->auto_interval != NULL) {
        hooks->auto_interval(hooks->context, job->context.sequence,
            job->context.latest, &interval);
    }
    if (job->context.latest != state->effective) {
        /* An AUTO-sampling recovery can execute the ordinary frame path
         * during a latest probe. It is not a sample of latest behavior;
         * invalidate this block while preserving its announced schedule. */
        if (state->probe) {
            sixel_planner_feedback_palette_observe(state, 0.0, 0.0);
        }
        state->decision = "frame-fallback";
    } else if (pipeline->auto_completed_at > 0.0 || state->probe) {
        sixel_planner_feedback_palette_observe(state, interval,
            job->context.palette_wait);
    }
    pipeline->auto_completed_at = completed;
    pipeline->auto_emit_end = job->context.emit_end;
    sixel_trace_topic_message("palette_auto",
        "LSXAUTO1|frame=%llu|palette_effective=%s|auto_state=%s|"
        "interval=%.9f|palette_wait=%.9f|paired=%.9f|mad=%.9f|"
        "margin=%.9f|step=%d|blocks=%d|"
        "decision=%s|next=%s|probes=%u|switches=%u|transitions=%u|"
        "reevaluate_interval=%d|elapsed=%d",
        (unsigned long long)job->context.sequence,
        job->context.latest ? "latest" : "frame", probe ? "probe" : "chosen",
        interval, job->context.palette_wait, state->measured, state->mad,
        state->margin, state->step, state->pairs,
        state->decision, state->effective ? "latest" : "frame",
        state->probes, state->switches, state->transitions,
        state->reevaluate_interval, state->elapsed);
    if (pipeline->encoder->verbose) {
        fprintf(stderr, "  palette auto: frame=%llu palette_effective=%s "
            "auto_state=%s interval=%.9f palette_wait=%.9f decision=%s\n",
            (unsigned long long)job->context.sequence,
            job->context.latest ? "latest" : "frame",
            probe ? "probe" : "chosen", interval, job->context.palette_wait,
            state->decision);
    }
    if (hooks != NULL && hooks->auto_result != NULL) {
        hooks->auto_result(hooks->context, job->context.sequence,
            job->context.latest, probe, interval, job->context.palette_wait,
            state->decision);
    }
}

/* Called after preparation and the preceding frame's output, never by the
 * ahead helper. In particular, preprocessing-only stalls yield zero wait. */
static int
sixel_encoder_auto_boundary(sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_frame_job_t *job)
{
    struct sixel_encoder_palette_test_hooks const *hooks;

    if (!job->context.auto_eligible) {
        return 0;
    }
    job->context.palette_wait = job->context.latest ? 0.0
        : sixel_planner_feedback_palette_wait(job->context.preprocess_done,
            job->context.palette_done, pipeline->auto_emit_end);
    hooks = pipeline->encoder->palette_test_hooks;
    if (hooks != NULL && hooks->auto_wait != NULL) {
        hooks->auto_wait(hooks->context, job->context.sequence,
            &job->context.palette_wait);
    }
    return pipeline->auto_completed_at > 0.0 &&
        sixel_planner_feedback_palette_boundary(&pipeline->palette_auto,
            job->context.palette_wait);
}

/*
 * Prepare a frame for the pipeline output.  Frame cleanup always releases
 * the output it was given, so hold one reference per frame; a preparation
 * that fails before owning its context returns that reference here.
 */
static SIXELSTATUS
sixel_encoder_pipeline_prepare_job(sixel_encoder_frame_pipeline_t *pipeline,
                                   sixel_encoder_frame_job_t *job,
                                   sixel_frame_t *frame,
                                   sixel_encoder_frame_handoff_meta_t *meta,
                                   sixel_palette_lease_t *reserved,
                                   int auto_latest)
{
    SIXELSTATUS status;
    sixel_palette_lease_t lease;
    sixel_thread_budget_scope_t policy_scope;
    sixel_thread_budget_scope_t budget_scope;

    job->active = 0;
    memset(&lease, 0, sizeof(lease));
    if (reserved != NULL && reserved->threads != 0) {
        lease = *reserved;
        memset(reserved, 0, sizeof(*reserved));
    }
    if (pipeline->palette_store != NULL &&
            (pipeline->policy.options.palette != SIXEL_THREADING_PALETTE_AUTO ||
             auto_latest) &&
            (pipeline->playback != NULL || meta->multiframe)) {
        if (lease.threads == 0 &&
                !sixel_palette_scheduler_acquire(&pipeline->palette_scheduler,
                SIXEL_PALETTE_LANE_PREPARE, 0, &lease)) {
            return SIXEL_FALSE; /* Leave speculative work to its own turn. */
        }
    }
    /* An announced latest-to-frame transition can inherit a preparation
     * lease too. Enter every reserved lease before leaving its scopes. */
    if (lease.threads != 0) {
        sixel_palette_lease_enter(&lease, &policy_scope, &budget_scope);
    }
    if (pipeline->output != NULL) {
        sixel_output_ref(pipeline->output);
    }
    status = sixel_encoder_frame_job_prepare(job, pipeline->encoder, frame,
        pipeline->output, meta, pipeline, auto_latest);
    if (job->active == 0 && pipeline->output != NULL) {
        sixel_output_unref(pipeline->output);
    }
    if (lease.threads != 0) {
        sixel_thread_budget_leave(&budget_scope);
        sixel_thread_budget_leave(&policy_scope);
        sixel_palette_lease_release(&lease);
    }
    if (status == SIXEL_OK && job->context.latest &&
            !job->context.own_started && !job->context.own_sync) {
        status = sixel_palette_store_job_start(job->context.own_palette,
            &pipeline->palette_scheduler);
        job->context.own_started = status == SIXEL_OK;
        job->context.own_sync = status != SIXEL_OK && status != SIXEL_FALSE;
        status = SIXEL_OK;
    }
    return status;
}

/* Preserve the timing generation before the frame job releases its geometry. */
static void
sixel_encoder_playback_record_geometry(
    sixel_encoder_frame_handoff_meta_t *meta,
    sixel_encode_dag_context_t const *context)
{
    sixel_encoder_t const *encoder;

    encoder = context->encoder;
    meta->stage_revision = context->configuration_revision;
    meta->stage_geometry[0] = sixel_frame_get_width(context->frame);
    meta->stage_geometry[1] = sixel_frame_get_height(context->frame);
    meta->stage_geometry[2] = encoder->sixdelta_plane_width;
    meta->stage_geometry[3] = encoder->sixdelta_plane_height;
    meta->stage_geometry[4] = encoder->sixdelta_origin_x;
    meta->stage_geometry[5] = encoder->sixdelta_origin_y;
}

/* Decode after dequeue, before a job can clone or crop the frame. Keep
 * the prepared RGB for speculative retries. Adaptive sampling can still
 * consult the borrowed planes until the caller receives completion. */
static SIXELSTATUS
sixel_encoder_prepare_ycbcr(sixel_encoder_t const *encoder,
                            sixel_frame_t *frame, sixel_frame_t **decoded)
{
    sixel_filter_resize_config_t resize;
    SIXELSTATUS status;
    int width, height, preserve, layout;

    *decoded = NULL;
    if (frame == NULL) {
        return SIXEL_OK;
    }
    layout = sixel_frame_get_pixelformat(frame);
    if (!sixel_pixelformat_is_ycbcr(layout)) {
        return SIXEL_OK;
    }
    if ((layout == SIXEL_PIXELFORMAT_YUV420P ||
         layout == SIXEL_PIXELFORMAT_NV12) &&
        encoder->method_for_resampling == SIXEL_RES_BILINEAR &&
        !(encoder->clipwidth > 0 && encoder->clipheight > 0)) {
        resize = (sixel_filter_resize_config_t){
            encoder->pixelwidth, encoder->pixelheight,
            encoder->percentwidth, encoder->percentheight,
            encoder->method_for_resampling
        };
        sixel_filter_resize_compute_target(&resize,
            sixel_frame_get_width(frame), sixel_frame_get_height(frame),
            &width, &height);
        preserve = sixel_runtime_policy_resize_precision(
            SIXEL_RUNTIME_RESIZE_PRECISION_FLOAT_WORK) ==
            SIXEL_RUNTIME_RESIZE_PRECISION_PRESERVE;
        status = sixel_frame_prepare_ycbcr_resize(frame, encoder->allocator,
            width, height, preserve, decoded);
        if (status != SIXEL_NOT_IMPLEMENTED) {
            return status;
        }
    }
    return sixel_frame_decode_ycbcr_copy(frame, encoder->allocator, decoded);
}

/* Serial counterpart of the prepare-ahead worker for one frame. */
static SIXELSTATUS
sixel_encoder_pipeline_encode_frame(sixel_encoder_frame_pipeline_t *pipeline,
                                    sixel_frame_t *frame,
                                    sixel_encoder_frame_handoff_meta_t *meta)
{
    sixel_encoder_frame_job_t job;
    SIXELSTATUS status;
    sixel_frame_t *decoded;

    status = sixel_encoder_prepare_ycbcr(pipeline->encoder,
                                         frame, &decoded);
    if (status != SIXEL_OK) {
        pipeline->encoder->sixdelta_refinement_needed = 0;
        pipeline->encoder->sixdelta_painted_pixels = 0u;
        return status;
    }
    if (decoded != NULL) {
        frame = decoded;
    }
    job.delta_alpha_key = -1;
    status = sixel_encoder_pipeline_prepare_job(pipeline, &job, frame,
        meta, NULL, pipeline->palette_auto.effective);
    if (SIXEL_SUCCEEDED(status)) {
        (void)sixel_encoder_auto_boundary(pipeline, &job);
        status = sixel_encoder_frame_job_emit(&job);
        if (status == SIXEL_OK && pipeline->playback != NULL)
            sixel_encoder_playback_record_geometry(meta, &job.context);
    } else {
        pipeline->encoder->sixdelta_refinement_needed = 0;
        pipeline->encoder->sixdelta_painted_pixels = 0u;
    }
    if (job.active == 0) {
        sixel_frame_unref(decoded);
        return status;
    }

    meta->palette_sequence = job.context.latest || status == SIXEL_OK
        ? job.context.palette_sequence : 0;
    status = sixel_encoder_frame_job_finish(&job, status);
    sixel_frame_unref(decoded);
    sixel_encoder_auto_complete(pipeline, &job, status,
        job.context.auto_eligible ? sixel_timer_monotonic() : 0.0);
    return status;
}

#if SIXEL_ENABLE_THREADS
/*
 * Prepare-ahead playback.
 *
 * Emitting frame N needs the retained history that frame N-1 left, but
 * preparing frame N+1 (geometry, sampling and palette construction) needs
 * only that frame.  While the worker emits frame N, a helper prepares the
 * next queued frame, so palette work leaves the per-frame critical path.
 *
 * The helper holds at most one frame and finishes it before the worker
 * releases frame N's operation span.  The only history the palette reads is
 * the 6delta keep-key reservation; the helper uses a predicted value and the
 * worker re-prepares the frame from a pristine copy when the prediction
 * misses, so output stays identical to serial playback.
 */
typedef struct sixel_encoder_pipeline_slot {
    sixel_frame_t *frame;           /* reference popped from the queue */
    sixel_frame_t *work_frame;      /* frame or its private clone */
    sixel_frame_t *source;          /* pristine input for re-preparation */
    int work_is_clone;
    int source_is_shared;
    sixel_encoder_frame_handoff_meta_t metadata;
    sixel_encoder_frame_job_t *job;
    SIXELSTATUS status;             /* prepare result */
    SIXELSTATUS bind_status;        /* private clone result */
    int prepared;
    sixel_status_message_t message;
    sixel_palette_lease_t prepare_lease;
} sixel_encoder_pipeline_slot_t;

typedef struct sixel_encoder_prepare_ahead {
    sixel_threading_snapshot_t policy;
    sixel_thread_t thread;
    sixel_mutex_t mutex;
    sixel_cond_t cond;
    int started;
    int requested;
    int exiting;
    int alpha_key;
    int auto_latest;
    sixel_encoder_frame_pipeline_t *pipeline;
    sixel_encoder_t *encoder;
    sixel_output_t *output;
    sixel_encoder_pipeline_slot_t *slot;
} sixel_encoder_prepare_ahead_t;

/* Serial playback remains the reference for anything the helper could
 * observe out of order: fixed palettes and their stateful dither cache,
 * terminal queries, presentation pairs and palette capture. GPU execution
 * is not a preparation dependency: each job owns its dither configuration,
 * and PaletteApply acquires its lookup plan and backend lease on emission.
 * No policy-specific lookup/cache state is shared by the two frame jobs. */
static int
sixel_encoder_pipeline_prepare_ahead_eligible(
    sixel_encoder_frame_pipeline_t const *pipeline)
{
    sixel_encoder_t const *encoder;

    encoder = NULL;
#if !SIXEL_ENCODER_PREPARE_AHEAD_SUPPORTED
    /* Unsupported compilers keep palette application serial as well. */
    (void)encoder;
    (void)pipeline;
    return 0;
#else
    encoder = pipeline->encoder;
    if (sixel_threading_policy_prepare_mode() !=
            SIXEL_THREADING_FRAME_AHEAD) {
        return 0;
    }
    if (pipeline->presentation != NULL
            || encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT
            || encoder->dither_cache != NULL
            || encoder->fdrcs != 0
            || encoder->palette_output != NULL
            || encoder->progressive_context != NULL) {
        return 0;
    }

    return 1;
#endif
}

static void
sixel_encoder_pipeline_slot_clear(sixel_encoder_pipeline_slot_t *slot)
{
    if (slot->job != NULL && slot->job->active != 0) {
        (void)sixel_encoder_frame_job_release(slot->job, SIXEL_OK, 0);
    }
    sixel_palette_lease_release(&slot->prepare_lease);
    if (slot->source != NULL) {
        sixel_frame_unref(slot->source);
    }
    if (slot->work_is_clone && slot->work_frame != NULL) {
        sixel_frame_unref(slot->work_frame);
    }
    if (slot->frame != NULL) {
        sixel_frame_unref(slot->frame);
    }
    sixel_status_dispose_message(&slot->message);
    memset(&slot->message, 0, sizeof(slot->message));
    slot->frame = NULL;
    slot->work_frame = NULL;
    slot->source = NULL;
    slot->work_is_clone = 0;
    slot->source_is_shared = 0;
    slot->status = SIXEL_OK;
    slot->bind_status = SIXEL_OK;
    slot->prepared = 0;
}

/* Release preparation before reporting cancellation/failure. The done
 * callback may recycle borrowed source pixels immediately; no job or palette
 * worker may still read them after that callback. Emission never ran, so
 * releasing this slot must not publish or invalidate retained history. */
static void
sixel_encoder_pipeline_slot_discard(sixel_encoder_frame_pipeline_t *pipeline,
                                    sixel_encoder_pipeline_slot_t *slot,
                                    SIXELSTATUS status)
{
    if (slot->job != NULL && slot->job->active) {
        (void)sixel_encoder_frame_job_release(slot->job, status, 0);
    }
    if (slot->frame != NULL) {
        sixel_encoder_playback_frame_done(pipeline, &slot->metadata, status, 0);
    }
    sixel_encoder_pipeline_slot_clear(slot);
}

/* Take the next queued frame. Returns 1 with a frame, 0 when playback
 * ends or stops, and 2 when BLOCK is zero and the queue is empty. */
static int
sixel_encoder_frame_pipeline_take(sixel_encoder_frame_pipeline_t *pipeline,
                                  int block,
                                  sixel_frame_t **frame,
                                  sixel_encoder_frame_handoff_meta_t *meta)
{
    sixel_mutex_lock(&pipeline->mutex);
    while (block && pipeline->queue_count == 0
           && pipeline->loader_done == 0
           && pipeline->worker_status == SIXEL_OK) {
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_WAIT,
            -1,
            -1,
            pipeline->worker_status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        sixel_cond_wait(&pipeline->cond, &pipeline->mutex);
    }
    if (pipeline->worker_status != SIXEL_OK
            || (pipeline->queue_count == 0 && block)) {
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_BREAK,
            -1,
            -1,
            pipeline->worker_status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        sixel_mutex_unlock(&pipeline->mutex);
        return 0;
    }
    if (pipeline->queue_count == 0) {
        sixel_mutex_unlock(&pipeline->mutex);
        return 2;
    }
    *frame = pipeline->queue[pipeline->queue_head];
    pipeline->queue[pipeline->queue_head] = NULL;
    *meta = pipeline->queue_meta[pipeline->queue_head];
    memset(&pipeline->queue_meta[pipeline->queue_head],
           0,
           sizeof(pipeline->queue_meta[pipeline->queue_head]));
    pipeline->queue_head = (pipeline->queue_head + 1)
        % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS;
    --pipeline->queue_count;
    sixel_cond_broadcast(&pipeline->cond);
    sixel_mutex_unlock(&pipeline->mutex);

    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_POP,
        meta->frame_no,
        meta->loop_no,
        SIXEL_OK,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    return 1;
}

/* Give a popped frame its private work copy, as serial playback does. */
static void
sixel_encoder_pipeline_slot_bind(sixel_encoder_frame_pipeline_t *pipeline,
                                 sixel_encoder_pipeline_slot_t *slot)
{
    sixel_frame_t *decoded;

    slot->work_frame = slot->frame;
    slot->work_is_clone = 0;
    slot->bind_status = SIXEL_OK;
    if (slot->metadata.cancelled != 0) {
        return;
    }
    slot->bind_status = sixel_encoder_prepare_ycbcr(
        pipeline->encoder, slot->frame, &decoded);
    if (SIXEL_FAILED(slot->bind_status)) {
        slot->work_frame = NULL;
        return;
    }
    if (decoded != NULL) {
        slot->work_frame = decoded;
        slot->work_is_clone = 1;
        return;
    }
    if (sixel_encoder_frame_get_handoff_shareable(slot->frame) != 0 &&
            slot->metadata.needs_preplan_clone != 0) {
        slot->bind_status = sixel_encoder_frame_clone(
            slot->frame,
            pipeline->encoder->allocator,
            &slot->work_frame);
        if (SIXEL_FAILED(slot->bind_status)) {
            slot->work_frame = NULL;
            return;
        }
        slot->work_is_clone = 1;
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_CLONE_FALLBACK_ENABLED,
            slot->metadata.frame_no,
            slot->metadata.loop_no,
            SIXEL_OK,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    }
}

/* Keep a retry source distinct from the work frame's mutable metadata.
 * RGB decoded from YCbCr goes through out-of-place working conversion. Crop
 * and gamut paths may mutate the input before then and need private pixels. */
static SIXELSTATUS
sixel_encoder_pipeline_slot_save_source(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoder_pipeline_slot_t *slot)
{
    sixel_encoder_t *encoder;
    sixel_frame_t *work = NULL;
    SIXELSTATUS status;

    encoder = pipeline->encoder;
    if (!sixel_pixelformat_is_ycbcr(
            sixel_frame_get_pixelformat(slot->frame)) ||
            (encoder->clipwidth > 0 && encoder->clipheight > 0) ||
            encoder->gamut_mapper != NULL) {
        return sixel_encoder_frame_clone(slot->work_frame, encoder->allocator,
                                         &slot->source);
    }
    status = sixel_frame_view_profile_rgb(slot->work_frame, encoder->allocator,
                                          &work);
    if (status == SIXEL_OK) {
        slot->source = slot->work_frame;
        slot->work_frame = work;
    }
    return status;
}

static int
sixel_encoder_prepare_ahead_main(void *arg)
{
    sixel_thread_budget_scope_t policy_scope;
    sixel_thread_budget_scope_t clone_policy;
    sixel_thread_budget_scope_t clone_budget;
    sixel_encoder_prepare_ahead_t *ahead;
    sixel_encoder_pipeline_slot_t *slot;
    SIXELSTATUS status;
    double prepare_started;

    ahead = (sixel_encoder_prepare_ahead_t *)arg;
    sixel_threading_policy_enter(&policy_scope, &ahead->policy);
    for (;;) {
        sixel_mutex_lock(&ahead->mutex);
        while (ahead->requested == 0 && ahead->exiting == 0) {
            sixel_cond_wait(&ahead->cond, &ahead->mutex);
        }
        if (ahead->requested == 0) {
            sixel_mutex_unlock(&ahead->mutex);
            break;
        }
        slot = ahead->slot;
        sixel_mutex_unlock(&ahead->mutex);

        /* Wait here, not in the worker, for the loader to deliver the next
         * frame, so its preparation overlaps the current emission. */
        status = SIXEL_FALSE;
        prepare_started = 0;
        if (slot->prepare_lease.threads != 0) {
            sixel_palette_lease_enter(&slot->prepare_lease, &clone_policy,
                &clone_budget);
        }
        if (sixel_encoder_frame_pipeline_take(ahead->pipeline, 1,
                &slot->frame, &slot->metadata) == 1) {
            if (ahead->pipeline->playback != NULL)
                prepare_started = sixel_timer_monotonic();
            sixel_encoder_pipeline_slot_bind(ahead->pipeline, slot);
            status = slot->bind_status;
            /* The worker reports a cancelled frame in order. */
            if (slot->metadata.cancelled != 0) {
                status = SIXEL_FALSE;
            }
        }
        /* Changing AUTO coordinates would race the preceding emission.
         * Keep this frame queued locally, but resolve and prepare it only
         * after the owner has finished that emission. Same-space streams
         * retain their usual overlap without a per-frame settings write. */
        if (SIXEL_SUCCEEDED(status) &&
                sixel_encoder_frame_working_geometry(ahead->encoder,
                    slot->work_frame) != ahead->encoder->working) {
            status = SIXEL_FALSE;
        }
        /* Without a pristine copy a missed prediction could not be
         * repaired, so leave such a frame to serial preparation. */
        if (SIXEL_SUCCEEDED(status)) {
            status = sixel_encoder_pipeline_slot_save_source(ahead->pipeline,
                                                              slot);
        }
        if (slot->prepare_lease.threads != 0) {
            sixel_thread_budget_leave(&clone_budget);
            sixel_thread_budget_leave(&clone_policy);
        }
        if (SIXEL_SUCCEEDED(status)) {
            if (ahead->encoder->prepare_test_hooks != NULL &&
                    ahead->encoder->prepare_test_hooks->begin != NULL) {
                ahead->encoder->prepare_test_hooks->begin(
                    ahead->encoder->prepare_test_hooks->context,
                    slot->metadata.sequence);
            }
            slot->job->delta_alpha_key = ahead->alpha_key;
            if (ahead->encoder->prepare_test_hooks != NULL &&
                    ahead->encoder->prepare_test_hooks->predict_key != NULL) {
                slot->job->delta_alpha_key =
                    ahead->encoder->prepare_test_hooks->predict_key(
                        ahead->encoder->prepare_test_hooks->context,
                        slot->metadata.sequence, ahead->alpha_key);
            }
            slot->status = sixel_encoder_pipeline_prepare_job(
                ahead->pipeline, slot->job, slot->work_frame,
                &slot->metadata, &slot->prepare_lease, ahead->auto_latest);
            if (SIXEL_FAILED(slot->status)) {
                sixel_status_take_message(&slot->message);
            }
            slot->prepared = slot->status != SIXEL_FALSE ||
                slot->job->active != 0;
            if (ahead->encoder->prepare_test_hooks != NULL &&
                    ahead->encoder->prepare_test_hooks->complete != NULL) {
                ahead->encoder->prepare_test_hooks->complete(
                    ahead->encoder->prepare_test_hooks->context,
                    slot->metadata.sequence, slot->status);
            }
        } else if (slot->source != NULL) {
            sixel_frame_unref(slot->source);
            slot->source = NULL;
        }

        if (prepare_started > 0 && slot->prepared &&
                slot->status == SIXEL_OK) {
            /* The loader wait precedes preparation and has no owner here. */
            slot->metadata.stages.prepare_seconds =
                sixel_timer_monotonic() - prepare_started;
            slot->metadata.stages.valid |= SIXEL_PLAYBACK_STAGE_PREPARE;
        }
        sixel_palette_lease_release(&slot->prepare_lease);
        sixel_mutex_lock(&ahead->mutex);
        ahead->requested = 0;
        sixel_cond_broadcast(&ahead->cond);
        sixel_mutex_unlock(&ahead->mutex);
    }

    sixel_thread_budget_leave(&policy_scope);
    return 0;
}

static void
sixel_encoder_prepare_ahead_request(sixel_encoder_prepare_ahead_t *ahead,
                                    sixel_encoder_pipeline_slot_t *slot,
                                    int alpha_key, int auto_latest)
{
    sixel_mutex_lock(&ahead->mutex);
    ahead->slot = slot;
    ahead->alpha_key = alpha_key;
    ahead->auto_latest = auto_latest;
    ahead->requested = 1;
    sixel_cond_broadcast(&ahead->cond);
    sixel_mutex_unlock(&ahead->mutex);
}

static void
sixel_encoder_prepare_ahead_wait(sixel_encoder_prepare_ahead_t *ahead)
{
    sixel_mutex_lock(&ahead->mutex);
    while (ahead->requested != 0) {
        sixel_cond_wait(&ahead->cond, &ahead->mutex);
    }
    sixel_mutex_unlock(&ahead->mutex);
}

static void
sixel_encoder_prepare_ahead_stop(sixel_encoder_prepare_ahead_t *ahead)
{
    if (ahead->started == 0) {
        return;
    }
    sixel_mutex_lock(&ahead->mutex);
    ahead->exiting = 1;
    sixel_cond_broadcast(&ahead->cond);
    sixel_mutex_unlock(&ahead->mutex);
    sixel_thread_join(&ahead->thread);
    sixel_cond_destroy(&ahead->cond);
    sixel_mutex_destroy(&ahead->mutex);
    ahead->started = 0;
}

static SIXELSTATUS
sixel_encoder_prepare_ahead_start(sixel_encoder_prepare_ahead_t *ahead,
                                  sixel_encoder_frame_pipeline_t *pipeline)
{
    memset(ahead, 0, sizeof(*ahead));
    (void)sixel_threading_policy_capture(&ahead->policy, 0);
    ahead->pipeline = pipeline;
    ahead->encoder = pipeline->encoder;
    ahead->output = pipeline->output;
    if (sixel_mutex_init(&ahead->mutex) != 0) {
        return SIXEL_RUNTIME_ERROR;
    }
    if (sixel_cond_init(&ahead->cond) != 0) {
        sixel_mutex_destroy(&ahead->mutex);
        return SIXEL_RUNTIME_ERROR;
    }
    if (sixel_thread_create(&ahead->thread, sixel_encoder_prepare_ahead_main,
                            ahead) != SIXEL_OK) {
        sixel_cond_destroy(&ahead->cond);
        sixel_mutex_destroy(&ahead->mutex);
        return SIXEL_RUNTIME_ERROR;
    }
    ahead->started = 1;
    return SIXEL_OK;
}

/* Returns nonzero when playback ran; zero leaves it to the serial worker. */
static int
sixel_encoder_frame_pipeline_run_ahead(
    sixel_encoder_frame_pipeline_t *pipeline)
{
    sixel_encoder_t *encoder;
    sixel_encoder_prepare_ahead_t ahead;
    sixel_encoder_pipeline_slot_t slots[2];
    sixel_encoder_pipeline_slot_t *current;
    sixel_encoder_pipeline_slot_t *next;
    sixel_encoder_pipeline_slot_t *swap;
    SIXELSTATUS status;
    int have_current;
    int have_next;
    int index;
    int redo;
    int auto_boundary;
    double auto_completed, emit_started;

    encoder = pipeline->encoder;
    memset(slots, 0, sizeof(slots));
    for (index = 0; index < 2; ++index) {
        slots[index].job = (sixel_encoder_frame_job_t *)
            sixel_allocator_malloc(encoder->allocator,
                                   sizeof(sixel_encoder_frame_job_t));
        if (slots[index].job == NULL) {
            while (index-- > 0) {
                sixel_allocator_free(encoder->allocator, slots[index].job);
            }
            return 0;
        }
        slots[index].job->active = 0;
    }
    if (SIXEL_FAILED(sixel_encoder_prepare_ahead_start(&ahead, pipeline))) {
        for (index = 0; index < 2; ++index) {
            sixel_allocator_free(encoder->allocator, slots[index].job);
        }
        return 0;
    }

    current = &slots[0];
    next = &slots[1];
    have_current = 0;
    status = SIXEL_OK;
    for (;;) {
        if (have_current == 0) {
            if (sixel_encoder_frame_pipeline_take(pipeline, 1,
                    &current->frame, &current->metadata) != 1) {
                break;
            }
            sixel_encoder_pipeline_slot_bind(pipeline, current);
        }
        have_current = 0;
        if (sixel_encoder_playback_frame_cancelled(
                pipeline, &current->metadata)) {
            sixel_encoder_pipeline_slot_discard(pipeline, current,
                SIXEL_INTERRUPTED);
            continue;
        }
        if (SIXEL_FAILED(current->bind_status)) {
            status = current->bind_status;
            sixel_encoder_pipeline_slot_discard(pipeline, current, status);
            sixel_encoder_frame_pipeline_request_stop(
                pipeline,
                status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_CLONE_FAILED);
            break;
        }
        status = sixel_encoder_operation_enter(encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (status == SIXEL_OK) {
            status = sixel_encoder_playback_frame_begin(pipeline,
                                                        &current->metadata);
            if (status != SIXEL_OK) {
                sixel_encoder_operation_leave(encoder);
            }
        }
        if (status != SIXEL_OK) {
            sixel_encoder_pipeline_slot_discard(pipeline, current, status);
            sixel_encoder_frame_pipeline_request_stop(pipeline, status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR);
            break;
        }

        /* Preparation or a retry performed by the emitter belongs to its
         * service interval, not to the prepare-ahead worker. */
        emit_started = pipeline->playback != NULL
            ? sixel_timer_monotonic() : 0;
        /* The previous frame has published its history; check the
         * reservation the helper predicted for this frame. */
        redo = 0;
        if (current->prepared != 0 &&
                (current->job->delta_alpha_key !=
                    sixel_encoder_6delta_reserves_alpha_key(encoder) ||
                 (current->job->context.latest &&
                  (current->job->context.configuration_revision !=
                       encoder->configuration_revision ||
                   (current->job->context.own_palette != NULL &&
                    !sixel_palette_store_job_current(
                        current->job->context.own_palette)))))) {
            redo = 1;
            if (encoder->prepare_test_hooks != NULL &&
                    encoder->prepare_test_hooks->retry != NULL) {
                encoder->prepare_test_hooks->retry(
                    encoder->prepare_test_hooks->context,
                    current->metadata.sequence);
            }
            if (current->job->active != 0) {
                (void)sixel_encoder_frame_job_release(current->job,
                                                      SIXEL_OK, 0);
            }
            sixel_status_dispose_message(&current->message);
            memset(&current->message, 0, sizeof(current->message));
            if (current->work_is_clone) {
                sixel_frame_unref(current->work_frame);
            }
            current->work_frame = current->source;
            current->work_is_clone = 1;
            current->source = NULL;
            current->prepared = 0;
        }
        if (current->prepared == 0) {
            current->job->delta_alpha_key = -1;
            current->status = sixel_encoder_pipeline_prepare_job(
                pipeline, current->job, current->work_frame,
                &current->metadata, NULL, pipeline->palette_auto.effective);
            /* A repaired prediction establishes this frame's own baseline;
             * an older compatible palette cannot replace that repair. */
            current->job->context.own_required = redo;
        } else if (SIXEL_FAILED(current->status)) {
            sixel_status_restore_message(&current->message);
        }

        status = current->status;
        have_next = 0;
        if (SIXEL_SUCCEEDED(status)) {
            /* A successful emission leaves the history active whenever
             * 6delta retains it. */
            /* A bypass must cut the epoch before future admission. */
            auto_boundary = sixel_encoder_auto_boundary(pipeline,
                current->job);
            if (!auto_boundary &&
                    (pipeline->palette_store == NULL ||
                     (current->job->context.auto_eligible &&
                      !current->job->context.latest) ||
                    (current->job->context.latest &&
                     current->job->context.own_started &&
                     sixel_palette_scheduler_acquire(
                        &pipeline->palette_scheduler,
                        SIXEL_PALETTE_LANE_PREPARE, 0,
                        &next->prepare_lease)))) {
                sixel_encoder_prepare_ahead_request(
                    &ahead, next,
                    sixel_encoder_6delta_accumulation_requested(encoder),
                    sixel_planner_feedback_palette_next(
                        &pipeline->palette_auto));
                have_next = 1;
            }
            status = sixel_encoder_frame_job_emit(current->job);
            if (status == SIXEL_OK && pipeline->playback != NULL) {
                current->metadata.stages.emit_seconds =
                    sixel_timer_monotonic() - emit_started;
                current->metadata.stages.valid |= SIXEL_PLAYBACK_STAGE_EMIT;
                sixel_encoder_playback_record_geometry(&current->metadata,
                    &current->job->context);
            }
        } else {
            encoder->sixdelta_refinement_needed = 0;
            encoder->sixdelta_painted_pixels = 0u;
        }
        if (current->job->active != 0) {
            status = sixel_encoder_frame_job_finish(current->job, status);
        }
        auto_completed = current->job->context.auto_eligible
            ? sixel_timer_monotonic() : 0.0;
        current->metadata.palette_sequence =
            current->job->context.latest || status == SIXEL_OK
                ? current->job->context.palette_sequence : 0;
        if (status != SIXEL_OK) {
            sixel_encoder_frame_pipeline_request_stop(pipeline, status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR);
        }
        sixel_encoder_auto_complete(pipeline, current->job, status,
            auto_completed);
        sixel_encoder_playback_frame_done(pipeline, &current->metadata,
                                          status, 1);
        if (have_next != 0) {
            sixel_encoder_prepare_ahead_wait(&ahead);
        }
        sixel_encoder_operation_leave(encoder);
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_ENCODED,
            current->metadata.frame_no,
            current->metadata.loop_no,
            status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        sixel_encoder_pipeline_slot_clear(current);
        if (status != SIXEL_OK) {
            sixel_encoder_frame_pipeline_request_stop(
                pipeline,
                status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR);
            break;
        }
        if (have_next != 0 && next->frame != NULL) {
            swap = current;
            current = next;
            next = swap;
            have_current = 1;
        }
    }

    sixel_encoder_prepare_ahead_stop(&ahead);
    for (index = 0; index < 2; ++index) {
        /* The helper has joined; retire preparation before the callback. */
        sixel_encoder_pipeline_slot_discard(pipeline, &slots[index],
            SIXEL_INTERRUPTED);
        sixel_allocator_free(encoder->allocator, slots[index].job);
    }
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_EXIT,
        -1,
        -1,
        status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    return 1;
}
#include "encoder-playback-deferred.inc.h"
#endif  /* SIXEL_ENABLE_THREADS */

static int
sixel_encoder_frame_pipeline_worker_body(void *priv)
{
    sixel_encoder_frame_pipeline_t *pipeline;
    sixel_frame_t *frame;
    sixel_frame_t *work_frame;
    sixel_encoder_frame_handoff_meta_t metadata;
    SIXELSTATUS status;
    int need_clone;

    pipeline = (sixel_encoder_frame_pipeline_t *)priv;
    frame = NULL;
    work_frame = NULL;
    memset(&metadata, 0, sizeof(metadata));
    status = SIXEL_OK;
    need_clone = 0;

    if (pipeline == NULL || pipeline->encoder == NULL) {
        return 0;
    }

    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_START,
        -1,
        -1,
        SIXEL_OK,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
#if SIXEL_ENABLE_THREADS
    if (sixel_encoder_pipeline_prepare_ahead_eligible(pipeline)
            && (sixel_encoder_frame_pipeline_run_deferred(pipeline) ||
                sixel_encoder_frame_pipeline_run_ahead(pipeline))) {
        return 0;
    }
#endif

    for (;;) {
        sixel_mutex_lock(&pipeline->mutex);
        while (pipeline->queue_count == 0
               && pipeline->loader_done == 0
               && pipeline->worker_status == SIXEL_OK) {
            sixel_encoder_handoff_trace_emit(
                pipeline,
                SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_WAIT,
                -1,
                -1,
                pipeline->worker_status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
            sixel_cond_wait(&pipeline->cond, &pipeline->mutex);
        }
        if (pipeline->worker_status != SIXEL_OK) {
            sixel_encoder_handoff_trace_emit(
                pipeline,
                SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_BREAK,
                -1,
                -1,
                pipeline->worker_status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
            sixel_mutex_unlock(&pipeline->mutex);
            break;
        }
        if (pipeline->queue_count == 0) {
            sixel_encoder_handoff_trace_emit(
                pipeline,
                SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_BREAK,
                -1,
                -1,
                pipeline->worker_status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
            sixel_mutex_unlock(&pipeline->mutex);
            break;
        }
        frame = pipeline->queue[pipeline->queue_head];
        pipeline->queue[pipeline->queue_head] = NULL;
        metadata = pipeline->queue_meta[pipeline->queue_head];
        memset(&pipeline->queue_meta[pipeline->queue_head],
               0,
               sizeof(pipeline->queue_meta[pipeline->queue_head]));
        pipeline->queue_head = (pipeline->queue_head + 1)
            % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS;
        --pipeline->queue_count;
        sixel_cond_broadcast(&pipeline->cond);
        sixel_mutex_unlock(&pipeline->mutex);

        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_POP,
            metadata.frame_no,
            metadata.loop_no,
            SIXEL_OK,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        if (sixel_encoder_playback_frame_cancelled(pipeline, &metadata)) {
            sixel_encoder_playback_frame_done(pipeline, &metadata,
                                              SIXEL_INTERRUPTED, 0);
            sixel_frame_unref(frame);
            frame = NULL;
            continue;
        }
        if (pipeline->presentation != NULL) {
            status = sixel_encoder_present_frame(pipeline->encoder, frame,
                &metadata, pipeline->presentation);
            sixel_frame_unref(frame);
            frame = NULL;
            goto frame_encoded;
        }
        status = sixel_encoder_operation_enter(pipeline->encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (status == SIXEL_OK) {
            status = sixel_encoder_playback_frame_begin(pipeline, &metadata);
            if (status != SIXEL_OK) {
                sixel_encoder_operation_leave(pipeline->encoder);
            }
        }
        if (status != SIXEL_OK) {
            sixel_encoder_playback_frame_done(pipeline, &metadata, status, 0);
            sixel_frame_unref(frame);
            frame = NULL;
            sixel_encoder_frame_pipeline_request_stop(pipeline, status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR);
            break;
        }
        need_clone = 0;
        work_frame = frame;
        if (sixel_encoder_frame_get_handoff_shareable(frame) != 0 &&
            metadata.needs_preplan_clone != 0) {
            status = sixel_encoder_frame_clone(
                frame,
                pipeline->encoder->allocator,
                &work_frame);
            if (SIXEL_FAILED(status)) {
                sixel_frame_unref(frame);
                frame = NULL;
                sixel_encoder_operation_leave(pipeline->encoder);
                sixel_encoder_playback_frame_done(pipeline, &metadata,
                                                  status, 0);
                sixel_encoder_frame_pipeline_request_stop(
                    pipeline,
                    status,
                    SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_CLONE_FAILED);
                break;
            }
            need_clone = 1;
            sixel_encoder_handoff_trace_emit(
                pipeline,
                SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_CLONE_FALLBACK_ENABLED,
                metadata.frame_no,
                metadata.loop_no,
                SIXEL_OK,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        }
        status = sixel_encoder_pipeline_encode_frame(pipeline, work_frame,
                                                     &metadata);
        if (status != SIXEL_OK) {
            sixel_encoder_frame_pipeline_request_stop(pipeline, status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR);
        }
        sixel_encoder_playback_frame_done(pipeline, &metadata, status, 1);
        if (need_clone != 0) {
            sixel_frame_unref(work_frame);
            work_frame = NULL;
        }
        sixel_frame_unref(frame);
        frame = NULL;
        sixel_encoder_operation_leave(pipeline->encoder);
frame_encoded:
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_ENCODED,
            metadata.frame_no,
            metadata.loop_no,
            status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        if (status != SIXEL_OK) {
            sixel_encoder_frame_pipeline_request_stop(
                pipeline,
                status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_WORKER_ERROR);
            break;
        }
    }

    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_WORKER_EXIT,
        -1,
        -1,
        status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    return 0;
}

/* Mark the worker gone so playback waits cannot outlive it. */
static int
sixel_encoder_frame_pipeline_worker(void *priv)
{
    sixel_thread_budget_scope_t policy_scope;
    sixel_encoder_frame_pipeline_t *pipeline;
    int result;

    pipeline = (sixel_encoder_frame_pipeline_t *)priv;
    sixel_threading_policy_enter(&policy_scope, &pipeline->policy);
    result = sixel_encoder_frame_pipeline_worker_body(priv);
    sixel_thread_budget_leave(&policy_scope);
    if (pipeline != NULL && pipeline->initialized != 0) {
        sixel_mutex_lock(&pipeline->mutex);
        pipeline->worker_exited = 1;
        sixel_cond_broadcast(&pipeline->cond);
        sixel_mutex_unlock(&pipeline->mutex);
    }

    return result;
}


static SIXELSTATUS
sixel_encoder_frame_pipeline_init(sixel_encoder_frame_pipeline_t *pipeline,
                                  sixel_encoder_t *encoder,
                                  sixel_output_t *output, int playback)
{
    int i;
#if SIXEL_ENABLE_THREADS
    SIXELSTATUS status;
    int result;
#endif

    if (pipeline == NULL || encoder == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    for (i = 0; i < SIXEL_ENCODER_FRAME_PIPELINE_SLOTS; ++i) {
        pipeline->queue[i] = NULL;
        memset(&pipeline->queue_meta[i], 0, sizeof(pipeline->queue_meta[i]));
    }
    if (!sixel_threading_policy_capture(&pipeline->policy, 0)) {
        sixel_threading_policy_resolve(&encoder->threading, 0,
                                       &pipeline->policy);
    }
    pipeline->encoder = encoder;
    pipeline->output = output;
    pipeline->next_sequence = 0;
    pipeline->palette_store = NULL;
    pipeline->independent = 0;
    pipeline->queue_controller = NULL;
    sixel_planner_feedback_palette_init(&pipeline->palette_auto);
    pipeline->auto_completed_at = 0.0;
    pipeline->auto_emit_end = 0.0;
    pipeline->worker_status = SIXEL_OK;
    pipeline->queue_head = 0;
    pipeline->queue_tail = 0;
    pipeline->queue_count = 0;
    pipeline->initialized = 0;
    pipeline->started = 0;
    pipeline->loader_done = 0;
    pipeline->queue_limit = (int)pipeline->policy.options.load_depth;
    pipeline->worker_exited = 0;
    pipeline->playback = NULL;
    pipeline->handoff_mode = SIXEL_ENCODER_HANDOFF_UNDECIDED;

    /* A threadless pipeline uses serial handoff from the start. */
#if !SIXEL_ENABLE_THREADS
    (void)playback;
    pipeline->handoff_mode = SIXEL_ENCODER_HANDOFF_SERIAL;
    return SIXEL_OK;
#else
    status = SIXEL_OK;
    result = sixel_mutex_init(&pipeline->mutex);
    if (result != 0) {
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }
    result = sixel_cond_init(&pipeline->cond);
    if (result != 0) {
        sixel_mutex_destroy(&pipeline->mutex);
        status = SIXEL_RUNTIME_ERROR;
        goto end;
    }
    pipeline->initialized = 1;
    if ((pipeline->policy.options.palette == SIXEL_THREADING_PALETTE_LATEST ||
         pipeline->policy.options.palette == SIXEL_THREADING_PALETTE_AUTO) &&
            !encoder->fstatic &&
            (encoder->gpu_policy == SIXEL_GPU_POLICY_OFF ||
             sixel_encoder_gpu_kmeans(encoder) ||
             (playback &&
              pipeline->policy.options.palette == SIXEL_THREADING_PALETTE_LATEST
              && !encoder->prefer_float32 &&
              encoder->working->space == SIXEL_COLORSPACE_SRGB &&
              encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY))
            && !encoder->fdrcs &&
            encoder->presentation == NULL &&
            encoder->progressive_context == NULL && !encoder->fuse_macro &&
            encoder->macro_number < 0 &&
            encoder->color_option == SIXEL_COLOR_OPTION_DEFAULT) {
        status = sixel_palette_scheduler_init(&pipeline->palette_scheduler,
            &pipeline->policy);
        if (status != SIXEL_OK) {
            goto end;
        }
        if (pipeline->palette_scheduler.enabled) {
            status = sixel_palette_store_new(&pipeline->palette_store,
                encoder->allocator);
        }
        if (pipeline->palette_store == NULL) {
            sixel_palette_scheduler_destroy(&pipeline->palette_scheduler);
        }
    }

end:
    return status;
#endif  /* !SIXEL_ENABLE_THREADS */
}


static void
sixel_encoder_frame_pipeline_dispose(sixel_encoder_frame_pipeline_t *pipeline)
{
    int i;

    i = 0;

    if (pipeline == NULL || pipeline->initialized == 0) {
        return;
    }

    for (i = 0; i < SIXEL_ENCODER_FRAME_PIPELINE_SLOTS; ++i) {
        if (pipeline->queue[i] != NULL) {
            sixel_frame_unref(pipeline->queue[i]);
            pipeline->queue[i] = NULL;
        }
        memset(&pipeline->queue_meta[i], 0, sizeof(pipeline->queue_meta[i]));
    }

    if (pipeline->palette_store != NULL) {
        if (pipeline->policy.options.palette == SIXEL_THREADING_PALETTE_AUTO) {
            sixel_trace_topic_message("palette_auto_summary",
                "LSXAUTOSUM1|probes=%u|switches=%u|chosen=%s|probe=%d|"
                "transitions=%u",
                pipeline->palette_auto.probes,
                pipeline->palette_auto.switches,
                pipeline->palette_auto.chosen ? "latest" : "frame",
                pipeline->palette_auto.probe,
                pipeline->palette_auto.transitions);
        }
        sixel_palette_store_free(pipeline->palette_store);
        pipeline->palette_store = NULL;
        sixel_palette_scheduler_destroy(&pipeline->palette_scheduler);
    }
    sixel_cond_destroy(&pipeline->cond);
    sixel_mutex_destroy(&pipeline->mutex);
    pipeline->initialized = 0;
    pipeline->started = 0;
    pipeline->handoff_mode = SIXEL_ENCODER_HANDOFF_SERIAL;
}


static SIXELSTATUS
sixel_encoder_frame_pipeline_enqueue(sixel_encoder_frame_pipeline_t *pipeline,
                                     sixel_frame_t *frame)
{
    SIXELSTATUS status;
    sixel_frame_t *queue_frame;
    sixel_encoder_frame_handoff_meta_t metadata;
    int cancel_requested;

    status = SIXEL_OK;
    queue_frame = NULL;
    /* Loader frames share the queue with playback submissions, but have no
     * playback options or cancellation request. Initialize the whole record
     * so the worker never treats stack contents as a cancelled frame. */
    memset(&metadata, 0, sizeof(metadata));
    cancel_requested = 0;

    if (pipeline == NULL || frame == NULL || pipeline->initialized == 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    metadata.frame_no = sixel_frame_get_frame_no(frame);
    metadata.loop_no = sixel_frame_get_loop_no(frame);
    metadata.delay = sixel_frame_get_delay(frame);
    metadata.multiframe = sixel_frame_get_multiframe(frame);
    metadata.sequence = ++pipeline->next_sequence;

    if (sixel_encoder_frame_get_handoff_shareable(frame) != 0) {
        metadata.needs_preplan_clone =
            sixel_encoder_handoff_needs_preplan_clone(pipeline->encoder,
                                                      frame);
        queue_frame = frame;
        sixel_frame_ref(queue_frame);
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_BY_REF,
            metadata.frame_no,
            metadata.loop_no,
            SIXEL_OK,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    } else {
        status = sixel_encoder_frame_clone(frame,
                                           pipeline->encoder->allocator,
                                           &queue_frame);
        if (SIXEL_FAILED(status)) {
            sixel_encoder_handoff_trace_emit(
                pipeline,
                SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_CLONE_FAILED,
                metadata.frame_no,
                metadata.loop_no,
                status,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
            return status;
        }
    }

    if (sixel_encoder_is_cancel_requested(pipeline->encoder) != 0) {
        status = SIXEL_INTERRUPTED;
        sixel_encoder_frame_pipeline_request_stop(
            pipeline,
            status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_BEFORE_LOCK);
        sixel_frame_unref(queue_frame);
        return status;
    }

    sixel_mutex_lock(&pipeline->mutex);
    if (sixel_encoder_is_cancel_requested(pipeline->encoder) != 0) {
        cancel_requested = 1;
    }
    if (cancel_requested != 0) {
        sixel_encoder_frame_pipeline_request_stop_locked(
            pipeline,
            SIXEL_INTERRUPTED,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_PREWAIT);
    }
    while (pipeline->queue_count >= pipeline->queue_limit
           && pipeline->worker_status == SIXEL_OK) {
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_WAIT,
            metadata.frame_no,
            metadata.loop_no,
            pipeline->worker_status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        sixel_cond_wait(&pipeline->cond, &pipeline->mutex);
        if (sixel_encoder_is_cancel_requested(pipeline->encoder) != 0) {
            sixel_encoder_frame_pipeline_request_stop_locked(
                pipeline,
                SIXEL_INTERRUPTED,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_ENQUEUE_CANCEL_WAIT);
            break;
        }
    }
    if (pipeline->worker_status != SIXEL_OK) {
        status = pipeline->worker_status;
        sixel_mutex_unlock(&pipeline->mutex);
        sixel_frame_unref(queue_frame);
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_ABORT,
            metadata.frame_no,
            metadata.loop_no,
            status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        return status;
    }

    pipeline->queue[pipeline->queue_tail] = queue_frame;
    pipeline->queue_meta[pipeline->queue_tail] = metadata;
    pipeline->queue_tail = (pipeline->queue_tail + 1)
        % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS;
    ++pipeline->queue_count;
    sixel_cond_signal(&pipeline->cond);
    sixel_mutex_unlock(&pipeline->mutex);
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENQUEUE_OK,
        metadata.frame_no,
        metadata.loop_no,
        SIXEL_OK,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);

    return status;
}


static SIXELSTATUS
sixel_encoder_frame_pipeline_finish(sixel_encoder_frame_pipeline_t *pipeline)
{
    SIXELSTATUS status;
    int started;
    int queue_count;
    int loader_done;
    SIXELSTATUS worker_status;
    int cancel_requested;

    status = SIXEL_OK;
    started = 0;
    queue_count = 0;
    loader_done = 0;
    worker_status = SIXEL_OK;
    cancel_requested = 0;

    if (pipeline == NULL || pipeline->initialized == 0) {
        return SIXEL_OK;
    }

    sixel_mutex_lock(&pipeline->mutex);
    started = pipeline->started;
    queue_count = pipeline->queue_count;
    loader_done = pipeline->loader_done;
    worker_status = pipeline->worker_status;
    if (sixel_encoder_is_cancel_requested(pipeline->encoder) != 0
        && pipeline->worker_status == SIXEL_OK) {
        cancel_requested = 1;
        sixel_encoder_frame_pipeline_request_stop_locked(
            pipeline,
            SIXEL_INTERRUPTED,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_FINISH_CANCEL);
    } else {
        pipeline->loader_done = 1;
        sixel_cond_broadcast(&pipeline->cond);
    }
    loader_done = pipeline->loader_done;
    worker_status = pipeline->worker_status;
    sixel_mutex_unlock(&pipeline->mutex);
    (void)started;
    (void)queue_count;
    (void)loader_done;
    (void)cancel_requested;
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_BEGIN,
        -1,
        -1,
        worker_status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);

    if (started != 0) {
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_JOIN_WAIT,
            -1,
            -1,
            SIXEL_OK,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        sixel_thread_join(&pipeline->thread);
        pipeline->started = 0;
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_JOIN_DONE,
            -1,
            -1,
            SIXEL_OK,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    }

    sixel_mutex_lock(&pipeline->mutex);
    status = pipeline->worker_status;
    sixel_mutex_unlock(&pipeline->mutex);
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_FINISH_END,
        -1,
        -1,
        status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);

    return status;
}


/* called when image loader component load a image frame */
static SIXELSTATUS
sixel_encoder_load_callback_resolve_handoff(
    sixel_encoder_frame_pipeline_t *pipeline,
    sixel_encoding_planner_t *planner,
    sixel_encoder_t *encoder,
    sixel_frame_t *frame)
{
    SIXELSTATUS status;
    int allow_loader_pipeline;
    int result;
    int frame_no;
    int loop_no;

    status = SIXEL_OK;
    allow_loader_pipeline = 0;
    result = 0;
    frame_no = 0;
    loop_no = 0;

    if (pipeline == NULL || encoder == NULL || frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (pipeline->handoff_mode != SIXEL_ENCODER_HANDOFF_UNDECIDED) {
        return SIXEL_OK;
    }

    frame_no = sixel_frame_get_frame_no(frame);
    loop_no = sixel_frame_get_loop_no(frame);
    if (planner != NULL) {
        sixel_encoding_planner_reset_for_frame(planner);
        sixel_encoding_planner_plan(planner, encoder, frame);
        allow_loader_pipeline = sixel_encoding_planner_update_loader_handoff(
            planner,
            encoder,
            frame);
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_PLANNER,
            frame_no,
            loop_no,
            SIXEL_OK,
            allow_loader_pipeline != 0
                ? SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE
                : SIXEL_ENCODER_HANDOFF_TRACE_REASON_PLANNER_DISALLOW);
    }

    if (allow_loader_pipeline != 0) {
        pipeline->handoff_mode = SIXEL_ENCODER_HANDOFF_PIPELINE;
        result = sixel_thread_create(&pipeline->thread,
                                     sixel_encoder_frame_pipeline_worker,
                                     pipeline);
        if (result == 0) {
            pipeline->started = 1;
            status = SIXEL_OK;
        } else {
            pipeline->handoff_mode = SIXEL_ENCODER_HANDOFF_SERIAL;
            status = SIXEL_RUNTIME_ERROR;
        }
    } else {
        pipeline->handoff_mode = SIXEL_ENCODER_HANDOFF_SERIAL;
        status = SIXEL_OK;
    }

    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_HANDOFF_DECIDE,
        frame_no,
        loop_no,
        status,
        result == 0
            ? (allow_loader_pipeline != 0
                ? SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE
                : SIXEL_ENCODER_HANDOFF_TRACE_REASON_PLANNER_DISALLOW)
            : SIXEL_ENCODER_HANDOFF_TRACE_REASON_THREAD_CREATE_FAILED);

    return SIXEL_OK;
}

static SIXELSTATUS
sixel_encoder_load_callback_dispatch(
    sixel_encoder_load_context_t *context,
    sixel_frame_t *frame)
{
    sixel_encoder_frame_pipeline_t *pipeline;
    sixel_encoder_t *encoder;
    sixel_encoder_frame_handoff_meta_t metadata;
    SIXELSTATUS status;
    int frame_no;
    int loop_no;

    pipeline = NULL;
    encoder = NULL;
    status = SIXEL_OK;
    frame_no = 0;
    loop_no = 0;

    if (context == NULL || frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    pipeline = &context->frame_pipeline;
    encoder = context->encoder;
    if (encoder == NULL || pipeline == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    frame_no = sixel_frame_get_frame_no(frame);
    loop_no = sixel_frame_get_loop_no(frame);
    if (pipeline->handoff_mode == SIXEL_ENCODER_HANDOFF_PIPELINE) {
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENQUEUE_REQUEST,
            frame_no,
            loop_no,
            SIXEL_OK,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        status = sixel_encoder_frame_pipeline_enqueue(pipeline, frame);
        sixel_encoder_handoff_trace_emit(
            pipeline,
            SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENQUEUE_RESULT,
            frame_no,
            loop_no,
            status,
            SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
        return status;
    }

    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_SERIAL_START,
        frame_no,
        loop_no,
        SIXEL_OK,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    if (context->presentation.repair != NULL) {
        status = sixel_encoder_present_frame(encoder, frame, NULL,
            &context->presentation);
    } else {
        status = sixel_encoder_operation_enter(encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (status == SIXEL_OK) {
            memset(&metadata, 0, sizeof(metadata));
            metadata.frame_no = frame_no;
            metadata.loop_no = loop_no;
            metadata.delay = sixel_frame_get_delay(frame);
            metadata.multiframe = sixel_frame_get_multiframe(frame);
#if defined(HAVE_WEBGPU) && !SIXEL_ENABLE_THREADS
            /* Keep the serial animation's indexed core alive so the
             * GPU body admission can use the previous frame's CPU cost. */
            if (pipeline->output == NULL &&
                    encoder->gpu_policy != SIXEL_GPU_POLICY_OFF &&
                    metadata.multiframe && !encoder->fstatic &&
                    !encoder->fuse_macro && encoder->macro_number < 0 &&
                    !encoder->fdrcs) {
                status = sixel_encoder_core_create_output_from_factory(
                    &context->output, sixel_write_callback, &encoder->outfd,
                    encoder->allocator);
                pipeline->output = context->output;
            }
#endif
            if (status == SIXEL_OK) {
                metadata.sequence = ++pipeline->next_sequence;
                status = sixel_encoder_pipeline_encode_frame(pipeline, frame,
                    &metadata);
            }
            sixel_encoder_operation_leave(encoder);
        }
    }
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_SERIAL_RESULT,
        frame_no,
        loop_no,
        status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);

    return status;
}

static SIXELSTATUS
sixel_encoder_load_init_presentation(sixel_encoder_load_context_t *context)
{
    SIXELSTATUS status;

    status = sixel_presentation_init_owned(&context->presentation,
        context->encoder, context->output, context->encoder->outfd);
    if (status == SIXEL_OK) {
        context->frame_pipeline.presentation = &context->presentation;
    }
    return status;
}

/* called when image loader component load a image frame */
static SIXELSTATUS
load_image_callback(sixel_frame_t *frame, void *data)
{
    sixel_encoder_load_context_t *context;
    sixel_encoder_frame_pipeline_t *pipeline;
    sixel_encoding_planner_t *planner;
    sixel_encoder_t *encoder;
    SIXELSTATUS status;
    int frame_no;
    int loop_no;
    int deferred_outfile;

    context = (sixel_encoder_load_context_t *)data;
    pipeline = NULL;
    planner = NULL;
    encoder = NULL;
    status = SIXEL_OK;
    frame_no = 0;
    loop_no = 0;

    if (context == NULL || frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    encoder = context->encoder;
    planner = context->planner;
    pipeline = &context->frame_pipeline;
    if (encoder == NULL || pipeline == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    frame_no = sixel_frame_get_frame_no(frame);
    loop_no = sixel_frame_get_loop_no(frame);
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_ENTER,
        frame_no,
        loop_no,
        SIXEL_OK,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);

    if (sixel_encoder_is_cancel_requested(encoder) != 0) {
        if (pipeline->handoff_mode == SIXEL_ENCODER_HANDOFF_PIPELINE) {
            sixel_encoder_frame_pipeline_request_stop(
                pipeline,
                SIXEL_INTERRUPTED,
                SIXEL_ENCODER_HANDOFF_TRACE_REASON_CALLBACK_CANCEL);
        }
        return SIXEL_INTERRUPTED;
    }

    if (context->psd_trace_only != 0) {
        /*
         * PSD trace-only mode keeps loader-side diagnostics but skips frame
         * encoding and output generation to reduce per-test runtime.
         */
        return SIXEL_OK;
    }

    /* Builds without threads select serial handoff before loading starts.
     * They still need to open the destination after validating the frame. */
    deferred_outfile = encoder->defer_sixel_outfile && encoder->outfd < 0 &&
        encoder->sixel_output_path != NULL;
    if (deferred_outfile ||
            pipeline->handoff_mode == SIXEL_ENCODER_HANDOFF_UNDECIDED) {
        status = sixel_encoder_operation_enter(encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (status != SIXEL_OK) {
            return status;
        }
        if (deferred_outfile) {
            /* Let the loader and frame-specific checks reject the input
             * before a named CLI destination can be truncated. Set up the
             * sink before dispatch so the worker sees the final descriptor. */
            status = sixel_encoder_validate_output_definition_frame(encoder,
                                                                    frame);
            if (status == SIXEL_OK) {
                status = sixel_encoder_open_sixel_outfile(encoder);
            }
            if (status == SIXEL_OK && encoder->progressive_enabled) {
                status = sixel_encoder_load_init_presentation(context);
            }
        }
        if (status == SIXEL_OK) {
            status = sixel_encoder_load_callback_resolve_handoff(pipeline,
                planner, encoder, frame);
        }
        sixel_encoder_operation_leave(encoder);
    }
    if (SIXEL_FAILED(status)) {
        return status;
    }

    /*
     * Emit a stable post-handoff marker before dispatching into either
     * pipeline enqueue or serial encode paths. Tests use this token to send
     * SIGINT after handoff selection regardless of thread configuration.
     * The test runner can also opt into a direct SIGUSR1 synchronization
     * signal here so trigger delivery stays deterministic across runtimes.
     * When the runner exports sync metadata, wait for cancel so tiny inputs
     * cannot finish before the injected SIGINT reaches the callback path.
     */
    sixel_encoder_test_sigint_sync_notify_dispatch_start();
    sixel_encoder_handoff_trace_emit(
        pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_CALLBACK_DISPATCH_START,
        frame_no,
        loop_no,
        SIXEL_OK,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    sixel_encoder_test_sigint_sync_wait_for_cancel(encoder);

    return sixel_encoder_load_callback_dispatch(context, frame);
}

static int
temp_debug_enabled(void)
{
    char const *flag;

    flag = sixel_compat_getenv("_SIXEL_DEBUG_TEMP");
    if (flag == NULL || flag[0] == '\0') {
        return 0;
    }
    if (flag[0] == '0' && flag[1] == '\0') {
        return 0;
    }

    return 1;
}

static void
temp_debug_log(char const *stage,
               char const *path,
               int error_number)
{
    char error_buffer[128];
    char const *error_message;

    if (!temp_debug_enabled()) {
        return;
    }

    error_message = "";
    error_buffer[0] = '\0';
    if (error_number != 0) {
        error_message = sixel_compat_strerror(error_number,
                                              error_buffer,
                                              sizeof(error_buffer));
        if (error_message == NULL) {
            error_message = "(unknown)";
        }
    }

    (void)fprintf(stderr,
                  "debug(temp): stage=%s path=%s errno=%d message=%s\n",
                  stage != NULL ? stage : "(null)",
                  path != NULL ? path : "(null)",
                  error_number,
                  error_number != 0 ? error_message : "");
}

static void
temp_debug_log_note(char const *stage,
                    char const *note)
{
    if (!temp_debug_enabled()) {
        return;
    }

    (void)fprintf(stderr,
                  "debug(temp): stage=%s note=%s\n",
                  stage != NULL ? stage : "(null)",
                  note != NULL ? note : "(null)");
}

static int
temp_directory_is_writable(char const *tmpdir)
{
    struct stat temp_stat;
    int stat_result;
    int saved_errno;
    char note_buffer[96];
    int note_size;
    int access_mode;
    int access_result;

    if (tmpdir == NULL || tmpdir[0] == '\0') {
        temp_debug_log("tmpdir_empty", tmpdir, 0);
        return 0;
    }
    temp_debug_log("tmpdir_probe", tmpdir, 0);

    stat_result = sixel_compat_stat(tmpdir, &temp_stat);
    if (stat_result != 0 || !S_ISDIR(temp_stat.st_mode)) {
        saved_errno = errno;
        temp_debug_log("tmpdir_stat_fail", tmpdir, saved_errno);
        return 0;
    }
    note_size = sixel_compat_snprintf(note_buffer,
                                      sizeof(note_buffer),
                                      "stat_mode=0%o",
                                      (unsigned int)temp_stat.st_mode);
    if (note_size > 0 && (size_t)note_size < sizeof(note_buffer)) {
        temp_debug_log_note("tmpdir_stat_ok", note_buffer);
    }

#if defined(_WIN32)
    /*
     * MSVC's _access(..., W_OK) can report false negatives for writable
     * directories. For temp probing on Windows, existence is enough because
     * the subsequent open() path is the authoritative write check.
     */
    access_mode = F_OK;
#elif defined(W_OK)
    access_mode = W_OK;
#else
    access_mode = F_OK;
#endif
    access_result = sixel_compat_access(tmpdir, access_mode);
    if (access_result != 0) {
        saved_errno = errno;
        temp_debug_log("tmpdir_access_fail", tmpdir, saved_errno);
        return 0;
    }
    note_size = sixel_compat_snprintf(note_buffer,
                                      sizeof(note_buffer),
                                      "access_mode=%d",
                                      access_mode);
    if (note_size > 0 && (size_t)note_size < sizeof(note_buffer)) {
        temp_debug_log_note("tmpdir_access_mode", note_buffer);
    }

    temp_debug_log("tmpdir_access_ok", tmpdir, 0);
    return 1;
}

static char *
create_temp_template_with_prefix(sixel_allocator_t *allocator,
                                 char const *prefix,
                                 size_t *capacity_out)
{
    char const *tmpdir;
    size_t tmpdir_len;
    size_t prefix_len;
    size_t suffix_len;
    size_t template_len;
    char *template_path;
    int needs_separator;
    size_t maximum_tmpdir_len;
    char separator;
    int tmpdir_writable;
    char note_buffer[128];
    int note_size;
#if defined(__EMSCRIPTEN__)
    char pid_buffer[32];
    int pid_chars;
    size_t pid_len;
#endif

#if defined(_WIN32)
    /*
     * Wine test runners export host-style TMPDIR values such as
     * "/home/runner/...". MinGW mkstemp() may reject these with
     * EINVAL, so prefer native Windows temp variables first.
     */
    tmpdir = sixel_compat_getenv("TEMP");
    temp_debug_log("tmpdir_env_temp", tmpdir, 0);
    if (tmpdir == NULL || tmpdir[0] == '\0') {
        temp_debug_log_note("tmpdir_env_temp_empty", "trying TMP");
        tmpdir = sixel_compat_getenv("TMP");
        temp_debug_log("tmpdir_env_tmp", tmpdir, 0);
    }
    if (tmpdir == NULL || tmpdir[0] == '\0') {
        temp_debug_log_note("tmpdir_env_tmp_empty", "trying TMPDIR");
        tmpdir = sixel_compat_getenv("TMPDIR");
        temp_debug_log("tmpdir_env_tmpdir", tmpdir, 0);
    }
#else
    tmpdir = sixel_compat_getenv("TMPDIR");
    temp_debug_log("tmpdir_env_tmpdir", tmpdir, 0);
#endif
    if (tmpdir == NULL || tmpdir[0] == '\0') {
#if defined(_WIN32)
        tmpdir = ".";
#else
        tmpdir = "/tmp";
#endif
        temp_debug_log("tmpdir_defaulted", tmpdir, 0);
    }
    tmpdir_writable = temp_directory_is_writable(tmpdir);
    if (!tmpdir_writable) {
        temp_debug_log("tmpdir_primary_rejected", tmpdir, 0);
#if !defined(_WIN32)
        if (temp_directory_is_writable("/tmp")) {
            temp_debug_log_note("tmpdir_fallback_selected", "using /tmp");
            tmpdir = "/tmp";
        } else
#endif
        {
            temp_debug_log_note("tmpdir_fallback_selected", "using .");
            tmpdir = ".";
        }
    } else {
        temp_debug_log_note("tmpdir_primary_selected", "primary accepted");
    }
    temp_debug_log("tmpdir_selected", tmpdir, 0);

    tmpdir_len = strlen(tmpdir);
    prefix_len = 0u;
    suffix_len = 0u;
    if (prefix == NULL) {
        temp_debug_log_note("template_prefix_null", "prefix is null");
        return NULL;
    }

    prefix_len = strlen(prefix);
#if defined(__EMSCRIPTEN__)
    /*
     * Emscripten NODERAWFS environments can return the same mktemp() result
     * across parallel processes. Include the process id in the template
     * prefix so concurrent workers do not race on the same staging path.
     */
    pid_chars = sixel_compat_snprintf(pid_buffer,
                                      sizeof(pid_buffer),
                                      "%lu",
                                      (unsigned long)getpid());
    if (pid_chars <= 0 || (size_t)pid_chars >= sizeof(pid_buffer)) {
        temp_debug_log_note("template_pid_format_failed",
                            "failed to format pid component");
        return NULL;
    }
    pid_len = (size_t)pid_chars;
    suffix_len = prefix_len + 1u + pid_len + strlen("-XXXXXX");
#else
    suffix_len = prefix_len + strlen("-XXXXXX");
#endif
    maximum_tmpdir_len = (size_t)INT_MAX;
    note_size = sixel_compat_snprintf(
        note_buffer,
        sizeof(note_buffer),
        "tmpdir_len=%lu prefix_len=%lu suffix_len=%lu",
        (unsigned long)tmpdir_len,
        (unsigned long)prefix_len,
        (unsigned long)suffix_len);
    if (note_size > 0 && (size_t)note_size < sizeof(note_buffer)) {
        temp_debug_log_note("template_length_inputs", note_buffer);
    }

    if (maximum_tmpdir_len <= suffix_len + 2) {
        temp_debug_log_note("template_length_guard_fail",
                            "INT_MAX bound too small");
        return NULL;
    }
    if (tmpdir_len > maximum_tmpdir_len - (suffix_len + 2)) {
        note_size = sixel_compat_snprintf(note_buffer,
                                          sizeof(note_buffer),
                                          "tmpdir_len=%lu max=%lu",
                                          (unsigned long)tmpdir_len,
                                          (unsigned long)(
                                              maximum_tmpdir_len -
                                              (suffix_len + 2)));
        if (note_size > 0 && (size_t)note_size < sizeof(note_buffer)) {
            temp_debug_log_note("template_length_overflow", note_buffer);
        }
        return NULL;
    }
    separator = '/';
#if defined(_WIN32)
    /*
     * Prefer Windows separators for native roots (for example "." or
     * "C:\\temp"), but keep slash-only roots (for example "/tmp")
     * slash-delimited.
     */
    if (strchr(tmpdir, '\\') != NULL) {
        separator = '\\';
    } else if (strchr(tmpdir, '/') == NULL) {
        separator = '\\';
    }
#endif
    needs_separator = 1;
    if (tmpdir_len > 0) {
        if (tmpdir[tmpdir_len - 1] == '/' || tmpdir[tmpdir_len - 1] == '\\') {
            needs_separator = 0;
        }
    }
    note_size = sixel_compat_snprintf(note_buffer,
                                      sizeof(note_buffer),
                                      "needs_separator=%d separator=%c",
                                      needs_separator,
                                      separator);
    if (note_size > 0 && (size_t)note_size < sizeof(note_buffer)) {
        temp_debug_log_note("template_separator", note_buffer);
    }

    template_len = tmpdir_len + suffix_len + 2;
    note_size = sixel_compat_snprintf(note_buffer,
                                      sizeof(note_buffer),
                                      "template_len=%lu",
                                      (unsigned long)template_len);
    if (note_size > 0 && (size_t)note_size < sizeof(note_buffer)) {
        temp_debug_log_note("template_alloc_request", note_buffer);
    }
    template_path = (char *)sixel_allocator_malloc(allocator, template_len);
    if (template_path == NULL) {
        temp_debug_log("template_alloc_failed", tmpdir, errno);
        return NULL;
    }

    if (needs_separator) {
#if defined(__EMSCRIPTEN__)
        (void) snprintf(template_path, template_len,
                        "%s%c%s-%s-XXXXXX",
                        tmpdir,
                        separator,
                        prefix,
                        pid_buffer);
#else
        (void) snprintf(template_path, template_len,
                        "%s%c%s-XXXXXX", tmpdir, separator, prefix);
#endif
    } else {
#if defined(__EMSCRIPTEN__)
        (void) snprintf(template_path, template_len,
                        "%s%s-%s-XXXXXX",
                        tmpdir,
                        prefix,
                        pid_buffer);
#else
        (void) snprintf(template_path, template_len,
                        "%s%s-XXXXXX", tmpdir, prefix);
#endif
    }
    temp_debug_log("template_built", template_path, 0);

    if (capacity_out != NULL) {
        *capacity_out = template_len;
    }

    return template_path;
}


static char *
create_temp_template(sixel_allocator_t *allocator,
                     size_t *capacity_out)
{
    return create_temp_template_with_prefix(allocator,
                                            "img2sixel",
                                            capacity_out);
}


static void
clipboard_select_format(char *dest,
                        size_t dest_size,
                        char const *format,
                        char const *fallback)
{
    char const *source;
    size_t limit;

    if (dest == NULL || dest_size == 0u) {
        return;
    }

    source = fallback;
    if (format != NULL && format[0] != '\0') {
        source = format;
    }

    limit = dest_size - 1u;
    if (limit == 0u) {
        dest[0] = '\0';
        return;
    }

    (void)snprintf(dest, dest_size, "%.*s", (int)limit, source);
}


static SIXELSTATUS
clipboard_create_spool(sixel_allocator_t *allocator,
                       char const *prefix,
                       char **path_out,
                       int *fd_out)
{
    SIXELSTATUS status;
    char *template_path;
    size_t template_capacity;
    int open_flags;
#if defined(O_EXCL) && !defined(_WIN32)
    int retry_flags;
#endif
    int open_attempt;
    int open_errno;
    int fd;
    char *tmpname_result;

    status = SIXEL_FALSE;
    template_path = NULL;
    template_capacity = 0u;
    open_flags = 0;
#if defined(O_EXCL) && !defined(_WIN32)
    retry_flags = 0;
#endif
    fd = (-1);
    tmpname_result = NULL;

    template_path = create_temp_template_with_prefix(allocator,
                                                     prefix,
                                                     &template_capacity);
    if (template_path == NULL) {
        sixel_helper_set_additional_message(
            "clipboard: failed to allocate spool template.");
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    temp_debug_log("clipboard_template_allocated", template_path, 0);

    if (sixel_compat_mktemp(template_path, template_capacity) != 0) {
        temp_debug_log("clipboard_mktemp_failed", template_path, errno);
        tmpname_result = sixel_compat_tmpnam(template_path,
                                             template_capacity);
        if (tmpname_result == NULL) {
            sixel_helper_set_additional_message(
                "clipboard: failed to reserve spool template.");
            status = SIXEL_LIBC_ERROR;
            goto end;
        }
        template_capacity = strlen(template_path) + 1u;
        temp_debug_log("clipboard_tmpnam_fallback", template_path, 0);
    }

    open_flags = O_RDWR | O_CREAT | O_TRUNC;
#if defined(O_BINARY)
    open_flags |= O_BINARY;
#endif
#if defined(O_EXCL) && !defined(_WIN32)
    retry_flags = open_flags;
#endif
    /*
     * Windows CRTs can report spurious failures with O_EXCL on temp paths
     * produced by mktemp-style APIs, so keep temp spool creation on
     * O_CREAT|O_TRUNC there.
     */
#if defined(O_EXCL) && !defined(_WIN32)
    open_flags |= O_EXCL;
    retry_flags &= ~O_EXCL;
#endif
    open_attempt = 0;
    open_errno = 0;
    for (open_attempt = 0; open_attempt < 4; ++open_attempt) {
        fd = sixel_compat_open(template_path, open_flags, S_IRUSR | S_IWUSR);
#if defined(O_EXCL) && !defined(_WIN32)
        if (fd < 0
                && (errno == EBADF
                    || errno == EINVAL
                    || errno == ENOENT
                    || errno == EACCES
                    || errno == EPERM)) {
            /*
             * Some Windows CRT configurations reject O_EXCL for paths that are
             * otherwise valid. Retry without O_EXCL before treating it as
             * fatal.
             */
            fd = sixel_compat_open(template_path,
                                   retry_flags,
                                   S_IRUSR | S_IWUSR);
        }
#endif
        if (fd >= 0) {
            break;
        }
        open_errno = errno;
        temp_debug_log("clipboard_open_failed", template_path, open_errno);
        if (open_errno != EEXIST) {
            break;
        }
        /*
         * Emscripten mktemp implementations can return reused names.
         * Regenerate the path and retry when the generated file exists.
         */
        if (sixel_compat_mktemp(template_path, template_capacity) != 0) {
            temp_debug_log("clipboard_mktemp_retry_failed",
                           template_path,
                           errno);
            tmpname_result = sixel_compat_tmpnam(template_path,
                                                 template_capacity);
            if (tmpname_result == NULL) {
                sixel_helper_set_additional_message(
                    "clipboard: failed to reserve spool template.");
                status = SIXEL_LIBC_ERROR;
                goto end;
            }
            template_capacity = strlen(template_path) + 1u;
            temp_debug_log("clipboard_tmpnam_retry", template_path, 0);
        }
    }
    if (fd < 0) {
        if (open_errno != 0) {
            errno = open_errno;
        }
        sixel_helper_set_additional_message(
            "clipboard: failed to open spool file.");
        status = SIXEL_LIBC_ERROR;
        goto end;
    }

    *path_out = template_path;
    if (fd_out != NULL) {
        *fd_out = fd;
        fd = (-1);
    }

    template_path = NULL;
    status = SIXEL_OK;

end:
    if (fd >= 0) {
        (void)sixel_compat_close(fd);
    }
    if (template_path != NULL) {
        sixel_allocator_free(allocator, template_path);
    }

    return status;
}


static SIXELSTATUS
clipboard_write_file(char const *path,
                     unsigned char const *data,
                     size_t size)
{
    FILE *stream;
    size_t written;

    if (path == NULL) {
        sixel_helper_set_additional_message(
            "clipboard: spool path is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    stream = sixel_compat_fopen(path, "wb");
    if (stream == NULL) {
        sixel_helper_set_additional_message(
            "clipboard: failed to open spool file for write.");
        return SIXEL_LIBC_ERROR;
    }

    written = 0u;
    if (size > 0u && data != NULL) {
        written = fwrite(data, 1u, size, stream);
        if (written != size) {
            (void)fclose(stream);
            sixel_helper_set_additional_message(
                "clipboard: failed to write spool payload.");
            return SIXEL_LIBC_ERROR;
        }
    }

    if (fclose(stream) != 0) {
        sixel_helper_set_additional_message(
            "clipboard: failed to close spool file after write.");
        return SIXEL_LIBC_ERROR;
    }

    return SIXEL_OK;
}


static SIXELSTATUS
clipboard_read_file(char const *path,
                    unsigned char **data,
                    size_t *size)
{
    FILE *stream;
    long seek_result;
    long file_size;
    unsigned char *buffer;
    size_t read_size;

    if (data == NULL || size == NULL) {
        sixel_helper_set_additional_message(
            "clipboard: read buffer pointers are null.");
        return SIXEL_BAD_ARGUMENT;
    }

    *data = NULL;
    *size = 0u;

    if (path == NULL) {
        sixel_helper_set_additional_message(
            "clipboard: spool path is null.");
        return SIXEL_BAD_ARGUMENT;
    }

    stream = sixel_compat_fopen(path, "rb");
    if (stream == NULL) {
        sixel_helper_set_additional_message(
            "clipboard: failed to open spool file for read.");
        return SIXEL_LIBC_ERROR;
    }

    seek_result = fseek(stream, 0L, SEEK_END);
    if (seek_result != 0) {
        (void)fclose(stream);
        sixel_helper_set_additional_message(
            "clipboard: failed to seek spool file.");
        return SIXEL_LIBC_ERROR;
    }

    file_size = ftell(stream);
    if (file_size < 0) {
        (void)fclose(stream);
        sixel_helper_set_additional_message(
            "clipboard: failed to determine spool size.");
        return SIXEL_LIBC_ERROR;
    }

    seek_result = fseek(stream, 0L, SEEK_SET);
    if (seek_result != 0) {
        (void)fclose(stream);
        sixel_helper_set_additional_message(
            "clipboard: failed to rewind spool file.");
        return SIXEL_LIBC_ERROR;
    }

    if (file_size == 0) {
        buffer = NULL;
        read_size = 0u;
    } else {
        buffer = (unsigned char *)malloc((size_t)file_size);
        if (buffer == NULL) {
            (void)fclose(stream);
            sixel_helper_set_additional_message(
                "clipboard: malloc() failed for spool payload.");
            return SIXEL_BAD_ALLOCATION;
        }
        read_size = fread(buffer, 1u, (size_t)file_size, stream);
        if (read_size != (size_t)file_size) {
            free(buffer);
            (void)fclose(stream);
            sixel_helper_set_additional_message(
                "clipboard: failed to read spool payload.");
            return SIXEL_LIBC_ERROR;
        }
    }

    if (fclose(stream) != 0) {
        if (buffer != NULL) {
            free(buffer);
        }
        sixel_helper_set_additional_message(
            "clipboard: failed to close spool file after read.");
        return SIXEL_LIBC_ERROR;
    }

    *data = buffer;
    *size = read_size;

    return SIXEL_OK;
}


static SIXELSTATUS
write_png_from_sixel(char const *sixel_path,
                     char const *output_path,
                     sixel_encoder_t *encoder)
{
    SIXELSTATUS status;
    sixel_decoder_t *decoder;
    FILE *output_stream;

    status = SIXEL_FALSE;
    decoder = NULL;
    output_stream = NULL;
    sixel_encoder_log_stage(encoder,
                            NULL,
                            "main",
                            "encoder",
                            "png_decode_begin",
                            "input=%s output=%s",
                            sixel_path != NULL ? sixel_path : "(null)",
                            output_path != NULL ? output_path : "(null)");

    if (sixel_path == NULL || output_path == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    status = sixel_decoder_new(&decoder, NULL);
    if (SIXEL_FAILED(status)) {
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "png_decode_new_failed",
                                "status=%d",
                                status);
        goto end;
    }

    /* High color redefines registers after earlier pixels use them. An
     * indexed plane plus the final palette cannot represent that history;
     * resolve colors at paint time, including omitted source pixels. Keep
     * ordinary stable-palette snapshots on the indexed decoder path. */
    if (encoder->color_option == SIXEL_COLOR_OPTION_HIGHCOLOR) {
        status = sixel_decoder_setopt(decoder, SIXEL_OPTFLAG_DIRECT, NULL);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    /* Interpret the emitted values, not the source image's profile. This
     * only tags the decoded snapshot; applying another transform would
     * convert an already converted palette twice. Legacy linear/SMPTE-C
     * snapshots retain their existing sRGB decoder interpretation. */
    sixel_cdef_free(decoder->input_icc);
    decoder->input_icc = NULL;
    decoder->input_colorspace = encoder->output_color_definition;
    if (encoder->output_icc != NULL) {
        decoder->input_icc = sixel_cdef_clone(encoder->output_icc);
        decoder->input_colorspace = SIXEL_NAMED_COLOR_COUNT;
        if (decoder->input_icc == NULL) {
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
    }

    status = sixel_decoder_setopt(decoder, SIXEL_OPTFLAG_INPUT, sixel_path);
    if (SIXEL_FAILED(status)) {
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "png_decode_input_setopt_failed",
                                "status=%d",
                                status);
        goto end;
    }

    status = sixel_decoder_setopt(decoder, SIXEL_OPTFLAG_OUTPUT, output_path);
    if (SIXEL_FAILED(status)) {
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "png_decode_output_setopt_failed",
                                "status=%d",
                                status);
        goto end;
    }

    if (strcmp(output_path, "-") != 0 &&
            sixel_encoder_require_new_outfile(encoder)) {
        /* Keep the exclusively created stream open through PNG writing. */
        output_stream = sixel_compat_fopen(output_path, "wbx");
        if (output_stream == NULL) {
            status = errno == EEXIST
                ? sixel_encoder_reject_unverified_outfile()
                : SIXEL_LIBC_ERROR | (errno & 0xff);
            goto end;
        }
    }
    status = sixel_decoder_decode_to_stream(decoder, output_stream);
    if (output_stream != NULL && fclose(output_stream) != 0 &&
            SIXEL_SUCCEEDED(status)) {
        status = SIXEL_LIBC_ERROR | (errno & 0xff);
    }
    sixel_encoder_log_stage(encoder,
                            NULL,
                            "main",
                            "encoder",
                            SIXEL_FAILED(status)
                                ? "png_decode_failed"
                                : "png_decode_done",
                            "status=%d",
                            status);

end:
    sixel_decoder_unref(decoder);

    return status;
}


/* load source data from specified file and encode it to SIXEL format
 * output to encoder->outfd */
static SIXELSTATUS
sixel_encoder_encode_owned(
    sixel_encoder_t *encoder,   /* encoder object */
    char const      *filename)  /* input filename */
{
    SIXELSTATUS status = SIXEL_FALSE;
    SIXELSTATUS palette_status = SIXEL_OK;
    int fuse_palette = 1;
    sixel_loader_t *loader = NULL;
    sixel_allocator_t *encode_allocator = NULL;
    char const *png_final_path = NULL;
    char *png_temp_path = NULL;
    size_t png_temp_capacity = 0u;
#if !SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING
    char *png_tmpnam_result = NULL;
    int png_open_flags = 0;
#endif
#if defined(O_EXCL) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    int png_retry_flags = 0;
#endif
#if !SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING
    int png_open_attempt;
#endif
#if !SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING || defined(O_BINARY)
    int png_open_errno;
#endif
    sixel_clipboard_spec_t clipboard_spec;
    char clipboard_input_format[32];
    char *clipboard_input_path;
    unsigned char *clipboard_blob;
    size_t clipboard_blob_size;
    SIXELSTATUS clipboard_status;
    char const *effective_filename;
    unsigned int path_flags;
    int path_check;
    sixel_timeline_logger_t *logger;
    int logger_prepared;
    sixel_encoder_load_context_t load_context;
    SIXELSTATUS pipeline_wait_status;
    int saved_errno;
    int psd_trace_only;
    int prefer_loader_float32;
    int loader_reqcolors;
    int playback_released;
    int effective_static;
    int progressive_start;
    int source_environment;
    sixel_suboption_value_t source_value;
    char source_diagnostic[256];

    clipboard_input_format[0] = '\0';
    clipboard_input_path = NULL;
    clipboard_blob = NULL;
    clipboard_blob_size = 0u;
    clipboard_status = SIXEL_OK;
    effective_filename = filename;
    path_flags = SIXEL_OPTION_PATH_ALLOW_STDIN |
        SIXEL_OPTION_PATH_ALLOW_CLIPBOARD |
        SIXEL_OPTION_PATH_ALLOW_REMOTE;
    path_check = 0;
    logger_prepared = 0;
    pipeline_wait_status = SIXEL_OK;
#if !SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING
    png_open_attempt = 0;
#endif
#if !SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING || defined(O_BINARY)
    png_open_errno = 0;
#endif
    saved_errno = 0;
    psd_trace_only = 0;
    prefer_loader_float32 = 0;
    loader_reqcolors = SIXEL_PALETTE_MAX;
    playback_released = 0;
    effective_static = 0;
    progressive_start = 0;
    memset(&load_context, 0, sizeof(load_context));
    logger = NULL;
    if (encoder == NULL) {
        status = sixel_encoder_new(&encoder, NULL);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode: sixel_encoder_new() failed.");
            goto end;
        }
    }
    if (encoder == NULL) {
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    /* Reject before input access, staging or cleanup can replace the
     * configured PNG destination. No encode resources are owned yet. */
    status = sixel_encoder_validate_delta_png(encoder->sixdelta_enabled,
        encoder->output_is_png);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    status = sixel_presentation_validate(encoder);
    if (status != SIXEL_OK) {
        return status;
    }
    /* Only file presentation runs automatic repair. Check the final
     * endpoint before opening the destination or writing a baseline. */
    if (encoder->progressive_enabled) {
        status = sixel_repair_validate_output(encoder);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    sixel_encoder_ref(encoder);
    effective_static = encoder->fstatic ||
        encoder->update_policy == SIXEL_UPDATE_POLICY_PROGRESSIVE;
    if (encoder->update_policy == SIXEL_UPDATE_POLICY_PROGRESSIVE) {
        progressive_start = encoder->loader_start_frame_no;
        if (!encoder->loader_start_frame_no_set) {
            memset(&source_value, 0, sizeof(source_value));
            source_environment = sixel_option_resolve_scalar_environment(
                SIXEL_OPTION_SCHEMA_START_FRAME, &source_value,
                source_diagnostic, sizeof(source_diagnostic));
            if (source_environment == SIXEL_OPTION_ENVIRONMENT_INVALID) {
                sixel_helper_set_additional_message(source_diagnostic);
                status = SIXEL_BAD_INPUT;
                goto end;
            }
            progressive_start =
                source_environment == SIXEL_OPTION_ENVIRONMENT_UNSET
                    ? 0 : source_value.int_value;
        }
    }
    sixel_encoder_clear_dither_cache(encoder);
    status = sixel_encoder_validate_output_definition(encoder);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    if (encoder->defer_sixel_outfile && encoder->png_output_path != NULL) {
        status = sixel_encoder_check_outfile_inputs(encoder, -1,
                                                   encoder->png_output_path);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }
#if defined(HAVE_METAL)
    if ((encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD ||
         encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE) &&
            (encoder->precision_requested == SIXEL_OPTION_PRECISION_8BIT ||
             encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32) &&
            !encoder->sixdelta_enabled) {
        if (encoder->lut_policy == SIXEL_LUT_POLICY_FHEDT &&
                sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                    encoder->method_for_diffuse)) {
            sixel_encoder_prepare_fhedt_metal(encoder);
        } else if (((encoder->lut_policy == SIXEL_LUT_POLICY_5BIT ||
              encoder->lut_policy == SIXEL_LUT_POLICY_6BIT ||
              encoder->lut_policy == SIXEL_LUT_POLICY_GRIDLUT ||
              encoder->lut_policy == SIXEL_LUT_POLICY_CERTLUT ||
              encoder->lut_policy == SIXEL_LUT_POLICY_EYTZINGER ||
              encoder->lut_policy == SIXEL_LUT_POLICY_VPTREE ||
              encoder->lut_policy == SIXEL_LUT_POLICY_RBC ||
              encoder->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS ||
              encoder->lut_policy == SIXEL_LUT_POLICY_DELAUNAY) &&
             encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32 &&
             encoder->method_for_diffuse != SIXEL_DIFFUSE_NONE &&
             sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                 encoder->method_for_diffuse)) ||
            (encoder->lut_policy == SIXEL_LUT_POLICY_ORDERED &&
                (encoder->method_for_diffuse == SIXEL_DIFFUSE_A_DITHER ||
                 encoder->method_for_diffuse == SIXEL_DIFFUSE_X_DITHER ||
                 encoder->method_for_diffuse ==
                     SIXEL_DIFFUSE_BLUENOISE_DITHER)) ||
            (encoder->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL &&
             encoder->method_for_diffuse != SIXEL_DIFFUSE_NONE &&
             sixel_gpu_palette_supports_rgbf32(encoder->lut_policy,
                 encoder->method_for_diffuse))) {
            sixel_gpu_palette_metal_prepare_async(
                encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32
                ? encoder->method_for_diffuse : SIXEL_DIFFUSE_NONE,
                encoder->lut_policy);
        } else if (encoder->precision_requested ==
                   SIXEL_OPTION_PRECISION_FLOAT32 &&
                   encoder->method_for_diffuse == SIXEL_DIFFUSE_NONE) {
            if (encoder->lut_policy == SIXEL_LUT_POLICY_5BIT) {
                sixel_lookup_policy_5bit_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_6BIT) {
                sixel_lookup_policy_6bit_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_GRIDLUT) {
                sixel_lookup_policy_gridlut_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_CERTLUT) {
                sixel_lookup_policy_certlut_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_EYTZINGER) {
                sixel_lookup_policy_eytzinger_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_VPTREE) {
                sixel_lookup_policy_vptree_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_RBC) {
                sixel_lookup_policy_rbc_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS) {
                sixel_lookup_policy_mahalanobis_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_DELAUNAY) {
                sixel_lookup_policy_delaunay_metal_float32_prepare_async();
            } else if (encoder->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL) {
                sixel_lookup_policy_blockcull_metal_float32_prepare_async();
            }
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_DELAUNAY &&
                   encoder->precision_requested ==
                       SIXEL_OPTION_PRECISION_8BIT) {
            sixel_lookup_delaunay_metal_8bit_prepare_async(
                encoder->method_for_diffuse);
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_MAHALANOBIS &&
                   encoder->precision_requested ==
                       SIXEL_OPTION_PRECISION_8BIT) {
            sixel_lookup_mahalanobis_metal_8bit_prepare_async(
                encoder->method_for_diffuse);
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_RBC &&
                   encoder->precision_requested ==
                       SIXEL_OPTION_PRECISION_8BIT) {
            sixel_lookup_rbc_metal_8bit_prepare_async(
                encoder->method_for_diffuse);
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_VPTREE &&
                   encoder->precision_requested ==
                       SIXEL_OPTION_PRECISION_8BIT) {
            sixel_lookup_vptree_metal_8bit_prepare_async(
                encoder->method_for_diffuse);
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_GRIDLUT &&
                   encoder->method_for_diffuse == SIXEL_DIFFUSE_NONE) {
            sixel_lookup_gridlut_metal_8bit_prepare_async();
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_CERTLUT &&
                   encoder->precision_requested ==
                       SIXEL_OPTION_PRECISION_8BIT) {
            sixel_lookup_certlut_metal_8bit_prepare_async(
                encoder->method_for_diffuse);
        } else if (encoder->lut_policy == SIXEL_LUT_POLICY_BLOCKCULL &&
                   encoder->method_for_diffuse == SIXEL_DIFFUSE_NONE) {
            sixel_gpu_palette_metal_prepare_async(SIXEL_DIFFUSE_NONE,
                                                 encoder->lut_policy);
        }
    }
#endif
    (void)sixel_timeline_logger_prepare_env(encoder->allocator, &logger);
    logger_prepared = logger != NULL;

    if (encoder != NULL) {
        encoder->logger = logger;
        encoder->parallel_job_id = -1;
        sixel_encoder_update_diagnostic_dither(encoder, NULL);
        load_context.encoder = encoder;
        load_context.output = NULL;
        load_context.planner = &encoder->planner;
        status = sixel_encoder_frame_pipeline_init(&load_context.frame_pipeline,
                                                   encoder,
                                                   NULL, 0);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "encode_begin",
                                "input=%s",
                                filename != NULL ? filename : "(stdin)");
    }

    if (filename != NULL) {
        path_check = sixel_option_validate_filesystem_path(
            filename,
            filename,
            path_flags);
        if (path_check != 0) {
            status = SIXEL_BAD_ARGUMENT;
            goto end;
        }
    }

    if (encoder != NULL) {
        encode_allocator = encoder->allocator;
        if (encode_allocator != NULL) {
            /*
             * Hold a reference until cleanup so worker side-effects or loader
             * destruction cannot release the allocator before sequential
             * teardown finishes using it.
             */
            sixel_allocator_ref(encode_allocator);
        }
    }

    clipboard_spec.is_clipboard = 0;
    clipboard_spec.format[0] = '\0';
    if (effective_filename != NULL
            && sixel_clipboard_parse_spec(effective_filename,
                                          &clipboard_spec)
            && clipboard_spec.is_clipboard) {
        clipboard_select_format(clipboard_input_format,
                                sizeof(clipboard_input_format),
                                clipboard_spec.format,
                                "sixel");
        clipboard_status = sixel_clipboard_read(
            clipboard_input_format,
            &clipboard_blob,
            &clipboard_blob_size,
            encoder->allocator);
        if (SIXEL_FAILED(clipboard_status)) {
            status = clipboard_status;
            goto end;
        }
        clipboard_status = clipboard_create_spool(
            encoder->allocator,
            "clipboard-in",
            &clipboard_input_path,
            NULL);
        if (SIXEL_FAILED(clipboard_status)) {
            status = clipboard_status;
            goto end;
        }
        clipboard_status = clipboard_write_file(
            clipboard_input_path,
            clipboard_blob,
            clipboard_blob_size);
        if (SIXEL_FAILED(clipboard_status)) {
            status = clipboard_status;
            goto end;
        }
        if (clipboard_blob != NULL) {
            free(clipboard_blob);
            clipboard_blob = NULL;
        }
        effective_filename = clipboard_input_path;
    }

    psd_trace_only = sixel_encoder_should_use_psd_trace_only(
        effective_filename);
    load_context.psd_trace_only = psd_trace_only;

    if (encoder->output_is_png) {
#if !SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING
        png_tmpnam_result = NULL;
#endif
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "png_temp_prepare_begin",
                                "target=%s",
                                encoder->png_output_path != NULL
                                    ? encoder->png_output_path
                                    : "(stdout)");
        png_temp_capacity = 0u;
        png_temp_path = create_temp_template(encoder->allocator,
                                             &png_temp_capacity);
        if (png_temp_path == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode: malloc() failed for PNG staging path.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        temp_debug_log("png_template_allocated", png_temp_path, 0);
#if SIXEL_ENCODER_USE_MKSTEMP_PNG_STAGING
        if (encoder->outfd >= 0 && encoder->outfd != STDOUT_FILENO) {
            (void)sixel_compat_close(encoder->outfd);
        }
        /*
         * NODERAWFS can race when we reserve a name with mktemp() and reopen
         * it later. Keep the mkstemp() descriptor for PNG staging so the
         * temp path remains owned by this process until write_png_from_sixel()
         * finishes decoding it back out to the final PNG target.
         */
        encoder->outfd = mkstemp(png_temp_path);
        if (encoder->outfd < 0) {
            temp_debug_log("png_mkstemp_open_failed", png_temp_path, errno);
            sixel_helper_set_additional_message(
                "sixel_encoder_encode: failed to create the PNG target file.");
            status = SIXEL_LIBC_ERROR;
            goto end;
        }
# if defined(O_BINARY)
        if (setmode(encoder->outfd, O_BINARY) < 0) {
            png_open_errno = errno;
            temp_debug_log("png_mkstemp_setmode_failed",
                           png_temp_path,
                           png_open_errno);
            (void)sixel_compat_close(encoder->outfd);
            encoder->outfd = (-1);
            errno = png_open_errno;
            sixel_helper_set_additional_message(
                "sixel_encoder_encode: failed to create the PNG target file.");
            status = SIXEL_LIBC_ERROR;
            goto end;
        }
# endif
#else
        if (sixel_compat_mktemp(png_temp_path, png_temp_capacity) != 0) {
            temp_debug_log("png_mktemp_failed", png_temp_path, errno);
            png_tmpnam_result = sixel_compat_tmpnam(png_temp_path,
                                                   png_temp_capacity);
            if (png_tmpnam_result == NULL) {
                sixel_helper_set_additional_message(
                    "sixel_encoder_encode: mktemp() failed for PNG staging file.");
                status = SIXEL_RUNTIME_ERROR;
                goto end;
            }
            png_temp_capacity = strlen(png_temp_path) + 1u;
            temp_debug_log("png_tmpnam_fallback", png_temp_path, 0);
        }
        if (encoder->outfd >= 0 && encoder->outfd != STDOUT_FILENO) {
            (void)sixel_compat_close(encoder->outfd);
        }
        png_open_flags = O_RDWR | O_CREAT | O_TRUNC;
#if defined(O_BINARY)
        png_open_flags |= O_BINARY;
#endif
        /*
         * Keep the staging open sequence aligned with clipboard spool
         * creation and avoid Windows O_EXCL false negatives on generated temp
         * paths.
         */
        /*
         * Emscripten + NODERAWFS can report false EEXIST for O_EXCL on
         * freshly generated temp names. Keep O_EXCL on native runtimes
         * and use O_CREAT|O_TRUNC for Emscripten staging files.
         */
#if defined(O_EXCL) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
        png_open_flags |= O_EXCL;
        png_retry_flags = png_open_flags;
        png_retry_flags &= ~O_EXCL;
#endif
        png_open_errno = 0;
        for (png_open_attempt = 0; png_open_attempt < 4; ++png_open_attempt) {
            encoder->outfd = sixel_compat_open(png_temp_path,
                                               png_open_flags,
                                               S_IRUSR | S_IWUSR);
#if defined(O_EXCL) && !defined(_WIN32) && !defined(__EMSCRIPTEN__)
            if (encoder->outfd < 0
                    && (errno == EBADF
                        || errno == EINVAL
                        || errno == ENOENT
                        || errno == EACCES
                        || errno == EPERM)) {
                /*
                 * Some runtimes can reject O_EXCL with transient errno values
                 * even when the generated path is valid. Retry without O_EXCL
                 * before treating the open as fatal.
                 */
                encoder->outfd = sixel_compat_open(png_temp_path,
                                                   png_retry_flags,
                                                   S_IRUSR | S_IWUSR);
            }
#endif
            if (encoder->outfd >= 0) {
                break;
            }
            png_open_errno = errno;
            temp_debug_log("png_open_failed", png_temp_path, png_open_errno);
            if (png_open_errno != EEXIST) {
                break;
            }

            /*
             * mktemp() reserves a path, but another worker can still claim
             * the same name before open(). Regenerate and retry on EEXIST.
             */
            if (sixel_compat_mktemp(png_temp_path, png_temp_capacity) != 0) {
                temp_debug_log("png_mktemp_retry_failed",
                               png_temp_path,
                               errno);
                png_tmpnam_result = sixel_compat_tmpnam(png_temp_path,
                                                        png_temp_capacity);
                if (png_tmpnam_result == NULL) {
                    break;
                }
                png_temp_capacity = strlen(png_temp_path) + 1u;
                temp_debug_log("png_tmpnam_retry", png_temp_path, 0);
            }
        }
        if (encoder->outfd < 0) {
            if (png_open_errno != 0) {
                errno = png_open_errno;
            }
            sixel_helper_set_additional_message(
                "sixel_encoder_encode: failed to create the PNG target file.");
            status = SIXEL_LIBC_ERROR;
            goto end;
        }
#endif
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "png_temp_prepare_done",
                                "temp=%s",
                                png_temp_path != NULL
                                    ? png_temp_path
                                    : "(null)");
    }

    if (encode_allocator == NULL && encoder != NULL) {
        encode_allocator = encoder->allocator;
        if (encode_allocator != NULL) {
            /* Ensure the allocator stays valid after lazy encoder creation. */
            sixel_allocator_ref(encode_allocator);
        }
    }

    /* High color has no requested fixed-palette size. Give the loader a
     * valid default without turning the unset selector into an explicit
     * -p request: that would reject subsequent setopt calls on reuse. */
    if (encoder->color_option != SIXEL_COLOR_OPTION_HIGHCOLOR) {
        if (encoder->reqcolors == (-1)) {
            encoder->reqcolors = SIXEL_PALETTE_MAX;
        }
        if (encoder->reqcolors < 2) {
            encoder->reqcolors = SIXEL_PALETTE_MIN;
        }
        loader_reqcolors = encoder->reqcolors;
    }

    /* if color space option is not set, choose RGB color space */
    if (encoder->palette_type == SIXEL_PALETTETYPE_AUTO) {
        encoder->palette_type = SIXEL_PALETTETYPE_RGB;
    }

    /* if color option is not default value, prohibit to read
       the file as a paletted image */
    if (encoder->color_option != SIXEL_COLOR_OPTION_DEFAULT) {
        fuse_palette = 0;
    }

    /* if scaling options are set, prohibit to read the file as
       a paletted image */
    if (encoder->percentwidth > 0 ||
        encoder->percentheight > 0 ||
        encoder->pixelwidth > 0 ||
        encoder->pixelheight > 0) {
        fuse_palette = 0;
    }

    if (encoder->progressive_enabled) {
        /* A deferred file presentation is initialized with its descriptor
         * in the first loader callback. */
        if (encoder->outfd >= 0) {
            status = sixel_encoder_load_init_presentation(&load_context);
            if (status != SIXEL_OK) {
                goto end;
            }
        }
        /* A generated baseline and its source snapshot must share the same
         * composed pixels, including originally indexed input. */
        fuse_palette = 0;
    }

reload:
    status = sixel_loader_new(&loader, encoder->allocator);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }
    sixel_loader_set_thumbnail_size_hint(
        loader,
        sixel_encoder_thumbnail_hint(encoder));
    prefer_loader_float32 = sixel_encoder_loader_prefers_float32(encoder);
    sixel_loader_set_prefer_float32(loader, prefer_loader_float32);
    sixel_loader_set_prefer_metal_pixels(loader,
        sixel_encoder_metal_float_pixels(encoder)
            ? SIXEL_PIXELFORMAT_RGBFLOAT32
            : sixel_encoder_metal_byte_pixels(encoder)
                ? SIXEL_PIXELFORMAT_RGB888 : 0);
    if (encoder->output_bpc) {
        sixel_loader_set_output_bpc(loader, encoder->output_bpc_black);
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_REQUIRE_STATIC,
                                 &effective_static);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_USE_PALETTE,
                                 &fuse_palette);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_REQCOLORS,
                                 &loader_reqcolors);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_BGCOLOR,
                                 encoder->bgcolor);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }
    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_BGCOLOR_SOURCE,
                                 &encoder->bgcolor_source);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }
    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_BACKGROUND_POLICY,
                                 encoder->background_policy_override != 0
                                     ? &encoder->background_policy
                                     : NULL);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_LOOP_CONTROL,
                                 &encoder->loop_mode);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_INSECURE,
                                 &encoder->finsecure);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_CANCEL_FLAG,
                                 encoder->cancel_flag);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }
    status = sixel_loader_set_cancel_callback(loader,
        encoder->cancel_function != NULL ? sixel_encoder_loader_cancel : NULL,
        encoder->cancel_function != NULL ? encoder : NULL);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_LOADER_ORDER,
                                 encoder->loader_order);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_START_FRAME_NO,
                                 encoder->update_policy ==
                                     SIXEL_UPDATE_POLICY_PROGRESSIVE
                                     ? &progressive_start
                                     : encoder->loader_start_frame_no_set
                                         ? &encoder->loader_start_frame_no
                                         : NULL);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    status = sixel_loader_setopt(loader,
                                 SIXEL_LOADER_OPTION_CONTEXT,
                                 &load_context);
    if (SIXEL_FAILED(status)) {
        goto load_end;
    }

    sixel_encoder_begin_loader_transparent_policy(encoder);
    sixel_encoder_operation_leave(encoder);
    playback_released = 1;
    status = sixel_loader_load_file(loader,
                                    effective_filename,
                                    load_image_callback);
    sixel_encoder_end_loader_transparent_policy(encoder);
    sixel_encoder_handoff_trace_emit(
        &load_context.frame_pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_LOADER_RESULT,
        -1,
        -1,
        status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    if (status != SIXEL_OK) {
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "loader_failed",
                                "status=%d source=%s",
                                status,
                                effective_filename != NULL
                                    ? effective_filename
                                    : "(null)");
        goto load_end;
    }
load_end:
    sixel_loader_unref(loader);
    loader = NULL;

    sixel_encoder_handoff_trace_emit(
        &load_context.frame_pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_PIPELINE_FINISH_BEGIN,
        -1,
        -1,
        status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    pipeline_wait_status = sixel_encoder_frame_pipeline_finish(
        &load_context.frame_pipeline);
    sixel_encoder_handoff_trace_emit(
        &load_context.frame_pipeline,
        SIXEL_ENCODER_HANDOFF_TRACE_EVENT_ENCODE_PIPELINE_FINISH_END,
        -1,
        -1,
        pipeline_wait_status,
        SIXEL_ENCODER_HANDOFF_TRACE_REASON_NONE);
    if (status == SIXEL_OK && pipeline_wait_status != SIXEL_OK) {
        status = pipeline_wait_status;
    }
    if (status == SIXEL_OK && playback_released &&
            load_context.presentation.repair != NULL) {
        status = sixel_presentation_before_frame(&load_context.presentation);
        if (status == SIXEL_OK) {
            status = sixel_presentation_finish(&load_context.presentation);
        }
    }
    if (playback_released) {
        pipeline_wait_status = sixel_encoder_operation_enter(encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (pipeline_wait_status != SIXEL_OK) {
            return pipeline_wait_status;
        }
        playback_released = 0;
    }

    if (status != SIXEL_OK) {
        goto end;
    }

    if (psd_trace_only != 0 &&
        encoder->output_is_png == 0 &&
        encoder->clipboard_output_active == 0 &&
        encoder->pipe_mode == 0) {
        sixel_encoder_log_stage(
            encoder,
            NULL,
            "main",
            "encoder",
            "psd_trace_only_done",
            "source=%s",
            effective_filename != NULL ? effective_filename : "(null)");
        goto end;
    }

    palette_status = sixel_encoder_emit_palette_output(encoder);
    if (SIXEL_FAILED(palette_status)) {
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                "palette_emit_failed",
                                "status=%d",
                                palette_status);
        status = palette_status;
        goto end;
    }

    if (encoder->pipe_mode) {
#if HAVE_CLEARERR
        clearerr(stdin);
#endif  /* HAVE_FSEEK */
        sixel_encoder_operation_leave(encoder);
        playback_released = 1;
        while (sixel_encoder_is_cancel_requested(encoder) == 0) {
            status = sixel_tty_wait_stdin(1000000);
            if (SIXEL_FAILED(status)) {
                goto end;
            }
            if (status != SIXEL_OK) {
                break;
            }
        }
        pipeline_wait_status = sixel_encoder_operation_enter(encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (pipeline_wait_status != SIXEL_OK) {
            return pipeline_wait_status;
        }
        playback_released = 0;
        if (sixel_encoder_is_cancel_requested(encoder) == 0) {
            goto reload;
        }
    }

    if (encoder->output_is_png) {
        if (encoder->outfd >= 0
                && encoder->outfd != STDOUT_FILENO
                && encoder->outfd != STDERR_FILENO) {
            /*
             * Close the staging descriptor before decoding so Windows CRT
             * share-mode semantics cannot block readback of the temporary
             * SIXEL payload.
             */
            (void)sixel_compat_close(encoder->outfd);
            encoder->outfd = STDOUT_FILENO;
        }
        png_final_path = encoder->output_png_to_stdout
            ? "-"
            : encoder->png_output_path;
        if (! encoder->output_png_to_stdout && png_final_path == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode: missing PNG output path.");
            status = SIXEL_RUNTIME_ERROR;
            goto end;
        }
        status = write_png_from_sixel(png_temp_path, png_final_path, encoder);
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                SIXEL_FAILED(status)
                                    ? "png_emit_failed"
                                    : "png_emit_done",
                                "status=%d",
                                status);
        if (SIXEL_FAILED(status)) {
            goto end;
        }
    }

    if (encoder->clipboard_output_active
            && encoder->clipboard_output_path != NULL) {
        unsigned char *clipboard_output_data;
        size_t clipboard_output_size;

        clipboard_output_data = NULL;
        clipboard_output_size = 0u;

        if (encoder->outfd
                && encoder->outfd != STDOUT_FILENO
                && encoder->outfd != STDERR_FILENO) {
            (void)sixel_compat_close(encoder->outfd);
            encoder->outfd = STDOUT_FILENO;
        }

        clipboard_status = clipboard_read_file(
            encoder->clipboard_output_path,
            &clipboard_output_data,
            &clipboard_output_size);
        if (SIXEL_SUCCEEDED(clipboard_status)) {
            clipboard_status = sixel_clipboard_write(
                encoder->clipboard_output_format,
                clipboard_output_data,
                clipboard_output_size);
        }
        if (clipboard_output_data != NULL) {
            free(clipboard_output_data);
        }
        if (SIXEL_FAILED(clipboard_status)) {
            status = clipboard_status;
            goto end;
        }
        (void)sixel_compat_unlink(encoder->clipboard_output_path);
        sixel_allocator_free(encoder->allocator,
                             encoder->clipboard_output_path);
        encoder->clipboard_output_path = NULL;
        encoder->sixel_output_path = NULL;
        encoder->clipboard_output_active = 0;
        encoder->clipboard_output_format[0] = '\0';
    }

    /* the status may not be SIXEL_OK */

end:
    saved_errno = errno;
    pipeline_wait_status = sixel_presentation_shutdown(
        &load_context.presentation);
    if (status == SIXEL_OK && pipeline_wait_status != SIXEL_OK) {
        status = pipeline_wait_status;
    }
    if (playback_released) {
        pipeline_wait_status = sixel_encoder_operation_enter(encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (pipeline_wait_status != SIXEL_OK) {
            return pipeline_wait_status;
        }
    }
    (void)sixel_encoder_frame_pipeline_finish(&load_context.frame_pipeline);
    sixel_encoder_frame_pipeline_dispose(&load_context.frame_pipeline);
    sixel_output_unref(load_context.output);
    if (status != SIXEL_OK && load_context.presentation.repair != NULL) {
        (void)sixel_encoder_invalidate_6delta_plane_owned(encoder);
    }
    sixel_presentation_dispose_owned(&load_context.presentation);
    (void)sixel_tty_end_animation_input_guard();
    if (encoder != NULL) {
        (void)sixel_tty_restore_cursor(encoder->outfd);
        sixel_encoder_emit_dither_contract(encoder, status);
        sixel_encoder_emit_palette_contract(encoder, status);
    }
    if (encoder != NULL) {
        sixel_encoder_log_stage(encoder,
                                NULL,
                                "main",
                                "encoder",
                                SIXEL_FAILED(status)
                                    ? "encode_failed"
                                    : "encode_done",
                                "status=%d",
                                status);
    }
    if (png_temp_path != NULL) {
        (void)sixel_compat_unlink(png_temp_path);
    }
    if (encoder != NULL) {
        sixel_allocator_free(encoder->allocator, png_temp_path);
    }
    if (clipboard_input_path != NULL) {
        (void)sixel_compat_unlink(clipboard_input_path);
        if (encoder != NULL) {
            sixel_allocator_free(encoder->allocator, clipboard_input_path);
        }
    }
    if (clipboard_blob != NULL) {
        free(clipboard_blob);
    }
    if (encoder != NULL && encoder->clipboard_output_path != NULL) {
        (void)sixel_compat_unlink(encoder->clipboard_output_path);
        sixel_allocator_free(encoder->allocator,
                             encoder->clipboard_output_path);
        encoder->clipboard_output_path = NULL;
        encoder->sixel_output_path = NULL;
        encoder->clipboard_output_active = 0;
        encoder->clipboard_output_format[0] = '\0';
    }
    if (encoder != NULL) {
        sixel_allocator_free(encoder->allocator, encoder->png_output_path);
        encoder->png_output_path = NULL;
    }
    if (encoder != NULL) {
        encoder->logger = NULL;
        encoder->parallel_job_id = -1;
        sixel_encoder_clear_dither_cache(encoder);
    }
    if (logger_prepared) {
        sixel_timeline_logger_unref(logger);
    }

    if (encoder != NULL) {
        sixel_encoder_unref(encoder);
    }

    if (encode_allocator != NULL) {
        /*
         * Release the retained allocator reference *after* dropping the
         * encoder reference so that a lazily created encoder can run its
         * destructor while the allocator is still alive.  This ensures that
         * cleanup routines never dereference a freed allocator instance.
         */
        sixel_allocator_unref(encode_allocator);
        encode_allocator = NULL;
    }
    errno = saved_errno;

    return status;
}


/* encode an initialized frame to SIXEL format */
static SIXELSTATUS
sixel_encoder_encode_frame_owned(
    sixel_encoder_t *encoder,
    sixel_frame_t   *frame,
    sixel_output_t  *output)
{
    SIXELSTATUS status;
    sixel_writer_controls_t controls;
    int restore_envelope;
    sixel_timeline_logger_t *logger;

    status = SIXEL_FALSE;
    memset(&controls, 0, sizeof(controls));
    restore_envelope = 0;
    logger = NULL;

    if (encoder == NULL || frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (encoder->output_bpc) {
        sixel_helper_set_additional_message(
            "ICC output bpc=1 requires a loaded PNG with an embedded ICC.");
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_encoder_resolve_working_geometry(encoder, frame);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    encoder->sixdelta_refinement_needed = 0;
    encoder->sixdelta_painted_pixels = 0u;
    /* A PNG destination must not prepare a delta palette on a fresh
     * snapshot canvas, even if private state bypassed option validation. */
    status = sixel_encoder_validate_delta_png(encoder->sixdelta_enabled,
        encoder->output_is_png);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    status = sixel_encoder_validate_output_definition_frame(encoder, frame);
    if (SIXEL_FAILED(status)) {
        return status;
    }
    if (output != NULL) {
        if (encoder->fdrcs) {
            status = sixel_output_get_writer_controls(output, &controls);
            if (SIXEL_FAILED(status)) {
                return status;
            }
            restore_envelope = 1;
        }
        /*
         * Internal cleanup always releases context.output.  Hold one temporary
         * reference so early DAG failures cannot consume caller ownership.
         */
        sixel_output_ref(output);
    }

    /*
     * A direct frame call has no file-level session.  Open the same
     * diagnostic timeline as sixel_encoder_encode() so SIXEL_LOG_PATH
     * shows the color conversion and filter stages of this path too.  A
     * caller that already installed a logger keeps it.
     */
    if (encoder->logger == NULL) {
        (void)sixel_timeline_logger_prepare_env(encoder->allocator, &logger);
        if (logger != NULL) {
            encoder->logger = logger;
            sixel_encoder_log_stage(encoder, NULL, "main", "encoder",
                                    "encode_begin", "input=%s", "(frame)");
        }
    }

    status = sixel_encoder_encode_frame_internal(encoder, frame, output, NULL);

    if (logger != NULL) {
        sixel_encoder_log_stage(encoder, NULL, "main", "encoder",
                                SIXEL_FAILED(status)
                                    ? "encode_failed"
                                    : "encode_done",
                                "status=%d", status);
        encoder->logger = NULL;
        sixel_timeline_logger_unref(logger);
    }

    /* DRCS borrows body-only framing. Do not leave that override on a
     * caller-owned output reused for an ordinary image, even on failure.
     * Restore just the overridden fields, including caller-set values. */
    if (restore_envelope) {
        sixel_output_set_skip_dcs_envelope(output, controls.skip_dcs_envelope);
        sixel_output_set_skip_header(output, controls.skip_header);
    }

    return status;
}


/* encode specified pixel data to SIXEL format
 * output to encoder->outfd */
static SIXELSTATUS
sixel_encoder_encode_bytes_owned(
    sixel_encoder_t     /* in */    *encoder,
    unsigned char       /* in */    *bytes,
    int                 /* in */    width,
    int                 /* in */    height,
    int                 /* in */    pixelformat,
    unsigned char       /* in */    *palette,
    int                 /* in */    ncolors)
{
    SIXELSTATUS status = SIXEL_FALSE;
    sixel_frame_t *frame = NULL;
    unsigned char *owned_pixels = NULL;
    unsigned char *owned_palette = NULL;
    unsigned char *normalized_pixels = NULL;
    size_t pixel_bytes;
    size_t pixel_total;
    size_t palette_bytes;
    size_t normalized_bytes;
    int depth;
    int normalized_pixelformat;
    int normalize_packed_pixels;

    normalized_pixels = NULL;
    if (encoder == NULL || bytes == NULL ||
        sixel_pixelformat_is_ycbcr(pixelformat)) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    if (encoder->output_bpc) {
        sixel_helper_set_additional_message(
            "ICC output bpc=1 requires a loaded PNG with an embedded ICC.");
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    depth = sixel_helper_compute_depth(pixelformat);
    if (depth <= 0) {
        sixel_helper_set_additional_message(
            "sixel_encoder_encode_bytes: invalid pixelformat depth.");
        status = SIXEL_BAD_INPUT;
        goto end;
    }

    pixel_total = (size_t)width * (size_t)height;
    if (width <= 0 || height <= 0 ||
            pixel_total / (size_t)width != (size_t)height) {
        sixel_helper_set_additional_message(
            "sixel_encoder_encode_bytes: invalid frame dimensions.");
        status = SIXEL_BAD_INPUT;
        goto end;
    }
    if (width > SIXEL_WIDTH_LIMIT || height > SIXEL_HEIGHT_LIMIT) {
        sixel_helper_set_additional_message(
            "sixel_encoder_encode_bytes: frame dimensions exceed limits.");
        status = SIXEL_BAD_INPUT;
        goto end;
    }
    status = sixel_pixelformat_buffer_bytes(width, height, pixelformat,
                                           &pixel_bytes);
    if (SIXEL_FAILED(status)) {
        sixel_helper_set_additional_message(
            "sixel_encoder_encode_bytes: buffer size overflow.");
        status = SIXEL_BAD_INPUT;
        goto end;
    }
    owned_pixels = (unsigned char *)sixel_allocator_malloc(
        encoder->allocator, pixel_bytes);
    if (owned_pixels == NULL) {
        sixel_helper_set_additional_message(
            "sixel_encoder_encode_bytes: sixel_allocator_malloc() failed.");
        status = SIXEL_BAD_ALLOCATION;
        goto end;
    }
    memcpy(owned_pixels, bytes, pixel_bytes);

    normalize_packed_pixels = 0;
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_G1:
    case SIXEL_PIXELFORMAT_G2:
    case SIXEL_PIXELFORMAT_G4:
    case SIXEL_PIXELFORMAT_PAL1:
    case SIXEL_PIXELFORMAT_PAL2:
    case SIXEL_PIXELFORMAT_PAL4:
        normalize_packed_pixels = 1;
        break;
    default:
        break;
    }

    if (normalize_packed_pixels != 0) {
        normalized_bytes = pixel_total;
        normalized_pixels = (unsigned char *)sixel_allocator_malloc(
            encoder->allocator, normalized_bytes);
        if (normalized_pixels == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode_bytes: sixel_allocator_malloc() "
                "failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        if (pixelformat & SIXEL_FORMATTYPE_GRAYSCALE) {
            sixel_pixelformat_expand_gray8(normalized_pixels, owned_pixels,
                                           width, height, pixelformat);
            normalized_pixelformat = SIXEL_PIXELFORMAT_G8;
        } else {
            status = sixel_helper_normalize_pixelformat(normalized_pixels,
                &normalized_pixelformat, owned_pixels, pixelformat,
                width, height);
            if (SIXEL_FAILED(status)) {
                sixel_helper_set_additional_message(
                    "sixel_encoder_encode_bytes: "
                    "sixel_helper_normalize_pixelformat() failed.");
                goto end;
            }
        }

        /*
         * Downstream sampling/palette filters index source rows as
         * one-byte-per-pixel buffers. Promote packed inputs here so all
         * encoder paths observe consistent frame storage semantics.
         */
        sixel_allocator_free(encoder->allocator, owned_pixels);
        owned_pixels = normalized_pixels;
        normalized_pixels = NULL;
        pixelformat = normalized_pixelformat;
    }

    palette_bytes = 0u;
    if (pixelformat & SIXEL_FORMATTYPE_PALETTE) {
        if (palette == NULL || ncolors <= 0) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode_bytes: missing palette data.");
            status = SIXEL_BAD_INPUT;
            goto end;
        }
        palette_bytes = (size_t)ncolors * 3u;
        if (palette_bytes / 3u != (size_t)ncolors) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode_bytes: palette size overflow.");
            status = SIXEL_BAD_INPUT;
            goto end;
        }
        owned_palette = (unsigned char *)sixel_allocator_malloc(
            encoder->allocator, palette_bytes);
        if (owned_palette == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_encode_bytes: "
                "sixel_allocator_malloc() failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto end;
        }
        memcpy(owned_palette, palette, palette_bytes);
    }

    status = sixel_frame_create_from_factory(&frame, encoder->allocator);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    status = sixel_frame_init(frame, owned_pixels, width, height,
                              pixelformat, owned_palette, ncolors);
    if (SIXEL_FAILED(status)) {
        goto end;
    }
    owned_pixels = NULL;
    owned_palette = NULL;

    status = sixel_encoder_encode_frame_internal(encoder, frame, NULL, NULL);
    if (SIXEL_FAILED(status)) {
        goto end;
    }

    status = SIXEL_OK;

end:
    (void)sixel_tty_end_animation_input_guard();
    if (encoder != NULL) {
        (void)sixel_tty_restore_cursor(encoder->outfd);
        sixel_allocator_free(encoder->allocator, normalized_pixels);
        sixel_allocator_free(encoder->allocator, owned_pixels);
        sixel_allocator_free(encoder->allocator, owned_palette);
    }
    if (frame != NULL) {
        /*
         * The encoder owns the buffers allocated above, so a single unref
         * must release the frame and its heap allocations exactly once.
         */
        sixel_frame_unref(frame);
    }
    return status;
}


/*
 * Emit the captured palette in the requested format.
 *
 *   palette_output == NULL  -> skip
 *   palette_output != NULL  -> materialize captured palette
 */
static SIXELSTATUS
sixel_encoder_emit_palette_output(sixel_encoder_t *encoder)
{
    SIXELSTATUS status;
    unsigned char const *palette;
    size_t palette_bytes;
    int exported_colors;
    FILE *stream;
    int close_stream;
    char const *path;
    sixel_palette_format_t format_hint;
    sixel_palette_format_t format_ext;
    sixel_palette_format_t format_final;
    char const *mode;
    char *libc_buffer;
    size_t libc_buffer_size;
    char const *libc_path;

    status = SIXEL_OK;
    palette = NULL;
    palette_bytes = 0u;
    exported_colors = 0;
    stream = NULL;
    close_stream = 0;
    path = NULL;
    format_hint = SIXEL_PALETTE_FORMAT_NONE;
    format_ext = SIXEL_PALETTE_FORMAT_NONE;
    format_final = SIXEL_PALETTE_FORMAT_NONE;
    mode = "wb";
    libc_buffer = NULL;
    libc_buffer_size = 0u;
    libc_path = NULL;

    if (encoder == NULL || encoder->palette_output == NULL) {
        return SIXEL_OK;
    }

    if (!encoder->capture_valid) {
        sixel_helper_set_additional_message(
            "sixel_encoder_emit_palette_output: no palette captured.");
        return SIXEL_RUNTIME_ERROR;
    }

    /* The synchronous writer borrows this encoder-owned sRGB8 palette.
     * Its capacity may exceed the current count after encoder reuse. */
    palette = encoder->capture_palette;
    exported_colors = encoder->capture_ncolors;
    if (exported_colors > 0) {
        palette_bytes = (size_t)exported_colors * 3u;
    }
    if (palette == NULL || exported_colors <= 0) {
        sixel_helper_set_additional_message(
            "sixel_encoder_emit_palette_output: palette unavailable.");
        status = SIXEL_BAD_INPUT;
        goto cleanup;
    }
    if (exported_colors > 256) {
        exported_colors = 256;
    }

    path = sixel_palette_strip_prefix(encoder->palette_output, &format_hint);
    if (path == NULL || *path == '\0') {
        sixel_helper_set_additional_message(
            "sixel_encoder_emit_palette_output: invalid path.");
        status = SIXEL_BAD_ARGUMENT;
        goto cleanup;
    }

    format_ext = sixel_palette_format_from_extension(path);
    format_final = format_hint;
    if (format_final == SIXEL_PALETTE_FORMAT_NONE) {
        if (format_ext == SIXEL_PALETTE_FORMAT_NONE) {
            if (strcmp(path, "-") == 0) {
                sixel_helper_set_additional_message(
                    "sixel_encoder_emit_palette_output: "
                    "format required for '-'.");
                status = SIXEL_BAD_ARGUMENT;
                goto cleanup;
            }
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: "
                "unknown palette file extension.");
            status = SIXEL_BAD_ARGUMENT;
            goto cleanup;
        }
        format_final = format_ext;
    }
    if (format_final == SIXEL_PALETTE_FORMAT_PAL_AUTO) {
        format_final = SIXEL_PALETTE_FORMAT_PAL_JASC;
    }

    libc_buffer_size = sixel_path_to_libc_buffer_size(path);
    if (libc_buffer_size > 0u) {
        libc_buffer = (char *)sixel_allocator_malloc(encoder->allocator,
                                                     libc_buffer_size);
        if (libc_buffer == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: "
                "sixel_allocator_malloc() failed.");
            status = SIXEL_BAD_ALLOCATION;
            goto cleanup;
        }
        libc_path = sixel_path_to_libc(path, libc_buffer, libc_buffer_size);
        if (libc_path == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: invalid path.");
            status = SIXEL_BAD_ARGUMENT;
            goto cleanup;
        }
        if (libc_path == libc_buffer) {
            path = libc_buffer;
            libc_buffer = NULL;
        }
    }

    if (strcmp(path, "-") == 0) {
        stream = stdout;
    } else {
        /* Preserve the serialized palette bytes on every platform, including
         * the LF separators emitted by the text palette writers. */
        mode = "wb";
        stream = sixel_compat_fopen(path, mode);
        if (stream == NULL) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: failed to open file.");
            status = SIXEL_LIBC_ERROR;
            goto cleanup;
        }
        close_stream = 1;
    }

    switch (format_final) {
    case SIXEL_PALETTE_FORMAT_ACT:
        status = sixel_palette_write_act(stream,
                                         palette,
                                         palette_bytes,
                                         exported_colors);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: failed to write ACT.");
        }
        break;
    case SIXEL_PALETTE_FORMAT_PAL_JASC:
        status = sixel_palette_write_pal_jasc(stream,
                                              palette,
                                              exported_colors);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: failed to write JASC.");
        }
        break;
    case SIXEL_PALETTE_FORMAT_PAL_RIFF:
        status = sixel_palette_write_pal_riff(stream,
                                              palette,
                                              exported_colors);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: failed to write RIFF.");
        }
        break;
    case SIXEL_PALETTE_FORMAT_GPL:
        status = sixel_palette_write_gpl(stream,
                                         palette,
                                         exported_colors);
        if (SIXEL_FAILED(status)) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: failed to write GPL.");
        }
        break;
    default:
        sixel_helper_set_additional_message(
            "sixel_encoder_emit_palette_output: unsupported format.");
        status = SIXEL_BAD_ARGUMENT;
        break;
    }
    if (SIXEL_FAILED(status)) {
        goto cleanup;
    }

    if (close_stream) {
        if (fclose(stream) != 0) {
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: fclose() failed.");
            status = SIXEL_LIBC_ERROR;
            stream = NULL;
            goto cleanup;
        }
        stream = NULL;
    } else {
        sixel_trace_topic_message("lifecycle",
            "palette output flush begin: stream=%p",
            (void *)stream);
        if (fflush(stream) != 0) {
            sixel_trace_topic_message("lifecycle",
                "palette output flush failed: errno=%d",
                errno);
            sixel_helper_set_additional_message(
                "sixel_encoder_emit_palette_output: fflush() failed.");
            status = SIXEL_LIBC_ERROR;
            goto cleanup;
        }
        sixel_trace_topic_message("lifecycle",
            "palette output flush end: success");
    }

cleanup:
    if (libc_buffer != NULL) {
        sixel_allocator_free(encoder->allocator, libc_buffer);
        libc_buffer = NULL;
    }
    if (close_stream && stream != NULL) {
        (void) fclose(stream);
    }

    return status;
}


/* Public entry points own admission through cleanup, not just the pixel
 * kernel. Internal helpers and playback workers use that existing ownership.
 * The caller still owns references and any multi-call application sequence. */
SIXELAPI SIXELSTATUS
sixel_encoder_set_reserved_palette(sixel_encoder_t *encoder,
    unsigned char const *rgb, unsigned int count)
{
    SIXELSTATUS status;
    unsigned int i, j;

    if (count >= SIXEL_PALETTE_MAX || (count != 0u && rgb == NULL)) {
        return SIXEL_BAD_ARGUMENT;
    }
    for (i = 0u; i < count; ++i) {
        for (j = 0u; j < i; ++j) {
            if (memcmp(rgb + i * 3u, rgb + j * 3u, 3u) == 0) {
                return SIXEL_BAD_ARGUMENT;
            }
        }
    }
    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_validate_reserved_palette(encoder, count);
    if (status == SIXEL_OK) {
        if (count != 0u) {
            memcpy(encoder->reserved_palette, rgb, (size_t)count * 3u);
        }
        encoder->reserved_palette_count = count;
        sixel_encoder_clear_dither_cache(encoder);
        sixel_encoder_revision_advance(encoder,
                                       &encoder->configuration_revision);
    }
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_cancel_flag(sixel_encoder_t *encoder, int *cancel_flag)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_set_cancel_flag_owned(encoder, cancel_flag);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_cancel_callback(sixel_encoder_t *encoder,
    sixel_cancel_function cancel_function, void *cancel_context)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_set_cancel_callback_owned(encoder,
                                                     cancel_function,
                                                     cancel_context);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_6delta_plane_size(sixel_encoder_t *encoder,
                                    int width, int height)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_set_6delta_plane_size_owned(encoder, width, height);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_6delta_plane_origin(sixel_encoder_t *encoder, int x, int y)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_set_6delta_plane_origin_owned(encoder, x, y);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_invalidate_6delta_plane(sixel_encoder_t *encoder)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_invalidate_6delta_plane_owned(encoder);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_6delta_threshold_limit(sixel_encoder_t *encoder,
                                         unsigned int threshold)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_set_6delta_threshold_limit_owned(encoder, threshold);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_6delta_refresh_mask(sixel_encoder_t *encoder, int mask)
{
    SIXELSTATUS status;
    int previous;

    if (mask != SIXEL_REFRESH_MASK_BLUENOISE &&
            mask != SIXEL_REFRESH_MASK_HORIZONTAL8) {
        sixel_helper_set_additional_message(
            "refresh mask must be bluenoise or horizontal8.");
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) return status;
    previous = encoder->refresh_mask;
    encoder->refresh_mask = mask;
    status = sixel_encoder_validate_residual(encoder,
        encoder->progressive_context != NULL);
    if (status == SIXEL_OK) {
        encoder->refresh_mask_override = 1;
        if (previous != mask) {
            /* The display remains valid; the next rectangle is reevaluated
             * at T0 before deadlines start in the new spatial phase map. */
            memset(&encoder->residual_state, 0,
                sizeof(encoder->residual_state));
            sixel_encoder_revision_advance(encoder,
                &encoder->configuration_revision);
            sixel_encoder_clear_dither_cache(encoder);
        }
    } else {
        encoder->refresh_mask = previous;
    }
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_6delta_refresh_periods(sixel_encoder_t *encoder,
                                        unsigned int const periods[4])
{
    SIXELSTATUS status;
    unsigned int i, proposed[4], previous[4];

    memset(proposed, 0, sizeof(proposed));
    if (periods != NULL) {
        for (i = 0; i < 4; ++i) {
            if (periods[i] == 0u || periods[i] > 10000u ||
                    (i != 0u && periods[i - 1u] % periods[i] != 0u)) {
                sixel_helper_set_additional_message(
                    "delta refresh periods must be nested in 1..10000.");
                return SIXEL_BAD_ARGUMENT;
            }
            proposed[i] = periods[i];
        }
    }

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) return status;
    if (periods != NULL &&
            (encoder->refresh_frames != 0u || encoder->refresh_curve != 0u)) {
        sixel_helper_set_additional_message(
            "caller-selected delta refresh periods require J0:A0.");
        status = SIXEL_BAD_ARGUMENT;
    } else if (memcmp(encoder->refresh_periods, proposed,
                     sizeof(proposed)) != 0) {
        memcpy(previous, encoder->refresh_periods, sizeof(previous));
        memcpy(encoder->refresh_periods, proposed, sizeof(proposed));
        status = sixel_encoder_validate_residual(encoder,
            encoder->progressive_context != NULL);
        if (status == SIXEL_OK) {
            memset(&encoder->residual_state, 0,
                sizeof(encoder->residual_state));
            sixel_encoder_revision_advance(encoder,
                                           &encoder->configuration_revision);
        } else {
            memcpy(encoder->refresh_periods, previous, sizeof(previous));
        }
    }
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI int
sixel_encoder_needs_6delta_refinement(sixel_encoder_t const *encoder)
{
    SIXELSTATUS status;
    sixel_encoder_t *mutable_encoder;
    int result;

    mutable_encoder = (sixel_encoder_t *)encoder;
    status = sixel_encoder_operation_enter(mutable_encoder, 0);
    if (status != SIXEL_OK) {
        return 0;
    }
    result = sixel_encoder_needs_6delta_refinement_owned(encoder);
    sixel_encoder_operation_leave(mutable_encoder);
    return result;
}

SIXELAPI size_t
sixel_encoder_get_6delta_painted_pixels(sixel_encoder_t const *encoder)
{
    SIXELSTATUS status;
    sixel_encoder_t *mutable_encoder;
    size_t result;

    mutable_encoder = (sixel_encoder_t *)encoder;
    status = sixel_encoder_operation_enter(mutable_encoder, 0);
    if (status != SIXEL_OK) {
        return 0;
    }
    result = sixel_encoder_get_6delta_painted_pixels_owned(encoder);
    sixel_encoder_operation_leave(mutable_encoder);
    return result;
}

SIXELAPI SIXELSTATUS
sixel_encoder_set_accumulation_buffer(sixel_encoder_t *encoder,
    unsigned char const *pixels,
    int width, int height, int pixelformat)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_set_accumulation_buffer_owned(encoder, pixels,
                                                       width, height,
                                                       pixelformat);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_setopt(sixel_encoder_t *encoder, int arg, char const *value)
{
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    status = sixel_encoder_setopt_owned(encoder, arg, value);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_encode_frame(sixel_encoder_t *encoder, sixel_frame_t *frame,
    sixel_output_t *output)
{
    sixel_thread_budget_scope_t policy_scope;
    SIXELSTATUS status;
    sixel_frame_t *decoded;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    sixel_threading_object_enter(&policy_scope, &encoder->threading, 0);
    decoded = NULL;
    if (frame != NULL &&
        sixel_pixelformat_is_ycbcr(sixel_frame_get_pixelformat(frame))) {
        status = sixel_encoder_prepare_ycbcr(encoder, frame, &decoded);
        if (SIXEL_FAILED(status)) {
            encoder->sixdelta_refinement_needed = 0;
            encoder->sixdelta_painted_pixels = 0u;
        }
    }
    if (status == SIXEL_OK) {
        status = sixel_encoder_encode_frame_owned(encoder,
            decoded != NULL ? decoded : frame, output);
    }
    sixel_frame_unref(decoded);
    sixel_thread_budget_leave(&policy_scope);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_encode_bytes(sixel_encoder_t *encoder, unsigned char *bytes,
    int width,
    int height, int pixelformat, unsigned char *palette, int ncolors)
{
    sixel_thread_budget_scope_t policy_scope;
    SIXELSTATUS status;

    status = sixel_encoder_operation_enter(encoder, 0);
    if (status != SIXEL_OK) {
        return status;
    }
    sixel_threading_object_enter(&policy_scope, &encoder->threading, 0);
    status = sixel_encoder_encode_bytes_owned(encoder, bytes, width, height,
        pixelformat, palette, ncolors);
    sixel_thread_budget_leave(&policy_scope);
    sixel_encoder_operation_leave(encoder);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_encoder_encode(sixel_encoder_t *encoder, char const *filename)
{
    sixel_thread_budget_scope_t policy_scope;
    SIXELSTATUS status;
    int created;

    created = encoder == NULL;
    if (created) {
        status = sixel_encoder_new(&encoder, NULL);
        if (status != SIXEL_OK) {
            return status;
        }
    }
    status = sixel_encoder_operation_enter(encoder, 0);
    if (status == SIXEL_OK) {
        sixel_encoder_operation_lock(encoder);
        encoder->operation_playback = 1;
        encoder->playback_owner = sixel_thread_identity_current();
        sixel_encoder_operation_unlock(encoder);
        sixel_threading_object_enter(&policy_scope,
                                      &encoder->threading, 0);
        status = sixel_encoder_encode_owned(encoder, filename);
        sixel_encoder_operation_lock(encoder);
        encoder->operation_playback = 0;
        sixel_encoder_operation_unlock(encoder);
        sixel_thread_budget_leave(&policy_scope);
        sixel_encoder_operation_leave(encoder);
    }
    if (created) {
        sixel_encoder_unref(encoder);
    }
    return status;
}


SIXELAPI SIXELSTATUS
sixel_playback_config_init(sixel_playback_config_t *config,
                           size_t struct_size)
{
    if (config == NULL || struct_size < sizeof(*config)) {
        return SIXEL_BAD_ARGUMENT;
    }
    memset(config, 0, sizeof(*config));
    config->struct_size = sizeof(*config);
    config->capacity = SIXEL_PLAYBACK_DEFAULT_CAPACITY;
    config->palette_mode = SIXEL_PLAYBACK_PALETTE_PER_FRAME;

    return SIXEL_OK;
}

SIXELAPI SIXELSTATUS
sixel_playback_options_init(sixel_playback_options_t *options,
                            size_t struct_size)
{
    size_t supported;

    supported = offsetof(sixel_playback_options_t, palette_source);
    if (struct_size >= sizeof(*options)) {
        supported = sizeof(*options);
    } else if (struct_size != supported) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (options == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    memset(options, 0, supported);
    options->struct_size = supported;
    options->threshold_limit = 255u;

    return SIXEL_OK;
}

/* Detach PLAYBACK from its encoder and release everything it retained. */
static void
sixel_playback_destroy(sixel_playback_t *playback)
{
    sixel_encoder_t *encoder;
    sixel_allocator_t *allocator;

    encoder = playback->encoder;
    allocator = playback->allocator;
    if (playback->threaded != 0) {
        sixel_encoder_frame_pipeline_dispose(&playback->pipeline);
    }
    sixel_encoder_operation_lock(encoder);
    encoder->playback_attached = 0;
    if (encoder->operation_initialized) {
        sixel_cond_broadcast(&encoder->operation_cond);
    }
    sixel_encoder_operation_unlock(encoder);
    if (playback->output != NULL) {
        sixel_output_unref(playback->output);
    }
    sixel_encoder_unref(encoder);
    sixel_allocator_free(allocator, playback);
    sixel_allocator_unref(allocator);
}

SIXELAPI SIXELSTATUS
sixel_playback_new(sixel_playback_t **playback,
                   sixel_encoder_t *encoder,
                   sixel_output_t *output,
                   sixel_playback_config_t const *config,
                   sixel_allocator_t *allocator)
{
    sixel_thread_budget_scope_t policy_scope;
    sixel_threading_snapshot_t policy;
    sixel_playback_config_t defaults;
    sixel_playback_t *object;
    SIXELSTATUS status;

    if (playback == NULL || encoder == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *playback = NULL;
    if (encoder->output_bpc) {
        sixel_helper_set_additional_message(
            "ICC output bpc=1 requires a loaded PNG with an embedded ICC.");
        return SIXEL_BAD_ARGUMENT;
    }
    (void)sixel_playback_config_init(&defaults, sizeof(defaults));
    if (config != NULL) {
        if (config->struct_size < sizeof(*config)) {
            sixel_helper_set_additional_message(
                "sixel_playback_new: unsupported configuration size.");
            return SIXEL_BAD_ARGUMENT;
        }
        defaults = *config;
    }
    if (defaults.capacity < 1u ||
            defaults.capacity > SIXEL_PLAYBACK_CAPACITY_MAX) {
        sixel_helper_set_additional_message(
            "sixel_playback_new: capacity is out of range.");
        return SIXEL_BAD_ARGUMENT;
    }
    if (defaults.palette_mode != SIXEL_PLAYBACK_PALETTE_PER_FRAME &&
            defaults.palette_mode != SIXEL_PLAYBACK_PALETTE_LATEST &&
            defaults.palette_mode != SIXEL_PLAYBACK_PALETTE_AUTO) {
        sixel_helper_set_additional_message(
            "sixel_playback_new: palette mode is not implemented.");
        return SIXEL_NOT_IMPLEMENTED;
    }
    if (allocator == NULL) {
        status = sixel_allocator_new(&allocator, NULL, NULL, NULL, NULL);
        if (SIXEL_FAILED(status)) {
            return status;
        }
    } else {
        sixel_allocator_ref(allocator);
    }
    object = (sixel_playback_t *)sixel_allocator_malloc(allocator,
                                                        sizeof(*object));
    if (object == NULL) {
        sixel_allocator_unref(allocator);
        sixel_helper_set_additional_message(
            "sixel_playback_new: sixel_allocator_malloc() failed.");
        return SIXEL_BAD_ALLOCATION;
    }
    memset(object, 0, sizeof(*object));
    object->allocator = allocator;
    object->encoder = encoder;
    object->output = output;
    object->capacity = defaults.capacity;
    object->done = defaults.done;
    object->done_context = defaults.done_context;

    /* Attach inside an ordinary operation so no call is in progress. */
    status = sixel_encoder_operation_enter(encoder,
                                           SIXEL_ENCODER_OPERATION_NORMAL);
    if (SIXEL_FAILED(status)) {
        sixel_allocator_free(allocator, object);
        sixel_allocator_unref(allocator);
        return status;
    }
    if (encoder->fdrcs != 0 || encoder->progressive_context != NULL ||
            encoder->presentation != NULL) {
        sixel_encoder_operation_leave(encoder);
        sixel_allocator_free(allocator, object);
        sixel_allocator_unref(allocator);
        sixel_helper_set_additional_message(
            "sixel_playback_new: DRCS, progressive repair and paired "
            "presentation are not supported.");
        return SIXEL_BAD_ARGUMENT;
    }
    sixel_encoder_operation_lock(encoder);
    encoder->playback_attached = 1;
    sixel_encoder_operation_unlock(encoder);
    sixel_encoder_operation_leave(encoder);
    sixel_encoder_ref(encoder);
    if (output != NULL) {
        sixel_output_ref(output);
    }

    /* A supplied config is an override, including its default zero value.
     * NULL config inherits the encoder. Freeze this choice for both worker
     * and synchronous submission without changing the encoder's policy. */
    sixel_threading_policy_resolve(&encoder->threading, 0, &policy);
    if (config != NULL) {
        policy.options.palette = defaults.palette_mode ==
                SIXEL_PLAYBACK_PALETTE_LATEST
            ? SIXEL_THREADING_PALETTE_LATEST
            : defaults.palette_mode == SIXEL_PLAYBACK_PALETTE_AUTO
                ? SIXEL_THREADING_PALETTE_AUTO : SIXEL_THREADING_PALETTE_FRAME;
        policy.options.palette_override = 1;
    }
    sixel_threading_policy_enter(&policy_scope, &policy);
    status = sixel_encoder_frame_pipeline_init(&object->pipeline, encoder,
                                               output, 1);
    sixel_thread_budget_leave(&policy_scope);
    if (SIXEL_FAILED(status)) {
        sixel_playback_destroy(object);
        return status;
    }
    object->pipeline.playback = object;
#if defined(HAVE_METAL)
    /* Neither warm-up owns frame state. The first real frame still
     * validates the configuration and allocates the matching canvas. */
    if (encoder->sixdelta_enabled &&
            (encoder->gpu_policy == SIXEL_GPU_POLICY_FORCE ||
             encoder->gpu_policy == SIXEL_GPU_POLICY_OFFLOAD) &&
            encoder->working->space == SIXEL_COLORSPACE_SRGB &&
            encoder->output_colorspace == SIXEL_COLORSPACE_SRGB &&
            encoder->output_color_definition == SIXEL_PALETTE_OUTPUT_LEGACY &&
            !encoder->ormode) {
        sixel_retained_metal_prepare_async();
        if (encoder->lut_policy == SIXEL_LUT_POLICY_NONE &&
                encoder->method_for_diffuse == SIXEL_DIFFUSE_NONE) {
            if (encoder->precision_requested == SIXEL_OPTION_PRECISION_FLOAT32)
                sixel_dither_none_metal_float32_prepare_delta_async();
            else if (encoder->precision_requested ==
                    SIXEL_OPTION_PRECISION_8BIT)
                sixel_gpu_palette_metal_prepare_none_8bit_async();
        }
    }
#endif
#if SIXEL_ENABLE_THREADS
    if (object->pipeline.initialized != 0) {
        object->pipeline.handoff_mode = SIXEL_ENCODER_HANDOFF_PIPELINE;
        object->pipeline.queue_limit = (int)object->capacity;
        if ((encoder->playback_test_hooks == NULL ||
                !encoder->playback_test_hooks->force_synchronous) &&
            sixel_thread_create(&object->pipeline.thread,
                                sixel_encoder_frame_pipeline_worker,
                                &object->pipeline) == SIXEL_OK) {
            object->pipeline.started = 1;
            object->threaded = 1;
        } else {
            /* Encode in the submitting thread instead. */
            sixel_encoder_frame_pipeline_dispose(&object->pipeline);
        }
    }
#endif
    *playback = object;

    return SIXEL_OK;
}

/* Wait on the pipeline condition until DEADLINE; negative waits forever.
 * Returns nonzero once the deadline has passed. */
static int
sixel_playback_wait_locked(sixel_playback_t *playback, double deadline)
{
    double remaining;
    struct sixel_playback_test_hooks const *hooks;

    hooks = playback->encoder->playback_test_hooks;
    if (hooks != NULL && hooks->waiting != NULL) {
        hooks->waiting(hooks->context);
    }
    if (deadline < 0.0) {
        sixel_cond_wait(&playback->pipeline.cond, &playback->pipeline.mutex);
        return 0;
    }
    remaining = deadline - sixel_timer_now();
    if (remaining <= 0.0) {
        return 1;
    }
    (void)sixel_cond_timedwait(&playback->pipeline.cond,
                               &playback->pipeline.mutex,
                               (int)(remaining * 1000.0) + 1);
    return 0;
}

static double
sixel_playback_deadline(int timeout_ms)
{
    return timeout_ms < 0 ? -1.0
        : sixel_timer_now() + (double)timeout_ms / 1000.0;
}

SIXELAPI SIXELSTATUS
sixel_playback_reserve(sixel_playback_t *playback,
                       int mode,
                       int timeout_ms,
                       sixel_playback_ticket_t *ticket)
{
    SIXELSTATUS status;
    double deadline;

    if (playback == NULL || ticket == NULL ||
            (mode != SIXEL_PLAYBACK_NOWAIT && mode != SIXEL_PLAYBACK_WAIT)) {
        return SIXEL_BAD_ARGUMENT;
    }
    ticket->owner = NULL;
    ticket->id = 0u;
    if (playback->threaded == 0) {
        /* Synchronous playback encodes inside submission, so only
         * reservations hold slots and nothing else could free one. */
        if (playback->failure != SIXEL_OK) {
            return playback->failure;
        }
        if (playback->admitted >= playback->capacity) {
            ++playback->rejected;
            return mode == SIXEL_PLAYBACK_NOWAIT ? SIXEL_QUEUE_FULL
                                                 : SIXEL_TIMEOUT;
        }
        ++playback->reserved;
        ++playback->admitted;
        ticket->owner = playback;
        ticket->id = ++playback->next_ticket;
        return SIXEL_OK;
    }

    deadline = sixel_playback_deadline(timeout_ms);
    status = SIXEL_OK;
    sixel_mutex_lock(&playback->pipeline.mutex);
    for (;;) {
        if (playback->pipeline.worker_status != SIXEL_OK) {
            status = playback->pipeline.worker_status;
            break;
        }
        if (playback->admitted < playback->capacity) {
            ++playback->admitted;
            ++playback->reserved;
            ticket->owner = playback;
            ticket->id = ++playback->next_ticket;
            break;
        }
        if (mode == SIXEL_PLAYBACK_NOWAIT) {
            ++playback->rejected;
            status = SIXEL_QUEUE_FULL;
            break;
        }
        if (sixel_playback_wait_locked(playback, deadline) != 0) {
            ++playback->rejected;
            status = SIXEL_TIMEOUT;
            break;
        }
    }
    sixel_mutex_unlock(&playback->pipeline.mutex);

    return status;
}

SIXELAPI void
sixel_playback_release_reservation(sixel_playback_t *playback,
                                   sixel_playback_ticket_t *ticket)
{
    if (playback == NULL || ticket == NULL || ticket->owner != playback ||
            ticket->id == 0u) {
        return;
    }
    ticket->owner = NULL;
    ticket->id = 0u;
    if (playback->threaded != 0) {
        sixel_mutex_lock(&playback->pipeline.mutex);
    }
    --playback->reserved;
    --playback->admitted;
    if (playback->threaded != 0) {
        sixel_cond_broadcast(&playback->pipeline.cond);
        sixel_mutex_unlock(&playback->pipeline.mutex);
    }
}

/* Playback samples the palette source in the displayed frame's encoding.
 * PROFILE_RGB identifies a kind of view; each view carries its own model. */
static int
sixel_playback_palette_source_matches(sixel_frame_t *frame,
                                      sixel_frame_t *source)
{
    sixel_frame_pixels_view_t image;
    sixel_frame_pixels_view_t palette;
    int image_layout;
    int palette_layout;

    if (source == frame ||
        SIXEL_FAILED(sixel_encoder_frame_get_pixels_view(frame, &image)) ||
        SIXEL_FAILED(sixel_encoder_frame_get_pixels_view(source, &palette)) ||
        palette.width <= 0 || palette.height <= 0 ||
        (palette.pixels == NULL && palette.pixels_float32 == NULL) ||
        (image.pixelformat & SIXEL_FORMATTYPE_PALETTE) != 0) {
        return 0;
    }
    image_layout = SIXEL_WORKFORMAT_IS_FLOAT32(image.pixelformat)
        ? SIXEL_PIXELFORMAT_RGBFLOAT32 : image.pixelformat;
    palette_layout = SIXEL_WORKFORMAT_IS_FLOAT32(palette.pixelformat)
        ? SIXEL_PIXELFORMAT_RGBFLOAT32 : palette.pixelformat;
    if (image_layout != palette_layout) {
        return 0;
    }
    if (sixel_pixelformat_is_ycbcr(image_layout)) {
        return sixel_frame_ycbcr_matches(frame, source);
    }
    if (image.rgb_definition == NULL && palette.rgb_definition == NULL) {
        return image.colorspace == palette.colorspace;
    }
    if (image.rgb_definition == NULL) {
        return sixel_cdef_matches_srgb(palette.rgb_definition,
                                       image.colorspace);
    }
    if (palette.rgb_definition == NULL) {
        return sixel_cdef_matches_srgb(image.rgb_definition,
                                       palette.colorspace);
    }
    return sixel_cdef_same_rgb(image.rgb_definition, palette.rgb_definition);
}

/* Take a reference to FRAME, or a private copy when encoding would write to
 * pixels that the caller declared read-only. */
static SIXELSTATUS
sixel_playback_hold_frame(sixel_playback_t *playback, sixel_frame_t *frame,
                          int flags, sixel_frame_t **held)
{
    sixel_encoder_t *encoder;

    encoder = playback->encoder;
    if ((flags & SIXEL_PLAYBACK_OPTION_READONLY) != 0 &&
            (encoder->gamut_mapper != NULL ||
             sixel_encoder_handoff_needs_preplan_clone(encoder, frame))) {
        return sixel_encoder_frame_clone(frame, encoder->allocator, held);
    }
    sixel_frame_ref(frame);
    *held = frame;
    return SIXEL_OK;
}

SIXELAPI SIXELSTATUS
sixel_playback_submit_reserved(sixel_playback_t *playback,
                               sixel_playback_ticket_t *ticket,
                               sixel_frame_t *frame,
                               sixel_playback_options_t const *options)
{
    sixel_thread_budget_scope_t policy_scope;
    sixel_encoder_frame_handoff_meta_t metadata;
    sixel_playback_options_t defaults;
    SIXELSTATUS status;

    if (playback == NULL || ticket == NULL || ticket->owner != playback ||
            ticket->id == 0u) {
        return SIXEL_BAD_ARGUMENT;
    }
    (void)sixel_playback_options_init(&defaults, sizeof(defaults));
    if (frame == NULL ||
            (options != NULL && options->struct_size < sizeof(*options) &&
             options->struct_size !=
                 offsetof(sixel_playback_options_t, palette_source))) {
        sixel_playback_release_reservation(playback, ticket);
        return SIXEL_BAD_ARGUMENT;
    }
    if (options != NULL) {
        memcpy(&defaults, options, options->struct_size < sizeof(defaults)
            ? options->struct_size : sizeof(defaults));
    }
    if (defaults.palette_source != NULL &&
        !sixel_playback_palette_source_matches(frame,
                                               defaults.palette_source)) {
        sixel_playback_release_reservation(playback, ticket);
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_playback_hold_frame(playback, frame, defaults.flags,
                                       &frame);
    if (SIXEL_FAILED(status)) {
        sixel_playback_release_reservation(playback, ticket);
        return status;
    }

    memset(&metadata, 0, sizeof(metadata));
    metadata.frame_no = sixel_frame_get_frame_no(frame);
    metadata.loop_no = sixel_frame_get_loop_no(frame);
    metadata.delay = sixel_frame_get_delay(frame);
    metadata.multiframe = sixel_frame_get_multiframe(frame);
    metadata.user_tag = defaults.user_tag;
    metadata.palette_source.frame = defaults.palette_source;
    if (metadata.palette_source.frame != NULL) {
        sixel_frame_ref(metadata.palette_source.frame);
    }
    metadata.option_flags = defaults.flags;
    metadata.origin_x = defaults.origin_x;
    metadata.origin_y = defaults.origin_y;
    metadata.threshold_limit = defaults.threshold_limit;
    metadata.admitted_at = sixel_timer_now();
    ticket->owner = NULL;
    ticket->id = 0u;

    if (playback->threaded == 0) {
        /* Mirror sixel_encoder_encode_frame() in the calling thread. */
        --playback->reserved;
        metadata.sequence = ++playback->next_sequence;
        ++playback->submitted;
        status = sixel_encoder_operation_enter(playback->encoder,
            SIXEL_ENCODER_OPERATION_PLAYBACK);
        if (status == SIXEL_OK) {
            sixel_threading_policy_enter(&policy_scope,
                                         &playback->pipeline.policy);
            status = sixel_encoder_playback_frame_begin(&playback->pipeline,
                                                        &metadata);
            if (status == SIXEL_OK) {
                status = sixel_encoder_pipeline_encode_frame(
                    &playback->pipeline, frame, &metadata);
            }
            sixel_encoder_playback_frame_done(&playback->pipeline,
                                              &metadata, status, 1);
            sixel_thread_budget_leave(&policy_scope);
            sixel_encoder_operation_leave(playback->encoder);
        } else {
            sixel_encoder_playback_frame_done(&playback->pipeline,
                                              &metadata, status, 0);
        }
        if (SIXEL_FAILED(status) && playback->failure == SIXEL_OK) {
            playback->failure = status;
        }
        sixel_frame_unref(frame);
        return status;
    }

    sixel_mutex_lock(&playback->pipeline.mutex);
    --playback->reserved;
    status = playback->pipeline.worker_status;
    if (status != SIXEL_OK || playback->pipeline.worker_exited != 0) {
        --playback->admitted;
        sixel_cond_broadcast(&playback->pipeline.cond);
        sixel_mutex_unlock(&playback->pipeline.mutex);
        sixel_frame_unref(frame);
        sixel_frame_unref(metadata.palette_source.frame);
        return status != SIXEL_OK ? status : SIXEL_RUNTIME_ERROR;
    }
    metadata.sequence = ++playback->next_sequence;
    ++playback->submitted;
    playback->pipeline.queue[playback->pipeline.queue_tail] = frame;
    playback->pipeline.queue_meta[playback->pipeline.queue_tail] = metadata;
    playback->pipeline.queue_tail = (playback->pipeline.queue_tail + 1)
        % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS;
    ++playback->pipeline.queue_count;
    sixel_cond_broadcast(&playback->pipeline.cond);
    sixel_mutex_unlock(&playback->pipeline.mutex);

    return SIXEL_OK;
}

SIXELAPI SIXELSTATUS
sixel_playback_submit(sixel_playback_t *playback,
                      sixel_frame_t *frame,
                      int mode,
                      int timeout_ms,
                      sixel_playback_options_t const *options)
{
    sixel_playback_ticket_t ticket;
    SIXELSTATUS status;

    if (frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    status = sixel_playback_reserve(playback, mode, timeout_ms, &ticket);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    return sixel_playback_submit_reserved(playback, &ticket, frame, options);
}

/* Complete every queued frame that has not started with SIXEL_INTERRUPTED. */
static void
sixel_playback_discard_queued(sixel_playback_t *playback)
{
    sixel_frame_t *frames[SIXEL_ENCODER_FRAME_PIPELINE_SLOTS];
    sixel_encoder_frame_handoff_meta_t
        metas[SIXEL_ENCODER_FRAME_PIPELINE_SLOTS];
    sixel_encoder_frame_pipeline_t *pipeline;
    int count;
    int index;

    pipeline = &playback->pipeline;
    count = 0;
    sixel_mutex_lock(&pipeline->mutex);
    while (pipeline->queue_count > 0) {
        frames[count] = pipeline->queue[pipeline->queue_head];
        metas[count] = pipeline->queue_meta[pipeline->queue_head];
        pipeline->queue[pipeline->queue_head] = NULL;
        pipeline->queue_head = (pipeline->queue_head + 1)
            % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS;
        --pipeline->queue_count;
        ++count;
    }
    sixel_cond_broadcast(&pipeline->cond);
    sixel_mutex_unlock(&pipeline->mutex);
    for (index = 0; index < count; ++index) {
        sixel_encoder_playback_frame_done(pipeline, &metas[index],
                                          SIXEL_INTERRUPTED, 0);
        sixel_frame_unref(frames[index]);
    }
}

SIXELAPI SIXELSTATUS
sixel_playback_drain(sixel_playback_t *playback, int timeout_ms)
{
    SIXELSTATUS status;
    double deadline;
    int exited;

    if (playback == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (playback->threaded == 0) {
        return playback->failure;
    }
    deadline = sixel_playback_deadline(timeout_ms);
    status = SIXEL_OK;
    sixel_mutex_lock(&playback->pipeline.mutex);
    while (playback->admitted > playback->reserved &&
            playback->pipeline.worker_exited == 0 &&
            playback->pipeline.worker_status == SIXEL_OK) {
        if (sixel_playback_wait_locked(playback, deadline) != 0) {
            status = SIXEL_TIMEOUT;
            break;
        }
    }
    if (playback->pipeline.worker_status != SIXEL_OK) {
        status = playback->pipeline.worker_status;
        /* A stopped worker reports its own frames first and never starts
         * the queued ones; complete those after it is gone. */
        while (playback->pipeline.worker_exited == 0) {
            sixel_cond_wait(&playback->pipeline.cond,
                            &playback->pipeline.mutex);
        }
    }
    exited = playback->pipeline.worker_exited;
    sixel_mutex_unlock(&playback->pipeline.mutex);
    if (exited != 0) {
        sixel_playback_discard_queued(playback);
    }

    return status;
}

SIXELAPI SIXELSTATUS
sixel_playback_cancel(sixel_playback_t *playback)
{
    int index;
    int exited;

    if (playback == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (playback->threaded == 0) {
        return SIXEL_OK;
    }
    /* The worker reports cancelled frames, keeping callbacks on one thread
     * and in submission order; a stopped worker leaves that to us. */
    sixel_mutex_lock(&playback->pipeline.mutex);
    playback->cancelled_through = playback->next_sequence;
    for (index = 0; index < playback->pipeline.queue_count; ++index) {
        playback->pipeline.queue_meta[(playback->pipeline.queue_head + index)
            % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS].cancelled = 1;
    }
    exited = playback->pipeline.worker_exited;
    sixel_cond_broadcast(&playback->pipeline.cond);
    sixel_mutex_unlock(&playback->pipeline.mutex);
    if (exited != 0) {
        sixel_playback_discard_queued(playback);
    }

    return SIXEL_OK;
}

SIXELAPI SIXELSTATUS
sixel_playback_get_stage_sample(sixel_playback_t *playback, uint64_t sequence,
    sixel_playback_stage_sample_t *sample)
{
    SIXELSTATUS status;
    size_t size;

    if (playback == NULL || sample == NULL || sequence == 0 ||
            sample->struct_size < sizeof(*sample)) return SIXEL_BAD_ARGUMENT;
    size = sample->struct_size;
    status = SIXEL_FALSE;
    if (playback->threaded) sixel_mutex_lock(&playback->pipeline.mutex);
    if (sequence == playback->last_stages.sequence) {
        *sample = playback->last_stages;
        sample->struct_size = size;
        status = SIXEL_OK;
    }
    if (playback->threaded) sixel_mutex_unlock(&playback->pipeline.mutex);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_playback_get_pipeline_sample(sixel_playback_t *playback,
    uint64_t sequence, sixel_playback_pipeline_sample_t *sample)
{
    SIXELSTATUS status;
    size_t size;

    if (playback == NULL || sample == NULL || sequence == 0 ||
            sample->struct_size < sizeof(*sample)) return SIXEL_BAD_ARGUMENT;
    size = sample->struct_size;
    status = SIXEL_FALSE;
    if (playback->threaded) sixel_mutex_lock(&playback->pipeline.mutex);
    if (sequence == playback->last_pipeline.sequence &&
            (playback->last_pipeline.valid &
             SIXEL_PLAYBACK_PIPELINE_INDEPENDENT)) {
        *sample = playback->last_pipeline;
        sample->struct_size = size;
        status = SIXEL_OK;
    }
    if (playback->threaded) sixel_mutex_unlock(&playback->pipeline.mutex);
    return status;
}

SIXELAPI SIXELSTATUS
sixel_playback_get_queue_sample(sixel_playback_t *playback,
    sixel_playback_queue_sample_t *sample)
{
#if SIXEL_ENABLE_THREADS && SIXEL_ATOMIC_U32_LOCK_FREE
    sixel_playback_queue_sample_t result;
    sixel_playback_independent_t *controller;
    unsigned int i, attempt, head, tail, depth;
    int stable;

    if (playback == NULL || sample == NULL ||
            sample->struct_size < sizeof(*sample)) return SIXEL_BAD_ARGUMENT;
    if (!playback->threaded ||
            !sixel_mutex_trylock(&playback->pipeline.mutex)) return SIXEL_FALSE;
    controller = playback->pipeline.queue_controller;
    if (controller == NULL) {
        sixel_mutex_unlock(&playback->pipeline.mutex);
        return SIXEL_FALSE;
    }
    memset(&result, 0, sizeof(result));
    result.struct_size = sample->struct_size;
    result.pending_palette = (unsigned int)playback->pipeline.queue_count;
    /* Reservations and all active stages share the admission bound; the
     * pending queue is a subset of those admitted frames. */
    result.pending_capacity = playback->capacity;
    stable = 1;
    for (i = 0; i < 4 && stable; ++i) {
        stable = 0;
        /* A moving consumer can invalidate tail-head. Retry a bounded
         * number of times, never report underflow or exceed ring capacity.
         * Unsigned subtraction also handles the ring counter's wrap. */
        for (attempt = 0; attempt < 3; ++attempt) {
            head = sixel_playback_ready_load(&controller->queues[i].head);
            tail = sixel_playback_ready_load(&controller->queues[i].tail);
            depth = (unsigned int)((uint64_t)tail + UINT_MAX + 1u - head);
            if (head == sixel_playback_ready_load(
                    &controller->queues[i].head)
                    && depth <= SIXEL_PLAYBACK_RING_CAPACITY) {
                result.depth[i] = depth;
                result.capacity[i] = SIXEL_PLAYBACK_RING_CAPACITY;
                stable = 1;
                break;
            }
        }
    }
    sixel_mutex_unlock(&playback->pipeline.mutex);
    if (!stable) return SIXEL_FALSE;
    result.valid = 1;
    result.stage_count = 4;
    *sample = result;
    return SIXEL_OK;
#else
    /* The mutex-backed atomic fallback cannot promise a nonblocking read. */
    if (playback == NULL || sample == NULL ||
            sample->struct_size < sizeof(*sample)) return SIXEL_BAD_ARGUMENT;
    return SIXEL_FALSE;
#endif
}

SIXELAPI SIXELSTATUS
sixel_playback_get_stats(sixel_playback_t *playback,
                         sixel_playback_stats_t *stats)
{
    double now;
    int index;
    int position;

    if (playback == NULL || stats == NULL ||
            stats->struct_size < sizeof(*stats)) {
        return SIXEL_BAD_ARGUMENT;
    }
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    now = sixel_timer_now();
    if (playback->threaded != 0) {
        sixel_mutex_lock(&playback->pipeline.mutex);
    }
    stats->capacity = playback->capacity;
    stats->depth = playback->admitted;
    stats->reserved = playback->reserved;
    stats->free_slots = playback->admitted < playback->capacity
        ? playback->capacity - playback->admitted : 0u;
    stats->submitted = playback->submitted;
    stats->completed = playback->completed;
    stats->rejected = playback->rejected;
    stats->last_processing_seconds = playback->last_processing_seconds;
    for (index = 0; index < playback->pipeline.queue_count; ++index) {
        position = (playback->pipeline.queue_head + index)
            % SIXEL_ENCODER_FRAME_PIPELINE_SLOTS;
        if (now - playback->pipeline.queue_meta[position].admitted_at >
                stats->oldest_wait_seconds) {
            stats->oldest_wait_seconds =
                now - playback->pipeline.queue_meta[position].admitted_at;
        }
    }
    if (playback->threaded != 0) {
        sixel_mutex_unlock(&playback->pipeline.mutex);
    }

    return SIXEL_OK;
}

SIXELAPI void
sixel_playback_unref(sixel_playback_t *playback)
{
    if (playback == NULL) {
        return;
    }
    if (playback->threaded != 0) {
        (void)sixel_playback_drain(playback, -1);
        sixel_mutex_lock(&playback->pipeline.mutex);
        playback->pipeline.loader_done = 1;
        sixel_cond_broadcast(&playback->pipeline.cond);
        sixel_mutex_unlock(&playback->pipeline.mutex);
        sixel_thread_join(&playback->pipeline.thread);
        playback->pipeline.started = 0;
        sixel_playback_discard_queued(playback);
    }
    sixel_playback_destroy(playback);
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 : */
/* EOF */
