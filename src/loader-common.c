/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2021-2025 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2019 Hayaki Saito
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF, OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 *
 * Shared loader helpers used across backend implementations.  This module
 * centralizes trace logging, thumbnail size hints, and small detection
 * helpers so backend files stay narrow and platform headers remain isolated.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>

#if HAVE_STRING_H
# include <string.h>
#endif
#if HAVE_STDARG_H
# include <stdarg.h>
#endif
#if HAVE_STDINT_H
# include <stdint.h>
#endif

/* Keep SIZE_MAX available even on strict C99 environments. */
#ifndef SIZE_MAX
# define SIZE_MAX ((size_t)-1)
#endif

#include <sixel.h>
#include "pixelformat.h"

#include "cms.h"
#include "cms-hdr.h"
#include "fromhdr.h"
#include "chunk-view.h"
#include "compat_stub.h"
#include "frame-private.h"
#include "loader-common.h"
#include "options.h"
#include "options-registry.h"
#include "pthread-once.h"
#include "timeline-logger.h"

int
loader_cms_black_point_compensation(void)
{
    return loader_resolve_boolean_suboption(NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(cms_black_point_compensation), 0);
}

static char const *const loader_hdr_names[] = {
    NULL, "bt709-pq", "bt709-hlg", "display-p3-pq", "display-p3-hlg",
    "rec2020-pq", "rec2020-hlg"
};

int
loader_hdr_is_source(char const *name)
{
    int i;

    for (i = 1; name != NULL && i < 7; ++i) {
        if (strcmp(name, loader_hdr_names[i]) == 0) {
            return i;
        }
    }
    return 0;
}

char const *
loader_hdr_source(char const *base, char const *metadata)
{
    int source;

    source = loader_resolve_int_suboption(base,
        strcmp(base, "libpng") == 0
            ? SIXEL_SUBOPTION_BINDING_ID_1(libpng_hdr_source)
            : SIXEL_SUBOPTION_BINDING_ID_1(builtin_hdr_source), 0);
    return source > 0 && source < 7 ? loader_hdr_names[source] : metadata;
}

int
loader_hdr_decode(char const *base, float *pixels, size_t count,
                  char const *name)
{
    sixel_cms_hdr_t options;
    int source;
    int libpng;

    source = loader_hdr_is_source(name);
    if (source == 0) {
        return 0;
    }
    libpng = strcmp(base, "libpng") == 0;
    options.transfer = (source % 2) != 0
        ? SIXEL_CMS_HDR_PQ : SIXEL_CMS_HDR_HLG;
    options.primaries = (source - 1) / 2;
    options.reference_white = loader_resolve_double_suboption(base,
        libpng ? SIXEL_SUBOPTION_BINDING_ID_1(libpng_hdr_reference_white)
               : SIXEL_SUBOPTION_BINDING_ID_1(builtin_hdr_reference_white),
        203.0);
    options.peak_luminance = loader_resolve_double_suboption(base,
        libpng ? SIXEL_SUBOPTION_BINDING_ID_1(libpng_hdr_peak_luminance)
               : SIXEL_SUBOPTION_BINDING_ID_1(builtin_hdr_peak_luminance),
        1000.0);
    loader_trace_message("PNGHDR1|source=%s|white=%.9g|peak=%.9g",
        name, options.reference_white, options.peak_luminance);
    return sixel_cms_hdr_convert(pixels, count, &options);
}

int
loader_hdr_finish(float *pixels, size_t count)
{
    size_t i;
    int c;
    int mode;
    volatile double rounded_exposure;
    double exposure;
    double value;
    double luminance;
    double scale;

    mode = loader_resolve_int_suboption(NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(hdr_tonemap_mode),
        SIXEL_BUILTIN_HDR_TONEMAP_AUTO);
    exposure = loader_resolve_double_suboption(NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(hdr_exposure_ev), 0.0);
    /* Round the libm result to double before classifying it. An x87 return
     * register can retain finite 2^1024 even though double overflows. Reject
     * that exposure before changing any pixels. */
    rounded_exposure = pow(2.0, exposure);
    exposure = rounded_exposure;
    if (!isfinite(exposure) || exposure <= 0.0 || pixels == NULL ||
        count > SIZE_MAX / (3u * sizeof(float))) {
        return 0;
    }
    for (i = 0u; i < count; ++i) {
        /* A common luminance factor preserves hue before gamut mapping.
         * Signed RGB is intentional: wide-gamut primaries can be negative. */
        luminance = 0.21263900587151036 * pixels[i * 3u] +
            0.71516867876775593 * pixels[i * 3u + 1u] +
            0.07219231536073371 * pixels[i * 3u + 2u];
        scale = exposure;
        if (mode == SIXEL_BUILTIN_HDR_TONEMAP_AUTO) {
            /* Divide by exposure first at high EV: Y * exposure can
             * overflow even though the rendered result is bounded.
             * Keep the product form below unity to avoid 1 / tiny E. */
            scale = exposure >= 1.0
                ? 1.0 / (1.0 / exposure + fmax(luminance, 0.0))
                : exposure / (1.0 + fmax(luminance, 0.0) * exposure);
        }
        for (c = 0; c < 3; ++c) {
            value = pixels[i * 3u + c];
            if (mode == SIXEL_BUILTIN_HDR_TONEMAP_REINHARD) {
                value = fmax(value, 0.0);
                if (exposure >= 1.0) {
                    value /= 1.0 / exposure + value;
                } else {
                    value *= exposure;
                    value /= 1.0 + value;
                }
            } else {
                value *= scale;
            }
            if (!isfinite(value) || fabs(value) > FLT_MAX) {
                return 0;
            }
            pixels[i * 3u + c] = (float)value;
        }
    }
    return 1;
}

#if defined(__PCC__) || defined(__TINYC__)
# define SIXEL_LOADER_NO_TLS_COMPILER 1
#else
# define SIXEL_LOADER_NO_TLS_COMPILER 0
#endif

#if defined(SIXEL_DISABLE_TLS)
# define SIXEL_LOADER_TLS
# define SIXEL_LOADER_TLS_AVAILABLE 0
#else
#if defined(_MSC_VER)
# define SIXEL_LOADER_TLS __declspec(thread)
# define SIXEL_LOADER_TLS_AVAILABLE 1
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L \
    && !SIXEL_LOADER_NO_TLS_COMPILER
# define SIXEL_LOADER_TLS _Thread_local
# define SIXEL_LOADER_TLS_AVAILABLE 1
#elif (defined(__GNUC__) || defined(__clang__)) \
    && !SIXEL_LOADER_NO_TLS_COMPILER
# define SIXEL_LOADER_TLS __thread
# define SIXEL_LOADER_TLS_AVAILABLE 1
#else
# define SIXEL_LOADER_TLS
# define SIXEL_LOADER_TLS_AVAILABLE 0
#endif
#endif

static int wic_ico_minsize_default;
static int wic_ico_minsize;
static int wic_ico_minsize_initialized;
static int libpng_enable_cms_default = 0;
static int libpng_enable_cms = 0;
static int builtin_enable_cms_default = 0;
static int builtin_enable_cms = 0;
static int loader_background_colorspace_initialized;
static int loader_background_colorspace_value = SIXEL_COLORSPACE_SRGB;
static int loader_transparent_policy_initialized;
static int loader_transparent_policy_value =
    SIXEL_LOADER_ALPHA_POLICY_CLEAR;
static int loader_background_policy_initialized;
static int loader_background_policy_value =
    SIXEL_LOADER_BACKGROUND_POLICY_FILE_FIRST;
/*
 * Per-thread temporary override used by loader.c when OSC11 provides
 * a terminal UI background color.
 */
static SIXEL_LOADER_TLS int loader_background_colorspace_override = -1;
static SIXEL_LOADER_TLS int loader_transparent_policy_override = -1;
static SIXEL_LOADER_TLS sixel_loader_suboptions_t const
    *loader_active_suboptions;
/* The selected output black lasts only through a synchronous source load. */
static SIXEL_LOADER_TLS double const *loader_output_black;
#if defined(HAVE_METAL)
#if SIXEL_LOADER_TLS_AVAILABLE
static SIXEL_LOADER_TLS int loader_prefer_metal_pixels;
#endif

SIXEL_INTERNAL_API int
sixel_loader_scope_metal_pixels(int prefer)
{
#if SIXEL_LOADER_TLS_AVAILABLE
    int previous;

    previous = loader_prefer_metal_pixels;
    loader_prefer_metal_pixels = prefer;
    return previous;
#else
    (void)prefer;
    return 0;
#endif
}

