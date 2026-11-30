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
 * Shared loader helpers accessed by backend-specific implementations.  The
 * declarations here keep cross-module dependencies small while allowing
 * backends to reuse detection and thumbnailing utilities.
 */

#ifndef LIBSIXEL_LOADER_COMMON_H
#define LIBSIXEL_LOADER_COMMON_H

#include <sixel.h>

#include "chunk.h"
#include "timeline-logger.h"

#define SIXEL_THUMBNAILER_DEFAULT_SIZE 512
#define SIXEL_LOADER_LIBWEBP_MAX_OUTPUT_FRAMES_DEFAULT 262144u
#define SIXEL_LOADER_COREGRAPHICS_CACHE_MAX_BYTES_DEFAULT \
    ((size_t)(64u * 1024u * 1024u))

typedef struct sixel_loader_timeline_callback_state {
    unsigned int magic;
    sixel_load_image_function fn_load;
    void *context;
    int header_job_id;
    int header_closed;
    int decode_job_id;
    int decode_open;
} sixel_loader_timeline_callback_state_t;

/*
 * Internal loader-component options used by the manager to pass resolved
 * -L suboption values without relying on process-global mutable state.
 */
#define SIXEL_LOADER_COMPONENT_OPTION_WIC_ICO_MINSIZE      (0x10001)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBPNG_ENABLE_CMS    (0x10002)
#define SIXEL_LOADER_COMPONENT_OPTION_BUILTIN_ENABLE_CMS   (0x10003)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBJPEG_ENABLE_CMS   (0x10004)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBTIFF_ENABLE_CMS   (0x10005)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBWEBP_ENABLE_CMS   (0x10006)
#define SIXEL_LOADER_COMPONENT_OPTION_CMS_ENGINE           (0x10007)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBJPEG_ENABLE_ORIENTATION (0x10008)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBPNG_ENABLE_ORIENTATION  (0x10009)
#define SIXEL_LOADER_COMPONENT_OPTION_LIBWEBP_ENABLE_ORIENTATION (0x1000a)
#define SIXEL_LOADER_COMPONENT_OPTION_COREGRAPHICS_ENABLE_ORIENTATION \
    (0x1000b)
#define SIXEL_LOADER_COMPONENT_OPTION_BUILTIN_BMP_INFO40_MODE \
    (0x1000c)
#define SIXEL_LOADER_COMPONENT_OPTION_BGCOLOR_SOURCE \
    (0x1000d)
#define SIXEL_LOADER_COMPONENT_OPTION_BUILTIN_ENABLE_ORIENTATION \
    (0x1000e)
#define SIXEL_LOADER_COMPONENT_OPTION_PREFER_FLOAT32 \
    (0x1000f)
#define SIXEL_LOADER_COMPONENT_OPTION_PNG_CHRM_ARITHMETIC \
    (0x10010)

#define SIXEL_LOADER_BUILTIN_BMP_INFO40_MODE_AUTO    0
#define SIXEL_LOADER_BUILTIN_BMP_INFO40_MODE_WINDOWS 1
#define SIXEL_LOADER_BUILTIN_BMP_INFO40_MODE_OS2     2

#define SIXEL_LOADER_ALPHA_POLICY_COMPOSITE SIXEL_ALPHA_POLICY_COMPOSITE
#define SIXEL_LOADER_ALPHA_POLICY_CLEAR     SIXEL_ALPHA_POLICY_CLEAR
#define SIXEL_LOADER_ALPHA_POLICY_KEEP      SIXEL_ALPHA_POLICY_KEEP
#define SIXEL_LOADER_ALPHA_POLICY_PRESERVES_ZERO(policy) \
    ((policy) == SIXEL_LOADER_ALPHA_POLICY_CLEAR || \
     (policy) == SIXEL_LOADER_ALPHA_POLICY_KEEP)

#define SIXEL_LOADER_BACKGROUND_POLICY_FILE_FIRST \
    SIXEL_BACKGROUND_POLICY_FILE_FIRST