SIXEL_INTERNAL_API int
sixel_loader_prefers_metal_pixels(void)
{
#if SIXEL_LOADER_TLS_AVAILABLE
    return loader_prefer_metal_pixels;
#else
    return 0;
#endif
}
#endif

typedef struct sixel_loader_timeline_scope {
    sixel_timeline_logger_t *logger;
    char worker[96];
    int *job_seq;
    unsigned int optional_mask;
    int active;
} sixel_loader_timeline_scope_t;

static SIXEL_LOADER_TLS sixel_loader_timeline_scope_t loader_timeline_scope;

#if SIXEL_ENABLE_THREADS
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
static CRITICAL_SECTION loader_background_mutex;
static INIT_ONCE loader_background_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK
loader_background_lock_init_once(PINIT_ONCE once,
                                 PVOID parameter,
                                 PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;

    InitializeCriticalSection(&loader_background_mutex);
    return TRUE;
}
# else
#  include <pthread.h>
/*
 * Use runtime initialization so Cosmopolitan/pcc builds avoid warnings from
 * partial pthread struct initializers.
 */
static pthread_mutex_t loader_background_mutex;
SIXEL_PTHREAD_ONCE_DECLARE(loader_background_mutex_once);
static int loader_background_mutex_ready = 0;

static void
loader_background_lock_init_once(void)
{
    int rc;

    rc = pthread_mutex_init(&loader_background_mutex, NULL);
    if (rc == 0) {
        loader_background_mutex_ready = 1;
    }
}
# endif

/*
 * Loader defaults are process-wide even when temporary overrides use TLS.
 * Serialize access so concurrent loads do not race while initializing them.
 */
static void
loader_background_lock(void)
{
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
    BOOL initialized;

    initialized = InitOnceExecuteOnce(&loader_background_once,
                                      loader_background_lock_init_once,
                                      NULL,
                                      NULL);
    if (!initialized) {
        abort();
    }
    EnterCriticalSection(&loader_background_mutex);
# else
    int rc;
    int once_status;

    once_status = pthread_once(&loader_background_mutex_once,
                               loader_background_lock_init_once);
    if (once_status != 0 || !loader_background_mutex_ready) {
        abort();
    }

    rc = pthread_mutex_lock(&loader_background_mutex);
    if (rc != 0) {
        abort();
    }
# endif
}

static void
loader_background_unlock(void)
{
# if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__) \
    && !defined(WITH_WINPTHREAD)
    LeaveCriticalSection(&loader_background_mutex);
# else
    int rc;

    if (!loader_background_mutex_ready) {
        abort();
    }
    rc = pthread_mutex_unlock(&loader_background_mutex);
    if (rc != 0) {
        abort();
    }
# endif
}
#else
static void
loader_background_lock(void)
{
}

static void
loader_background_unlock(void)
{
}
#endif

#undef SIXEL_LOADER_TLS
#undef SIXEL_LOADER_TLS_AVAILABLE
#undef SIXEL_LOADER_NO_TLS_COMPILER

#define SIXEL_LOADER_TIMELINE_OPT_COLORSPACE (1u << 0)
#define SIXEL_LOADER_TIMELINE_OPT_BACKGROUND (1u << 1)
#define SIXEL_LOADER_TIMELINE_OPT_ICC        (1u << 2)
#define SIXEL_LOADER_TIMELINE_CB_MAGIC       0x534c544dU

SIXEL_INTERNAL_API sixel_loader_suboptions_t const *
sixel_loader_activate_suboptions(
    sixel_loader_suboptions_t const *suboptions)
{
    sixel_loader_suboptions_t const *previous;

    previous = loader_active_suboptions;
    loader_active_suboptions = suboptions;
    return previous;
}

SIXEL_INTERNAL_API void
sixel_loader_restore_suboptions(
    sixel_loader_suboptions_t const *suboptions)
{
    loader_active_suboptions = suboptions;
}

double const *
loader_cms_output_black(void)
{
    return loader_output_black;
}

double const *
loader_cms_set_output_black(double const *black)
{
    double const *previous;

    previous = loader_output_black;
    loader_output_black = black;
    return previous;
}

sixel_loader_suboptions_t const *
sixel_loader_active_suboptions(void)
{
    return loader_active_suboptions;
}

int
loader_resolve_boolean_suboption(
    char const *base_name,
    char const *binding_identifier,
    int fallback)
{
    sixel_loader_suboptions_t const *suboptions;
    sixel_suboption_key_t const *key_def;
    int value;

    suboptions = sixel_loader_active_suboptions();
    key_def = NULL;
    value = fallback ? 1 : 0;
    if (suboptions == NULL) {
        return sixel_option_resolve_registered_boolean_binding(
            SIXEL_OPTION_SCHEMA_LOADERS,
            base_name,
            binding_identifier,
            fallback);
    }

    key_def = sixel_option_registry_suboption_by_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier);
    if (key_def == NULL ||
        key_def->value_kind != SIXEL_SUBOPTION_VALUE_BOOLEAN ||
        key_def->binding.target_class != SIXEL_SUBOPTION_TARGET_LOADER ||
        key_def->binding.storage_kind != SIXEL_SUBOPTION_STORAGE_INT ||
        key_def->binding.value_offset == SIXEL_SUBOPTION_OFFSET_NONE) {
        return value;
    }
    memcpy(&value,
           (unsigned char const *)suboptions +
               key_def->binding.value_offset,
           sizeof(value));
    return value != 0;
}

int
loader_resolve_int_suboption(
    char const *base_name,
    char const *binding_identifier,
    int fallback)
{
    sixel_loader_suboptions_t const *suboptions;
    sixel_suboption_key_t const *key_def;
    int value;

    suboptions = sixel_loader_active_suboptions();
    key_def = NULL;
    value = fallback;
    if (suboptions == NULL) {
        if (sixel_option_resolve_registered_int_binding(
                SIXEL_OPTION_SCHEMA_LOADERS,
                base_name,
                binding_identifier,
                &value)) {
            return value;
        }
        return fallback;
    }

    key_def = sixel_option_registry_suboption_by_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier);
    if (key_def == NULL ||
        (key_def->value_kind != SIXEL_SUBOPTION_VALUE_CHOICE &&
         key_def->value_kind != SIXEL_SUBOPTION_VALUE_INT) ||
        key_def->binding.target_class != SIXEL_SUBOPTION_TARGET_LOADER ||
        key_def->binding.storage_kind != SIXEL_SUBOPTION_STORAGE_INT ||
        key_def->binding.value_offset == SIXEL_SUBOPTION_OFFSET_NONE) {
        return value;
    }
    memcpy(&value,
           (unsigned char const *)suboptions +
               key_def->binding.value_offset,
           sizeof(value));
    return value;
}

double
loader_resolve_double_suboption(
    char const *base_name,
    char const *binding_identifier,
    double fallback)
{
    sixel_loader_suboptions_t const *suboptions;
    sixel_suboption_key_t const *key_def;
    double value;

    suboptions = sixel_loader_active_suboptions();
    key_def = NULL;
    value = fallback;
    if (suboptions == NULL) {
        if (sixel_option_resolve_registered_double_binding(
                SIXEL_OPTION_SCHEMA_LOADERS,
                base_name,
                binding_identifier,
                &value)) {
            return value;
        }
        return fallback;
    }

    key_def = sixel_option_registry_suboption_by_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier);
    if (key_def == NULL ||
        key_def->value_kind != SIXEL_SUBOPTION_VALUE_DOUBLE ||
        key_def->binding.target_class != SIXEL_SUBOPTION_TARGET_LOADER ||
        key_def->binding.storage_kind != SIXEL_SUBOPTION_STORAGE_DOUBLE ||
        key_def->binding.value_offset == SIXEL_SUBOPTION_OFFSET_NONE) {
        return value;
    }
    memcpy(&value,
           (unsigned char const *)suboptions +
               key_def->binding.value_offset,
           sizeof(value));
    return value;
}

unsigned int
loader_resolve_uint_suboption(
    char const *base_name,
    char const *binding_identifier,
    unsigned int fallback)
{
    sixel_loader_suboptions_t const *suboptions;
    sixel_suboption_key_t const *key_def;
    unsigned int value;
    int stored;

    suboptions = sixel_loader_active_suboptions();
    key_def = NULL;
    value = fallback;
    stored = 0;
    if (suboptions == NULL) {
        if (sixel_option_resolve_registered_uint_binding(
                SIXEL_OPTION_SCHEMA_LOADERS,
                base_name,
                binding_identifier,
                &value)) {
            return value;
        }
        return fallback;
    }

    key_def = sixel_option_registry_suboption_by_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier);
    if (key_def == NULL ||
        key_def->value_kind != SIXEL_SUBOPTION_VALUE_UINT ||
        key_def->binding.target_class != SIXEL_SUBOPTION_TARGET_LOADER ||
        key_def->binding.value_offset == SIXEL_SUBOPTION_OFFSET_NONE) {
        return value;
    }
    if (key_def->binding.storage_kind == SIXEL_SUBOPTION_STORAGE_UINT) {
        memcpy(&value,
               (unsigned char const *)suboptions +
                   key_def->binding.value_offset,
               sizeof(value));
        return value;
    }
    if (key_def->binding.storage_kind != SIXEL_SUBOPTION_STORAGE_INT) {
        return value;
    }
    memcpy(&stored,
           (unsigned char const *)suboptions +
               key_def->binding.value_offset,
           sizeof(stored));
    if (stored < 0) {
        return value;
    }
    return (unsigned int)stored;
}

SIXELSTATUS
loader_resolve_size_suboption(
    char const *base_name,
    char const *binding_identifier,
    size_t fallback,
    size_t *value,
    int *environment_out_of_range)
{
    sixel_loader_suboptions_t const *suboptions;
    sixel_suboption_key_t const *key_def;
    sixel_option_environment_result_t result;
    int overridden;

    suboptions = sixel_loader_active_suboptions();
    key_def = NULL;
    result = SIXEL_OPTION_ENVIRONMENT_UNSET;
    overridden = 0;
    if (value == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *value = fallback;
    if (environment_out_of_range != NULL) {
        *environment_out_of_range = 0;
    }
    key_def = sixel_option_registry_suboption_by_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier);
    if (key_def == NULL ||
        key_def->value_kind != SIXEL_SUBOPTION_VALUE_SIZE ||
        key_def->binding.target_class != SIXEL_SUBOPTION_TARGET_LOADER ||
        key_def->binding.storage_kind != SIXEL_SUBOPTION_STORAGE_SIZE ||
        key_def->binding.value_offset == SIXEL_SUBOPTION_OFFSET_NONE) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (suboptions != NULL) {
        memcpy(value,
               (unsigned char const *)suboptions +
                   key_def->binding.value_offset,
               sizeof(*value));
        if (key_def->binding.override_offset !=
            SIXEL_SUBOPTION_OFFSET_NONE) {
            memcpy(&overridden,
                   (unsigned char const *)suboptions +
                       key_def->binding.override_offset,
                   sizeof(overridden));
        }
        if (overridden != 0) {
            return SIXEL_OK;
        }
    }

    result = sixel_option_resolve_registered_size_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier,
        value);
    if (environment_out_of_range != NULL &&
        result == SIXEL_OPTION_ENVIRONMENT_RANGE) {
        *environment_out_of_range = 1;
    }
    if (result == SIXEL_OPTION_ENVIRONMENT_MATCH ||
        result == SIXEL_OPTION_ENVIRONMENT_UNSET) {
        return SIXEL_OK;
    }
    return SIXEL_BAD_INPUT;
}

int
loader_png_trns_keycolor_mode(void)
{
    int enabled;

    enabled = loader_resolve_boolean_suboption(
        NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(png_trns_keycolor),
        1);

    /* Mode 2 enables both tRNS and alpha-channel keycolor handling. */
    return enabled != 0 ? 2 : 0;
}

static unsigned int
loader_timeline_optional_bit(char const *role)
{
    if (role == NULL) {
        return 0u;
    }
    if (strcmp(role, "post/colorspace") == 0) {
        return SIXEL_LOADER_TIMELINE_OPT_COLORSPACE;
    }
    if (strcmp(role, "post/background") == 0) {
        return SIXEL_LOADER_TIMELINE_OPT_BACKGROUND;
    }
    if (strcmp(role, "post/icc") == 0) {
        return SIXEL_LOADER_TIMELINE_OPT_ICC;
    }
    return 0u;
}

static int
loader_common_timeline_next_job(void)
{
    int job_id;

    job_id = -1;
    loader_background_lock();
    if (!loader_timeline_scope.active
        || loader_timeline_scope.job_seq == NULL) {
        loader_background_unlock();
        return -1;
    }
    if (*loader_timeline_scope.job_seq < 0) {
        *loader_timeline_scope.job_seq = 0;
    }
    job_id = *loader_timeline_scope.job_seq;
    *loader_timeline_scope.job_seq = job_id + 1;
    loader_background_unlock();
    return job_id;
}

static void
loader_timeline_log_event(char const *role, char const *event, int job_id)
{
    sixel_timeline_logger_t *logger;
    char worker[96];
    size_t worker_length;

    logger = NULL;
    worker[0] = '\0';
    worker_length = 0u;
    loader_background_lock();
    if (!loader_timeline_scope.active || loader_timeline_scope.logger == NULL ||
        role == NULL || event == NULL || job_id < 0) {
        loader_background_unlock();
        return;
    }
    logger = loader_timeline_scope.logger;
    worker_length = strlen(loader_timeline_scope.worker);
    if (worker_length >= sizeof(worker)) {
        worker_length = sizeof(worker) - 1u;
    }
    memcpy(worker, loader_timeline_scope.worker, worker_length);
    worker[worker_length] = '\0';
    loader_background_unlock();

    sixel_timeline_logger_logf(logger,
                      role,
                      worker,
                      event,
                      job_id,
                      -1,
                      0,
                      0,
                      0,
                      0,
                      "");
}

static void
loader_wic_initialize_ico_minsize(void)
{
    unsigned int value;

    value = 0u;

    loader_background_lock();
    if (wic_ico_minsize_initialized) {
        loader_background_unlock();
        return;
    }

    wic_ico_minsize_initialized = 1;
    wic_ico_minsize_default = 0;
    wic_ico_minsize = 0;

    if (!sixel_option_resolve_registered_uint_binding(
            SIXEL_OPTION_SCHEMA_LOADERS,
            "wic",
            SIXEL_SUBOPTION_BINDING_ID_1(wic_ico_minsize),
            &value)) {
        loader_background_unlock();
        return;
    }

    wic_ico_minsize_default = (int)value;
    wic_ico_minsize = wic_ico_minsize_default;
    loader_background_unlock();
}

int
loader_wic_get_ico_minsize(void)
{
    int value;

    loader_wic_initialize_ico_minsize();
    loader_background_lock();
    value = wic_ico_minsize;
    loader_background_unlock();

    return value;
}

unsigned int
loader_resolve_choice_list_suboption(
    char const *base_name,
    char const *binding_identifier,
    unsigned int fallback)
{
    sixel_loader_suboptions_t const *suboptions;
    sixel_suboption_key_t const *key_def;
    unsigned int value;

    suboptions = sixel_loader_active_suboptions();
    key_def = NULL;
    value = fallback;
    if (suboptions == NULL) {
        if (sixel_option_resolve_registered_choice_list_binding(
                SIXEL_OPTION_SCHEMA_LOADERS,
                base_name,
                binding_identifier,
                &value)) {
            return value;
        }
        return fallback;
    }

    key_def = sixel_option_registry_suboption_by_binding(
        SIXEL_OPTION_SCHEMA_LOADERS,
        base_name,
        binding_identifier);
    if (key_def == NULL ||
        key_def->value_kind != SIXEL_SUBOPTION_VALUE_CHOICE_LIST ||
        key_def->binding.target_class != SIXEL_SUBOPTION_TARGET_LOADER ||
        key_def->binding.storage_kind != SIXEL_SUBOPTION_STORAGE_UINT ||
        key_def->binding.value_offset == SIXEL_SUBOPTION_OFFSET_NONE) {
        return value;
    }
    memcpy(&value,
           (unsigned char const *)suboptions +
               key_def->binding.value_offset,
           sizeof(value));
    return value;
}

void
sixel_helper_set_wic_ico_minsize(int size)
{
    loader_wic_initialize_ico_minsize();

    loader_background_lock();
    if (size > 0) {
        wic_ico_minsize = size;
    } else {
        wic_ico_minsize = wic_ico_minsize_default;
    }
    loader_background_unlock();
}

int
loader_libpng_get_enable_cms(void)
{
    int value;

    loader_background_lock();
    value = libpng_enable_cms;
    loader_background_unlock();

    return value;
}

void
sixel_helper_set_libpng_enable_cms(int enable)
{
    loader_background_lock();
    if (enable >= 0) {
        libpng_enable_cms = enable != 0 ? 1 : 0;
    } else {
        libpng_enable_cms = libpng_enable_cms_default;
    }
    loader_background_unlock();
}

int
loader_builtin_get_enable_cms(void)
{
    int value;

    loader_background_lock();
    value = builtin_enable_cms;
    loader_background_unlock();

    return value;
}