#define SIXEL_LOADER_BACKGROUND_POLICY_EXPLICIT_FIRST \
    SIXEL_BACKGROUND_POLICY_EXPLICIT_FIRST

/*
 * Install the immutable options for one synchronous loader invocation.
 * Returning the previous pointer keeps nested loads balanced without copying
 * the option structure or exposing process-global mutable configuration.
 */
#if defined(HAVE_METAL)
SIXEL_INTERNAL_API int sixel_loader_scope_metal_pixels(int prefer);
SIXEL_INTERNAL_API int sixel_loader_prefers_metal_pixels(void);
#endif

SIXEL_INTERNAL_API sixel_loader_suboptions_t const *
sixel_loader_activate_suboptions(
    sixel_loader_suboptions_t const *suboptions);
SIXEL_INTERNAL_API void sixel_loader_restore_suboptions(
    sixel_loader_suboptions_t const *suboptions);
sixel_loader_suboptions_t const *sixel_loader_active_suboptions(void);

SIXEL_INTERNAL_API int loader_cms_black_point_compensation(void);

SIXEL_INTERNAL_API double const *
loader_cms_output_black(void);

SIXEL_INTERNAL_API double const *
loader_cms_set_output_black(double const *black);

/* HDR source selection is separate from ICC profile evaluation. */
SIXEL_INTERNAL_API char const *
loader_hdr_source(char const *base, char const *metadata);
SIXEL_INTERNAL_API int loader_hdr_is_source(char const *name);
SIXEL_INTERNAL_API int loader_hdr_decode(char const *base, float *pixels, size_t count,
                      char const *name);
/* Apply display rendering only after alpha/canvas composition. */
SIXEL_INTERNAL_API int loader_hdr_finish(float *pixels, size_t count);

/* Resolve one loader boolean from active request state or its registry row. */
int loader_resolve_boolean_suboption(
    char const *base_name,
    char const *binding_identifier,
    int fallback);

/* Resolve one loader int or choice from request state or its registry row. */
int loader_resolve_int_suboption(
    char const *base_name,
    char const *binding_identifier,
    int fallback);

/* Resolve one loader double from active request state or its registry row. */
double loader_resolve_double_suboption(
    char const *base_name,
    char const *binding_identifier,
    double fallback);

/* Resolve one loader unsigned value from request state or its registry row. */
SIXEL_INTERNAL_API
unsigned int loader_resolve_uint_suboption(
    char const *base_name,
    char const *binding_identifier,
    unsigned int fallback);

/* Resolve a loader ordered choice list from request state or its registry. */
unsigned int loader_resolve_choice_list_suboption(
    char const *base_name,
    char const *binding_identifier,
    unsigned int fallback);

/* Resolve a loader size and report an invalid registered environment. */
SIXELSTATUS loader_resolve_size_suboption(
    char const *base_name,
    char const *binding_identifier,
    size_t fallback,
    size_t *value,
    int *environment_out_of_range);

/* Return the shared builtin/libpng PNG transparency compatibility mode. */
SIXEL_INTERNAL_API int
loader_png_trns_keycolor_mode(void);

int loader_thumbnailer_get_size_hint(void);
int loader_wic_get_ico_minsize(void);
void sixel_helper_set_wic_ico_minsize(int size);
int loader_libpng_get_enable_cms(void);
void sixel_helper_set_libpng_enable_cms(int enable);
int loader_builtin_get_enable_cms(void);
void sixel_helper_set_builtin_enable_cms(int enable);
/*
 * Keep these exported: test runners and backend-specific unity tests call
 * them through the shared libsixel library on Windows.
 */
SIXEL_INTERNAL_API void
sixel_helper_set_loader_background_colorspace(int colorspace);
SIXEL_INTERNAL_API void
sixel_helper_set_loader_transparent_policy(int policy);
SIXEL_INTERNAL_API int
loader_background_colorspace(void);
int loader_cms_prefer_8bit(void);
SIXEL_INTERNAL_API unsigned int loader_cms_rendering_intent_order(void);
SIXEL_INTERNAL_API int
loader_cms_target_colorspace(void);
SIXEL_INTERNAL_API int
loader_transparent_policy(void);
/*
 * Keep this exported: the test runner references this helper via the shared
 * libsixel DLL on Windows builds.
 */