void
sixel_helper_set_builtin_enable_cms(int enable)
{
    loader_background_lock();
    if (enable >= 0) {
        builtin_enable_cms = enable != 0 ? 1 : 0;
    } else {
        builtin_enable_cms = builtin_enable_cms_default;
    }
    loader_background_unlock();
}

SIXEL_INTERNAL_API void
sixel_helper_set_loader_background_colorspace(int colorspace)
{
    loader_background_lock();
    if (colorspace == SIXEL_COLORSPACE_SRGB ||
            colorspace == SIXEL_COLORSPACE_SRGB_LINEAR) {
        loader_background_colorspace_override = colorspace;
    } else {
        loader_background_colorspace_override = -1;
    }
    loader_background_unlock();
}

SIXEL_INTERNAL_API void
sixel_helper_set_loader_transparent_policy(int policy)
{
    loader_background_lock();
    if (policy == SIXEL_LOADER_ALPHA_POLICY_COMPOSITE ||
            policy == SIXEL_LOADER_ALPHA_POLICY_CLEAR ||
            policy == SIXEL_LOADER_ALPHA_POLICY_KEEP) {
        loader_transparent_policy_override = policy;
    } else {
        loader_transparent_policy_override = -1;
    }
    loader_background_unlock();
}

static void
loader_background_initialize_colorspace(void)
{
    int value;

    value = SIXEL_COLORSPACE_SRGB;
    loader_background_lock();
    if (loader_background_colorspace_initialized) {
        loader_background_unlock();
        return;
    }

    loader_background_colorspace_initialized = 1;
    loader_background_colorspace_value = SIXEL_COLORSPACE_SRGB;

    if (sixel_option_resolve_registered_int_binding(
            SIXEL_OPTION_SCHEMA_LOADERS,
            NULL,
            SIXEL_SUBOPTION_BINDING_ID_1(background_colorspace),
            &value)) {
        loader_background_colorspace_value = value;
    }
    loader_background_unlock();
}

static void
loader_initialize_transparent_policy(void)
{
    int policy;
    sixel_suboption_value_t value;

    memset(&value, 0, sizeof(value));
    loader_background_lock();
    if (loader_transparent_policy_initialized) {
        loader_background_unlock();
        return;
    }
    loader_transparent_policy_initialized = 1;
    loader_transparent_policy_value =
        SIXEL_LOADER_ALPHA_POLICY_CLEAR;
    policy = SIXEL_ALPHA_POLICY_AUTO;
    if (sixel_option_resolve_scalar_environment(
            SIXEL_OPTION_SCHEMA_ALPHA_POLICY,
            &value,
            NULL,
            0u) == SIXEL_OPTION_ENVIRONMENT_MATCH) {
        policy = value.int_value;
        if (policy != SIXEL_ALPHA_POLICY_AUTO) {
            loader_transparent_policy_value = policy;
        }
    }
    loader_background_unlock();
}

static void
loader_initialize_background_policy(void)
{
    int value;

    value = SIXEL_LOADER_BACKGROUND_POLICY_FILE_FIRST;
    loader_background_lock();
    if (loader_background_policy_initialized) {
        loader_background_unlock();
        return;
    }
    loader_background_policy_initialized = 1;
    loader_background_policy_value = SIXEL_LOADER_BACKGROUND_POLICY_FILE_FIRST;
    if (sixel_option_resolve_registered_int_binding(
            SIXEL_OPTION_SCHEMA_LOADERS,
            NULL,
            SIXEL_SUBOPTION_BINDING_ID_1(background_policy),
            &value)) {
        loader_background_policy_value = value;
    }
    loader_background_unlock();
}

SIXEL_INTERNAL_API int
loader_background_colorspace(void)
{
    sixel_loader_suboptions_t const *suboptions;
    int override_value;

    suboptions = sixel_loader_active_suboptions();
    loader_background_lock();
    override_value = loader_background_colorspace_override;
    if (override_value == SIXEL_COLORSPACE_SRGB ||
            override_value == SIXEL_COLORSPACE_SRGB_LINEAR) {
        loader_background_unlock();
        return override_value;
    }
    loader_background_unlock();

    if (suboptions != NULL) {
        return suboptions->background_colorspace;
    }

    loader_background_initialize_colorspace();

    loader_background_lock();
    override_value = loader_background_colorspace_value;
    loader_background_unlock();

    return override_value;
}

int
loader_transparent_policy(void)
{
    int override_value;
    int policy;

    loader_background_lock();
    override_value = loader_transparent_policy_override;
    if (override_value == SIXEL_LOADER_ALPHA_POLICY_COMPOSITE ||
            override_value == SIXEL_LOADER_ALPHA_POLICY_CLEAR ||
            override_value == SIXEL_LOADER_ALPHA_POLICY_KEEP) {
        loader_background_unlock();
        return override_value;
    }
    loader_background_unlock();

    loader_initialize_transparent_policy();
    loader_background_lock();
    policy = loader_transparent_policy_value;
    loader_background_unlock();

    return policy;
}

SIXEL_INTERNAL_API int
loader_background_policy(void)
{
    sixel_loader_suboptions_t const *suboptions;
    int policy;

    suboptions = sixel_loader_active_suboptions();
    if (suboptions != NULL) {
        return suboptions->background_policy;
    }

    loader_initialize_background_policy();
    loader_background_lock();
    policy = loader_background_policy_value;
    loader_background_unlock();

    return policy;
}

int
loader_cms_prefer_8bit(void)
{
    return loader_resolve_boolean_suboption(
        NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(cms_prefer_8bit),
        0);
}

unsigned int
loader_cms_rendering_intent_order(void)
{
    return loader_resolve_choice_list_suboption(
        NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(cms_rendering_intent_order),
        0u);
}

SIXEL_INTERNAL_API int
loader_cms_target_colorspace(void)
{
    return loader_resolve_int_suboption(
        NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(cms_target_colorspace),
        SIXEL_COLORSPACE_SRGB_LINEAR);
}

/* Keep the effective CMS consumer contract stable for per-option tests. */
static char const *
loader_cms_target_name(int target_colorspace)
{
    switch (target_colorspace) {
    case SIXEL_COLORSPACE_SRGB:
        return "srgb";
    case SIXEL_COLORSPACE_LAB_D65:
        return "lab-d65";
    case SIXEL_COLORSPACE_OKLAB:
        return "oklab";
    case SIXEL_COLORSPACE_DIN99D:
        return "din99d";
    case SIXEL_COLORSPACE_SRGB_LINEAR:
    default:
        return "srgb-linear";
    }
}

static char const *
loader_cms_pixelformat_name(int pixelformat)
{
    switch (pixelformat) {
    case SIXEL_PIXELFORMAT_RGB888:
        return "rgb888";
    case SIXEL_PIXELFORMAT_RGBFLOAT32:
        return "rgbfloat32";
    case SIXEL_PIXELFORMAT_CIELABFLOAT32:
        return "cielabfloat32";
    case SIXEL_PIXELFORMAT_OKLABFLOAT32:
        return "oklabfloat32";
    case SIXEL_PIXELFORMAT_DIN99DFLOAT32:
        return "din99dfloat32";
    case SIXEL_PIXELFORMAT_LINEARRGBFLOAT32:
    default:
        return "linearrgbfloat32";
    }
}

SIXELAPI int
loader_cms_target_pixelformat(void)
{
    int prefer_8bit;
    int target_colorspace;
    int pixelformat;

    prefer_8bit = loader_cms_prefer_8bit();
    target_colorspace = loader_cms_target_colorspace();
    pixelformat = SIXEL_PIXELFORMAT_LINEARRGBFLOAT32;

    if (prefer_8bit) {
        pixelformat = SIXEL_PIXELFORMAT_RGB888;
    } else {
        switch (target_colorspace) {
        case SIXEL_COLORSPACE_SRGB:
            pixelformat = SIXEL_PIXELFORMAT_RGBFLOAT32;
            break;
        case SIXEL_COLORSPACE_LAB_D65:
            pixelformat = SIXEL_PIXELFORMAT_CIELABFLOAT32;
            break;
        case SIXEL_COLORSPACE_OKLAB:
            pixelformat = SIXEL_PIXELFORMAT_OKLABFLOAT32;
            break;
        case SIXEL_COLORSPACE_DIN99D:
            pixelformat = SIXEL_PIXELFORMAT_DIN99DFLOAT32;
            break;
        case SIXEL_COLORSPACE_SRGB_LINEAR:
        default:
            pixelformat = SIXEL_PIXELFORMAT_LINEARRGBFLOAT32;
            break;
        }
    }
    if (sixel_trace_topic_is_enabled("loader_contract")) {
        fprintf(stderr,
                "LSXLDR1|cms_target=%s|prefer_8bit=%d|pixelformat=%s\n",
                loader_cms_target_name(target_colorspace),
                prefer_8bit,
                loader_cms_pixelformat_name(pixelformat));
    }
    return pixelformat;
}

SIXEL_INTERNAL_API void
sixel_helper_set_loader_cms_engine(int engine)
{
    if (engine < 0) {
        sixel_cms_set_engine(SIXEL_CMS_ENGINE_AUTO);
        return;
    }

    sixel_cms_set_engine((sixel_cms_engine_t)engine);
}

static unsigned short
loader_exif_read_u16(unsigned char const *data, int little_endian)
{
    if (data == NULL) {
        return 0u;
    }
    if (little_endian) {
        return (unsigned short)((unsigned short)data[0] |
                                (unsigned short)data[1] << 8u);
    }

    return (unsigned short)((unsigned short)data[0] << 8u |
                            (unsigned short)data[1]);
}

static unsigned int
loader_exif_read_u32(unsigned char const *data, int little_endian)
{
    if (data == NULL) {
        return 0u;
    }
    if (little_endian) {
        return (unsigned int)data[0] |
               ((unsigned int)data[1] << 8u) |
               ((unsigned int)data[2] << 16u) |
               ((unsigned int)data[3] << 24u);
    }

    return ((unsigned int)data[0] << 24u) |
           ((unsigned int)data[1] << 16u) |
           ((unsigned int)data[2] << 8u) |
           (unsigned int)data[3];
}

SIXEL_INTERNAL_API int
loader_exif_parse_orientation(unsigned char const *data,
                              size_t size,
                              int *orientation)
{
    int little_endian;
    unsigned short magic;
    unsigned int ifd_offset;
    unsigned short entry_count;
    size_t entries_offset;
    size_t index;
    unsigned short tag;
    unsigned short type;
    unsigned int count;
    unsigned int value_field;
    int parsed_orientation;
    size_t max_entries;

    little_endian = 0;
    magic = 0u;
    ifd_offset = 0u;
    entry_count = 0u;
    entries_offset = 0u;
    index = 0u;
    tag = 0u;
    type = 0u;
    count = 0u;
    value_field = 0u;
    parsed_orientation = 0;
    max_entries = 0u;

    if (data == NULL || orientation == NULL) {
        return 0;
    }

    if (size >= 6u && memcmp(data, "Exif\0\0", 6u) == 0) {
        data += 6u;
        size -= 6u;
    }

    if (size < 8u) {
        return 0;
    }
    if (data[0] == (unsigned char)'I' && data[1] == (unsigned char)'I') {
        little_endian = 1;
    } else if (data[0] == (unsigned char)'M' &&
               data[1] == (unsigned char)'M') {
        little_endian = 0;
    } else {
        return 0;
    }

    magic = loader_exif_read_u16(data + 2u, little_endian);
    if (magic != 42u) {
        return 0;
    }

    ifd_offset = loader_exif_read_u32(data + 4u, little_endian);
    /*
     * TIFF IFD offsets are relative to the TIFF header start and must
     * reference data after the 8-byte header itself. Offsets before this
     * point are malformed and can cause unbounded entry scans.
     */
    if (ifd_offset < 8u || (size_t)ifd_offset > size - 2u) {
        return 0;
    }
    entry_count = loader_exif_read_u16(data + ifd_offset, little_endian);
    entries_offset = (size_t)ifd_offset + 2u;
    if (entries_offset > size) {
        return 0;
    }
    /*
     * Validate entry_count without subtracting untrusted values from size.
     * This avoids unsigned underflow when entry_count is corrupted.
     */
    max_entries = (size - entries_offset) / 12u;
    if ((size_t)entry_count > max_entries) {
        return 0;
    }

    for (index = 0u; index < (size_t)entry_count; ++index) {
        unsigned char const *entry;

        entry = data + entries_offset + index * 12u;
        tag = loader_exif_read_u16(entry, little_endian);
        if (tag != 0x0112u) {
            continue;
        }

        type = loader_exif_read_u16(entry + 2u, little_endian);
        count = loader_exif_read_u32(entry + 4u, little_endian);
        value_field = loader_exif_read_u32(entry + 8u, little_endian);
        if (type != 3u || count == 0u) {
            return 0;
        }

        if (count == 1u) {
            if (little_endian) {
                parsed_orientation = (int)(value_field & 0xffffu);
            } else {
                parsed_orientation = (int)((value_field >> 16u) & 0xffffu);
            }
        } else {
            if ((size_t)value_field > size - 2u) {
                return 0;
            }
            parsed_orientation = (int)loader_exif_read_u16(
                data + value_field,
                little_endian);
        }

        if (parsed_orientation < 1 || parsed_orientation > 8) {
            return 0;
        }

        *orientation = parsed_orientation;
        return 1;
    }

    return 0;
}

static void
loader_exif_map_coordinates(int orientation,
                            int src_width,
                            int src_height,
                            int dst_x,
                            int dst_y,
                            int *src_x,
                            int *src_y)
{
    int mapped_x;
    int mapped_y;

    mapped_x = dst_x;
    mapped_y = dst_y;
    switch (orientation) {
    case 2:
        mapped_x = src_width - 1 - dst_x;
        mapped_y = dst_y;
        break;
    case 3:
        mapped_x = src_width - 1 - dst_x;
        mapped_y = src_height - 1 - dst_y;
        break;
    case 4:
        mapped_x = dst_x;
        mapped_y = src_height - 1 - dst_y;
        break;
    case 5:
        mapped_x = dst_y;
        mapped_y = dst_x;
        break;
    case 6:
        mapped_x = dst_y;
        mapped_y = src_height - 1 - dst_x;
        break;
    case 7:
        mapped_x = src_width - 1 - dst_y;
        mapped_y = src_height - 1 - dst_x;
        break;
    case 8:
        mapped_x = src_width - 1 - dst_y;
        mapped_y = dst_x;
        break;
    case 1:
    default:
        mapped_x = dst_x;
        mapped_y = dst_y;
        break;
    }

    if (src_x != NULL) {
        *src_x = mapped_x;
    }
    if (src_y != NULL) {
        *src_y = mapped_y;
    }
}