SIXEL_INTERNAL_API int loader_background_policy(void);
/* Keep this exported: test runners call it via the shared libsixel DLL. */
SIXEL_INTERNAL_API int loader_cms_target_pixelformat(void);
SIXEL_INTERNAL_API void sixel_helper_set_loader_cms_engine(int engine);
SIXEL_INTERNAL_API void
loader_trace_try(char const *name);
SIXEL_INTERNAL_API void
loader_trace_result(char const *name, SIXELSTATUS status);
SIXEL_INTERNAL_API int loader_trace_is_enabled(void);
SIXEL_INTERNAL_API void
loader_trace_message(char const *format, ...);
SIXEL_INTERNAL_API int
sixel_trace_topic_is_enabled(char const *topic);
/*
 * Keep backend helpers exported for Windows test_runner builds. Some tests
 * unity-include a backend source file while still linking the shared libsixel
 * import library, so the backend must resolve shared loader-common helpers
 * through the DLL instead of pulling another copy of loader-common.c.
 */
SIXEL_INTERNAL_API void
sixel_trace_topic_message(char const *topic,
                          char const *format, ...);

SIXEL_INTERNAL_API void
loader_timeline_scope_begin(sixel_timeline_logger_t *logger,
                                 char const *worker,
                                 int *job_seq);
SIXEL_INTERNAL_API void
loader_timeline_scope_end(void);
SIXEL_INTERNAL_API int loader_timeline_phase_start(char const *role);
void loader_timeline_phase_finish(char const *role,
                                  int job_id,
                                  SIXELSTATUS status);
SIXEL_INTERNAL_API void loader_timeline_optional_mark(char const *role);
SIXEL_INTERNAL_API void
loader_timeline_optional_skip_if_unmarked(char const *role);
SIXEL_INTERNAL_API void
loader_timeline_callback_state_init(
    sixel_loader_timeline_callback_state_t *state,
    sixel_load_image_function fn_load,
    void *context,
    int header_job_id,
    int decode_job_id);
SIXEL_INTERNAL_API void
loader_timeline_callback_close_header(
    sixel_loader_timeline_callback_state_t *state,
    SIXELSTATUS status);
SIXEL_INTERNAL_API void
loader_timeline_callback_close_decode(
    sixel_loader_timeline_callback_state_t *state,
    SIXELSTATUS status);
void *loader_timeline_unwrap_callback_context(void *context);
SIXEL_INTERNAL_API SIXELSTATUS
loader_timeline_emit_frame_callback(sixel_frame_t *frame,
                                    void *data);

SIXEL_INTERNAL_API int
chunk_is_png(sixel_chunk_t const *chunk);
SIXEL_INTERNAL_API int chunk_is_jpeg(sixel_chunk_t const *chunk);
SIXEL_INTERNAL_API int chunk_is_webp(sixel_chunk_t const *chunk);
int chunk_is_bmp(sixel_chunk_t const *chunk);
int chunk_is_gif(sixel_chunk_t const *chunk);
SIXEL_INTERNAL_API int chunk_is_tiff(sixel_chunk_t const *chunk);
int chunk_is_wbmp(sixel_chunk_t const *chunk);
int chunk_is_tga(sixel_chunk_t const *chunk);
int chunk_is_gd(sixel_chunk_t const *chunk);
int chunk_is_gd2(sixel_chunk_t const *chunk);

SIXEL_INTERNAL_API int
loader_exif_parse_orientation(unsigned char const *data,
                              size_t size,
                              int *orientation);
SIXEL_INTERNAL_API SIXELSTATUS
loader_frame_apply_orientation(sixel_frame_t *frame,
                               int orientation);

#endif /* LIBSIXEL_LOADER_COMMON_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