SIXEL_INTERNAL_API SIXELSTATUS
loader_frame_apply_orientation(sixel_frame_t *frame,
                               int orientation)
{
    SIXELSTATUS status;
    sixel_allocator_t *allocator;
    int src_width;
    int src_height;
    int dst_width;
    int dst_height;
    size_t src_pixel_count;
    size_t dst_pixel_count;
    int depth;
    int channels;
    int x;
    int y;
    int src_x;
    int src_y;
    size_t src_index;
    size_t dst_index;
    unsigned char *src_bytes;
    unsigned char *dst_bytes;
    float *src_floats;
    float *dst_floats;
    unsigned char *src_mask;
    unsigned char *dst_mask;
    size_t pixel_stride;

    status = SIXEL_OK;
    allocator = NULL;
    src_width = 0;
    src_height = 0;
    dst_width = 0;
    dst_height = 0;
    src_pixel_count = 0u;
    dst_pixel_count = 0u;
    depth = 0;
    channels = 0;
    x = 0;
    y = 0;
    src_x = 0;
    src_y = 0;
    src_index = 0u;
    dst_index = 0u;
    src_bytes = NULL;
    dst_bytes = NULL;
    src_floats = NULL;
    dst_floats = NULL;
    src_mask = NULL;
    dst_mask = NULL;
    pixel_stride = 0u;

    if (frame == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (orientation <= 1 || orientation > 8) {
        return SIXEL_OK;
    }
    if (frame->width <= 0 || frame->height <= 0 || frame->allocator == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    src_width = frame->width;
    src_height = frame->height;
    if ((size_t)src_width > SIZE_MAX / (size_t)src_height) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    src_pixel_count = (size_t)src_width * (size_t)src_height;
    if (orientation >= 5 && orientation <= 8) {
        dst_width = src_height;
        dst_height = src_width;
    } else {
        dst_width = src_width;
        dst_height = src_height;
    }
    if ((size_t)dst_width > SIZE_MAX / (size_t)dst_height) {
        return SIXEL_BAD_INTEGER_OVERFLOW;
    }
    dst_pixel_count = (size_t)dst_width * (size_t)dst_height;
    allocator = frame->allocator;
    depth = sixel_helper_compute_depth(frame->format.layout);
    if (depth <= 0) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (frame->format.layout == SIXEL_PIXELFORMAT_RGBFLOAT32) {
        if (depth <= 0 || depth % (int)sizeof(float) != 0) {
            return SIXEL_BAD_ARGUMENT;
        }
        channels = depth / (int)sizeof(float);
        if (channels <= 0) {
            return SIXEL_BAD_ARGUMENT;
        }
        if (frame->pixels.f32ptr == NULL) {
            return SIXEL_BAD_ARGUMENT;
        }
        if ((size_t)channels > SIZE_MAX / sizeof(float)) {
            return SIXEL_BAD_INTEGER_OVERFLOW;
        }
        pixel_stride = (size_t)depth;
        if (dst_pixel_count > SIZE_MAX / pixel_stride) {
            return SIXEL_BAD_INTEGER_OVERFLOW;
        }

        dst_floats = (float *)sixel_allocator_malloc(allocator,
                                                     dst_pixel_count *
                                                     pixel_stride);
        if (dst_floats == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
        src_floats = frame->pixels.f32ptr;
        for (y = 0; y < dst_height; ++y) {
            for (x = 0; x < dst_width; ++x) {
                loader_exif_map_coordinates(orientation,
                                            src_width,
                                            src_height,
                                            x,
                                            y,
                                            &src_x,
                                            &src_y);
                src_index = (size_t)src_y * (size_t)src_width + (size_t)src_x;
                dst_index = (size_t)y * (size_t)dst_width + (size_t)x;
                memcpy((unsigned char *)(dst_floats + dst_index * channels),
                       (unsigned char const *)(src_floats +
                                               src_index * channels),
                       pixel_stride);
            }
        }
        frame->pixels.f32ptr = dst_floats;
        sixel_allocator_free(allocator, src_floats);
    } else {
        if (frame->format.layout == SIXEL_PIXELFORMAT_PAL1 ||
            frame->format.layout == SIXEL_PIXELFORMAT_PAL2 ||
            frame->format.layout == SIXEL_PIXELFORMAT_PAL4 ||
            frame->format.layout == SIXEL_PIXELFORMAT_G1 ||
            frame->format.layout == SIXEL_PIXELFORMAT_G2 ||
            frame->format.layout == SIXEL_PIXELFORMAT_G4) {
            return SIXEL_BAD_ARGUMENT;
        }
        if (depth <= 0) {
            return SIXEL_BAD_ARGUMENT;
        }
        if (frame->pixels.u8ptr == NULL) {
            return SIXEL_BAD_ARGUMENT;
        }
        pixel_stride = (size_t)depth;
        if (dst_pixel_count > SIZE_MAX / pixel_stride) {
            return SIXEL_BAD_INTEGER_OVERFLOW;
        }

        dst_bytes = (unsigned char *)sixel_allocator_malloc(allocator,
                                                             dst_pixel_count *
                                                             pixel_stride);
        if (dst_bytes == NULL) {
            return SIXEL_BAD_ALLOCATION;
        }
        src_bytes = frame->pixels.u8ptr;
        for (y = 0; y < dst_height; ++y) {
            for (x = 0; x < dst_width; ++x) {
                loader_exif_map_coordinates(orientation,
                                            src_width,
                                            src_height,
                                            x,
                                            y,
                                            &src_x,
                                            &src_y);
                src_index = (size_t)src_y * (size_t)src_width + (size_t)src_x;
                dst_index = (size_t)y * (size_t)dst_width + (size_t)x;
                memcpy(dst_bytes + dst_index * pixel_stride,
                       src_bytes + src_index * pixel_stride,
                       pixel_stride);
            }
        }
        frame->pixels.u8ptr = dst_bytes;
        sixel_allocator_free(allocator, src_bytes);
    }

    frame->pixel_extent = dst_pixel_count * pixel_stride;
    src_mask = frame->transparent_mask;
    dst_mask = NULL;
    if (src_mask != NULL) {
        if (frame->transparent_mask_size != src_pixel_count) {
            sixel_allocator_free(allocator, src_mask);
            frame->transparent_mask = NULL;
            frame->transparent_mask_size = 0u;
            frame->coverage_extent = 0;
        } else {
            dst_mask = (unsigned char *)sixel_allocator_malloc(allocator,
                                                               dst_pixel_count);
            if (dst_mask == NULL) {
                return SIXEL_BAD_ALLOCATION;
            }
            for (y = 0; y < dst_height; ++y) {
                for (x = 0; x < dst_width; ++x) {
                    loader_exif_map_coordinates(orientation,
                                                src_width,
                                                src_height,
                                                x,
                                                y,
                                                &src_x,
                                                &src_y);
                    src_index = (size_t)src_y * (size_t)src_width +
                                (size_t)src_x;
                    dst_index = (size_t)y * (size_t)dst_width + (size_t)x;
                    dst_mask[dst_index] = src_mask[src_index];
                }
            }
            frame->transparent_mask = dst_mask;
            frame->transparent_mask_size = dst_pixel_count;
            frame->coverage_extent = 0;
            sixel_allocator_free(allocator, src_mask);
        }
    }

    frame->width = dst_width;
    frame->height = dst_height;

    return status;
}

int
loader_thumbnailer_get_size_hint(void)
{
    int size_hint;

    size_hint = (int)loader_resolve_uint_suboption(
        NULL,
        SIXEL_SUBOPTION_BINDING_ID_1(thumbnail_size_hint),
        SIXEL_THUMBNAILER_DEFAULT_SIZE);
    loader_trace_message("LSXTHM2|size=%d", size_hint);

    return size_hint;
}

void
loader_trace_message(char const *format, ...)
{
    va_list args;

    if (!loader_trace_is_enabled()) {
        return;
    }

    fprintf(stderr, "libsixel: ");

    va_start(args, format);
    sixel_compat_vfprintf(stderr, format, args);
    va_end(args);

    fprintf(stderr, "\n");
}


/*
 * Return non-zero when SIXEL_TRACE_TOPIC contains the given token.
 * Supported separators are comma, colon, semicolon, and whitespace.
 */
int
sixel_trace_topic_is_enabled(char const *topic)
{
    return sixel_diagnostics_trace_topic_is_enabled(topic);
}

/* Emit topic-scoped diagnostics selected through SIXEL_TRACE_TOPIC. */
SIXEL_INTERNAL_API void
sixel_trace_topic_message(
    char const *topic,
    char const *format,
    ...)
{
    va_list args;

    if (!sixel_trace_topic_is_enabled(topic)) {
        return;
    }

    fprintf(stderr,
            "libsixel[%s]: ",
            topic != NULL && topic[0] != '\0' ? topic : "trace");

    va_start(args, format);
    sixel_compat_vfprintf(stderr, format, args);
    va_end(args);

    fprintf(stderr, "\n");
    /*
     * Some runtimes keep stderr fully buffered when redirected to pipes.
     * Flush trace lines so test_runner token waits do not stall forever.
     */
    fflush(stderr);
}

void
loader_trace_try(char const *name)
{
    char const *loader_name;

    if (loader_trace_is_enabled()) {
        loader_name = name != NULL && name[0] != '\0' ? name : "unknown";
        fprintf(stderr, "libsixel: trying %s loader\n", loader_name);
        fprintf(stderr,
                "LSXLOAD1|event=try|loader=%s|code=L_TRY\n",
                loader_name);
    }
}

static char const *
loader_trace_status_code(SIXELSTATUS status)
{
    switch (status) {
    case SIXEL_OK:
        return "L_OK";
    case SIXEL_INTERRUPTED:
        return "L_INTERRUPTED";
    case SIXEL_BAD_ALLOCATION:
        return "L_ERR_BAD_ALLOCATION";
    case SIXEL_BAD_ARGUMENT:
        return "L_ERR_BAD_ARGUMENT";
    case SIXEL_BAD_INPUT:
        return "L_ERR_BAD_INPUT";
    case SIXEL_BAD_INTEGER_OVERFLOW:
        return "L_ERR_BAD_INTEGER_OVERFLOW";
    case SIXEL_BAD_FILE_PATH:
        return "L_ERR_BAD_FILE_PATH";
    case SIXEL_BAD_CLIPBOARD:
        return "L_ERR_BAD_CLIPBOARD";
    case SIXEL_LOADER_FAILED:
        return "L_ERR_LOADER_FAILED";
    case SIXEL_NOT_IMPLEMENTED:
        return "L_ERR_NOT_IMPLEMENTED";
    case SIXEL_FALSE:
        return "L_ERR_FALSE";
    case SIXEL_RUNTIME_ERROR:
        return "L_ERR_RUNTIME";
    case SIXEL_LOGIC_ERROR:
        return "L_ERR_LOGIC";
    case SIXEL_FEATURE_ERROR:
        return "L_ERR_FEATURE";
    case SIXEL_LIBC_ERROR:
        return "L_ERR_LIBC";
    case SIXEL_CURL_ERROR:
        return "L_ERR_CURL";
    case SIXEL_JPEG_ERROR:
        return "L_ERR_JPEG";
    case SIXEL_PNG_ERROR:
        return "L_ERR_PNG";
    case SIXEL_WEBP_ERROR:
        return "L_ERR_WEBP";
    case SIXEL_TIFF_ERROR:
        return "L_ERR_TIFF";
    case SIXEL_GDK_ERROR:
        return "L_ERR_GDK";
    case SIXEL_GD_ERROR:
        return "L_ERR_GD";
    case SIXEL_STBI_ERROR:
        return "L_ERR_STBI";
    case SIXEL_STBIW_ERROR:
        return "L_ERR_STBIW";
    case SIXEL_COM_ERROR:
        return "L_ERR_COM";
    case SIXEL_WIC_ERROR:
        return "L_ERR_WIC";
    default:
        break;
    }

    return "L_ERR_UNKNOWN";
}

void
loader_trace_result(char const *name, SIXELSTATUS status)
{
    char const *event;
    char const *loader_name;

    if (!loader_trace_is_enabled()) {
        return;
    }
    loader_name = name != NULL && name[0] != '\0' ? name : "unknown";
    if (SIXEL_SUCCEEDED(status)) {
        fprintf(stderr, "libsixel: loader %s succeeded\n", loader_name);
    } else {
        fprintf(stderr, "libsixel: loader %s failed (%s)\n",
                loader_name, sixel_helper_format_error(status));
    }
    event = SIXEL_SUCCEEDED(status) ? "ok" : "fail";
    fprintf(stderr,
            "LSXLOAD1|event=%s|loader=%s|code=%s\n",
            event,
            loader_name,
            loader_trace_status_code(status));
}

int
loader_trace_is_enabled(void)
{
    return sixel_trace_topic_is_enabled("loader");
}

void
loader_timeline_scope_begin(sixel_timeline_logger_t *logger,
                            char const *worker,
                            int *job_seq)
{
    size_t worker_length;

    loader_background_lock();
    loader_timeline_scope.logger = NULL;
    loader_timeline_scope.worker[0] = '\0';
    loader_timeline_scope.job_seq = NULL;
    loader_timeline_scope.optional_mask = 0u;
    loader_timeline_scope.active = 0;

    if (worker == NULL || worker[0] == '\0' ||
            job_seq == NULL ||
            logger == NULL) {
        loader_background_unlock();
        return;
    }

    worker_length = strlen(worker);
    if (worker_length >= sizeof(loader_timeline_scope.worker)) {
        worker_length = sizeof(loader_timeline_scope.worker) - 1u;
    }
    memcpy(loader_timeline_scope.worker, worker, worker_length);
    loader_timeline_scope.worker[worker_length] = '\0';
    loader_timeline_scope.logger = logger;
    loader_timeline_scope.job_seq = job_seq;
    loader_timeline_scope.optional_mask = 0u;
    loader_timeline_scope.active = 1;
    loader_background_unlock();
}

void
loader_timeline_scope_end(void)
{
    loader_background_lock();
    loader_timeline_scope.logger = NULL;
    loader_timeline_scope.worker[0] = '\0';
    loader_timeline_scope.job_seq = NULL;
    loader_timeline_scope.optional_mask = 0u;
    loader_timeline_scope.active = 0;
    loader_background_unlock();
}

SIXEL_INTERNAL_API int
loader_timeline_phase_start(char const *role)
{
    int job_id;

    job_id = loader_common_timeline_next_job();
    if (job_id < 0 || role == NULL) {
        return -1;
    }

    loader_timeline_log_event(role, "start", job_id);
    return job_id;
}

void
loader_timeline_phase_finish(char const *role,
                             int job_id,
                             SIXELSTATUS status)
{
    char const *event;

    if (role == NULL || job_id < 0 || !loader_timeline_scope.active) {
        return;
    }
    event = SIXEL_SUCCEEDED(status) ? "finish" : "fail";
    loader_timeline_log_event(role, event, job_id);
}

void
loader_timeline_optional_mark(char const *role)
{
    unsigned int bit;
    int job_id;

    if (!loader_timeline_scope.active) {
        return;
    }
    bit = loader_timeline_optional_bit(role);
    if (bit == 0u || (loader_timeline_scope.optional_mask & bit) != 0u) {
        return;
    }

    job_id = loader_timeline_phase_start(role);
    if (job_id >= 0) {
        loader_timeline_log_event(role, "finish", job_id);
    }
    loader_timeline_scope.optional_mask |= bit;
}

SIXEL_INTERNAL_API void
loader_timeline_optional_skip_if_unmarked(char const *role)
{
    unsigned int bit;
    int job_id;

    if (!loader_timeline_scope.active) {
        return;
    }
    bit = loader_timeline_optional_bit(role);
    if (bit == 0u || (loader_timeline_scope.optional_mask & bit) != 0u) {
        return;
    }

    job_id = loader_common_timeline_next_job();
    if (job_id >= 0) {
        loader_timeline_log_event(role, "skip", job_id);
    }
    loader_timeline_scope.optional_mask |= bit;
}

SIXEL_INTERNAL_API void
loader_timeline_callback_state_init(
    sixel_loader_timeline_callback_state_t *state,
    sixel_load_image_function fn_load,
    void *context,
    int header_job_id,
    int decode_job_id)
{
    if (state == NULL) {
        return;
    }
    state->magic = SIXEL_LOADER_TIMELINE_CB_MAGIC;
    state->fn_load = fn_load;
    state->context = context;
    state->header_job_id = header_job_id;
    state->header_closed = 0;
    state->decode_job_id = decode_job_id;
    state->decode_open = decode_job_id >= 0 ? 1 : 0;
}

SIXEL_INTERNAL_API void
loader_timeline_callback_close_header(
    sixel_loader_timeline_callback_state_t *state,
    SIXELSTATUS status)
{
    if (state == NULL || state->header_closed != 0) {
        return;
    }
    if (state->header_job_id >= 0) {
        loader_timeline_phase_finish("header/read",
                                     state->header_job_id,
                                     status);
    }
    state->header_closed = 1;
}

SIXEL_INTERNAL_API void
loader_timeline_callback_close_decode(
    sixel_loader_timeline_callback_state_t *state,
    SIXELSTATUS status)
{
    if (state == NULL || state->decode_open == 0) {
        return;
    }
    if (state->decode_job_id >= 0) {
        loader_timeline_phase_finish("decode/pixels",
                                     state->decode_job_id,
                                     status);
    }
    state->decode_open = 0;
    state->decode_job_id = -1;
}

void *
loader_timeline_unwrap_callback_context(void *context)
{
    sixel_loader_timeline_callback_state_t *state;

    state = (sixel_loader_timeline_callback_state_t *)context;
    while (state != NULL && state->magic == SIXEL_LOADER_TIMELINE_CB_MAGIC) {
        context = state->context;
        state = (sixel_loader_timeline_callback_state_t *)context;
    }
    return context;
}

SIXEL_INTERNAL_API SIXELSTATUS
loader_timeline_emit_frame_callback(sixel_frame_t *frame, void *data)
{
    sixel_loader_timeline_callback_state_t *state;
    SIXELSTATUS status;
    int emit_job_id;
    int next_decode_job_id;

    state = (sixel_loader_timeline_callback_state_t *)data;
    status = SIXEL_BAD_ARGUMENT;
    emit_job_id = -1;
    next_decode_job_id = -1;
    if (state == NULL || state->fn_load == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    if (state->header_closed == 0) {
        loader_timeline_callback_close_header(state, SIXEL_OK);
    }

    loader_timeline_callback_close_decode(state, SIXEL_OK);

    /*
     * The loader timeline must end its decode segment before handing the
     * frame to downstream consumers so callback work is not attributed to
     * loader decode time.
     */
    emit_job_id = loader_timeline_phase_start("emit/frame");
    loader_timeline_phase_finish("emit/frame", emit_job_id, SIXEL_OK);

    status = state->fn_load(frame, state->context);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    next_decode_job_id = loader_timeline_phase_start("decode/pixels");
    state->decode_job_id = next_decode_job_id;
    state->decode_open = next_decode_job_id >= 0 ? 1 : 0;

    return status;
}

int
chunk_is_png(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 8u) {
        return 0;
    }

    /*
     * PNG streams begin with an 8-byte signature.  Checking the fixed magic
     * sequence keeps the detection fast and avoids depending on libpng
     * helpers when only the signature is needed.
     */
    if (view.bytes[0] == (unsigned char)0x89 &&
        view.bytes[1] == 'P' &&
        view.bytes[2] == 'N' &&
        view.bytes[3] == 'G' &&
        view.bytes[4] == (unsigned char)0x0d &&
        view.bytes[5] == (unsigned char)0x0a &&
        view.bytes[6] == (unsigned char)0x1a &&
        view.bytes[7] == (unsigned char)0x0a) {
        return 1;
    }

    return 0;
}

int
chunk_is_jpeg(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 2u) {
        return 0;
    }

    /*
     * JPEG files start with SOI (Start of Image) marker 0xFF 0xD8.  The GD
     * loader uses this to decide whether libgd should attempt JPEG decoding.
     */
    if (view.bytes[0] == (unsigned char)0xff &&
        view.bytes[1] == (unsigned char)0xd8) {
        return 1;
    }

    return 0;
}

SIXEL_INTERNAL_API int
chunk_is_webp(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 12u) {
        return 0;
    }

    /*
     * WebP files use a RIFF container.  The stream starts with \"RIFF\",
     * followed by a 32-bit size field, and then the literal \"WEBP\" tag.
     */
    if (view.bytes[0] == 'R' &&
        view.bytes[1] == 'I' &&
        view.bytes[2] == 'F' &&
        view.bytes[3] == 'F' &&
        view.bytes[8] == 'W' &&
        view.bytes[9] == 'E' &&
        view.bytes[10] == 'B' &&
        view.bytes[11] == 'P') {
        return 1;
    }

    return 0;
}

int
chunk_is_bmp(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 2u) {
        return 0;
    }

    /* BMP headers begin with the literal characters 'B' 'M'. */
    if (view.bytes[0] == 'B' && view.bytes[1] == 'M') {
        return 1;
    }

    return 0;
}

static int
loader_chunk_read_wbmp_uint(unsigned char const *bytes,
                            size_t size,
                            size_t *offset,
                            unsigned int *value)
{
    size_t current;
    unsigned int parsed;
    unsigned char byte;
    int count;

    current = 0u;
    parsed = 0u;
    byte = 0u;
    count = 0;
    if (bytes == NULL || offset == NULL || value == NULL) {
        return 0;
    }

    current = *offset;
    while (count < 5) {
        if (current >= size) {
            return 0;
        }
        byte = bytes[current++];
        if (parsed > 0x0fffffffu) {
            return 0;
        }
        parsed = (parsed << 7u) | (unsigned int)(byte & 0x7fu);
        ++count;
        if ((byte & 0x80u) == 0u) {
            *offset = current;
            *value = parsed;
            return 1;
        }
    }

    return 0;
}

int
chunk_is_wbmp(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;
    size_t offset;
    unsigned int type_field;
    unsigned int fixed_header_field;
    unsigned int width;
    unsigned int height;

    view.bytes = NULL;
    view.size = 0u;
    offset = 0u;
    type_field = 0u;
    fixed_header_field = 0u;
    width = 0u;
    height = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 4u) {
        return 0;
    }

    /*
     * Level-0 WBMP starts with multi-byte integers:
     *   - TypeField (0),
     *   - FixHeaderField (0),
     *   - width,
     *   - height.
     */
    if (!loader_chunk_read_wbmp_uint(view.bytes,
                                     view.size,
                                     &offset,
                                     &type_field)) {
        return 0;
    }
    if (!loader_chunk_read_wbmp_uint(view.bytes,
                                     view.size,
                                     &offset,
                                     &fixed_header_field)) {
        return 0;
    }
    if (type_field != 0u || fixed_header_field != 0u) {
        return 0;
    }
    if (!loader_chunk_read_wbmp_uint(view.bytes, view.size, &offset, &width)) {
        return 0;
    }
    if (!loader_chunk_read_wbmp_uint(view.bytes, view.size, &offset, &height)) {
        return 0;
    }
    if (width == 0u || height == 0u) {
        return 0;
    }
    if (offset >= view.size) {
        return 0;
    }

    return 1;
}

static unsigned short
loader_chunk_read_u16le(unsigned char const *bytes)
{
    if (bytes == NULL) {
        return 0u;
    }

    return (unsigned short)((unsigned short)bytes[0] |
                            (unsigned short)bytes[1] << 8u);
}

int
chunk_is_tga(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;
    unsigned char color_map_type;
    unsigned char image_type;
    unsigned short width;
    unsigned short height;
    unsigned char bits_per_pixel;
    int image_type_supported;

    view.bytes = NULL;
    view.size = 0u;
    color_map_type = 0u;
    image_type = 0u;
    width = 0u;
    height = 0u;
    bits_per_pixel = 0u;
    image_type_supported = 0;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 18u) {
        return 0;
    }

    color_map_type = view.bytes[1];
    image_type = view.bytes[2];
    width = loader_chunk_read_u16le(view.bytes + 12u);
    height = loader_chunk_read_u16le(view.bytes + 14u);
    bits_per_pixel = view.bytes[16];
    if (color_map_type > 1u) {
        return 0;
    }

    image_type_supported = image_type == 1u ||
        image_type == 2u ||
        image_type == 3u ||
        image_type == 9u ||
        image_type == 10u ||
        image_type == 11u;
    if (!image_type_supported) {
        return 0;
    }
    if (width == 0u || height == 0u) {
        return 0;
    }
    if (bits_per_pixel != 8u &&
            bits_per_pixel != 15u &&
            bits_per_pixel != 16u &&
            bits_per_pixel != 24u &&
            bits_per_pixel != 32u) {
        return 0;
    }

    return 1;
}

int
chunk_is_tiff(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 4u) {
        return 0;
    }

    /*
     * TIFF headers begin with either "II*\0", "MM\0*", or the BigTIFF
     * variants "II+\0"/"MM\0+". Checking the first four bytes is enough to
     * decide whether the stream can be probed by libtiff.
     */
    if ((view.bytes[0] == 'I' && view.bytes[1] == 'I' &&
         view.bytes[2] == (unsigned char)0x2a &&
         view.bytes[3] == (unsigned char)0x00) ||
        (view.bytes[0] == 'M' && view.bytes[1] == 'M' &&
         view.bytes[2] == (unsigned char)0x00 &&
         view.bytes[3] == (unsigned char)0x2a) ||
        (view.bytes[0] == 'I' && view.bytes[1] == 'I' &&
         view.bytes[2] == (unsigned char)0x2b &&
         view.bytes[3] == (unsigned char)0x00) ||
        (view.bytes[0] == 'M' && view.bytes[1] == 'M' &&
         view.bytes[2] == (unsigned char)0x00 &&
         view.bytes[3] == (unsigned char)0x2b)) {
        return 1;
    }

    return 0;
}

int
chunk_is_gd2(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 4u) {
        return 0;
    }

    /* GD2 streams start with the literal signature "gd2". */
    if (view.bytes[0] == 'g' &&
        view.bytes[1] == 'd' &&
        view.bytes[2] == '2') {
        return 1;
    }

    return 0;
}

int
chunk_is_gd(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;
    unsigned short width;
    unsigned short height;
    unsigned short ncolors;

    view.bytes = NULL;
    view.size = 0u;
    width = 0u;
    height = 0u;
    ncolors = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 6u) {
        return 0;
    }
    if (chunk_is_gd2(chunk)) {
        return 0;
    }

    /*
     * Legacy GD files have no fixed magic. Use conservative header sanity
     * checks to avoid probing unrelated formats.
     */
    width = (unsigned short)((unsigned short)view.bytes[0] << 8u |
                             (unsigned short)view.bytes[1]);
    height = (unsigned short)((unsigned short)view.bytes[2] << 8u |
                              (unsigned short)view.bytes[3]);
    ncolors = (unsigned short)((unsigned short)view.bytes[4] << 8u |
                               (unsigned short)view.bytes[5]);
    if (width == 0u || height == 0u) {
        return 0;
    }
    if (ncolors == 0u || ncolors > 256u) {
        return 0;
    }

    return 1;
}

int
chunk_is_gif(sixel_chunk_t const *chunk)
{
    sixel_chunk_bytes_view_t view;

    view.bytes = NULL;
    view.size = 0u;
    if (sixel_chunk_get_bytes(chunk, &view) != SIXEL_OK ||
        view.bytes == NULL || view.size < 6u) {
        return 0;
    }
    if (view.bytes[0] == 'G' &&
        view.bytes[1] == 'I' &&
        view.bytes[2] == 'F' &&
        view.bytes[3] == '8' &&
        (view.bytes[4] == '7' || view.bytes[4] == '9') &&
        view.bytes[5] == 'a') {
        return 1;
    }
    return 0;
}

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
