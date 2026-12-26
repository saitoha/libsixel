/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2025 libsixel developers. See `AUTHORS`.
 * Copyright (c) 2014-2016 Hayaki Saito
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

#ifndef LIBSIXEL_DITHER_H
#define LIBSIXEL_DITHER_H

#include <sixel.h>
#include <stdint.h>
#include "delta-residual.h"

#include "sixel_atomic.h"
#include "palette.h"
#include "dither-clamp.h"
#include "timeline-logger.h"

typedef void (*sixel_dither_pipeline_row_fn)(void *priv, int row_index);

struct sixel_dither_policy_interface;

/*
 * Frame metadata supplied by the encoder. The timeline logger attaches it to
 * the events recorded while a frame is dithered.
 */
typedef struct sixel_dither_frame_context {
    int frame_no;
    int loop_no;
    int multiframe;
    int valid;
} sixel_dither_frame_context_t;

/*
 * Internal encoder entry point that carries one palette-build attempt across
 * the dither and palette component boundary without global mutable pointers.
 */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_initialize_with_palette_attempt(
    sixel_dither_t *dither,
    unsigned char *data,
    int width,
    int height,
    int pixelformat,
    int method_for_largest,
    int method_for_rep,
    int quality_mode,
    sixel_palette_build_attempt_t *attempt);

/* Internal FS perturbation parameters, prepared once per policy request. */
typedef struct sixel_dither_perturb {
    int enabled;
    uint32_t seed;
    int amp[2];
    float float_amp[2];
} sixel_dither_perturb_t;

SIXEL_INTERNAL_API void
sixel_dither_perturb_init(sixel_dither_perturb_t *context,
                          float amount, int seed);
SIXEL_INTERNAL_API uint32_t
sixel_dither_perturb_hash(int x, int absolute_y, uint32_t seed, int pair);
SIXEL_INTERNAL_API void
sixel_dither_perturb_weights(sixel_dither_perturb_t const *context,
                             int x, int absolute_y, int num[4]);
SIXEL_INTERNAL_API void
sixel_dither_perturb_float_init(sixel_dither_perturb_t *context,
                                float amount, int seed);
SIXEL_INTERNAL_API void
sixel_dither_perturb_float(sixel_dither_perturb_t const *context,
                           int x, int absolute_y, float weights[4]);

/* Prepare the fixed RGB888 component route without emitting output. FALSE
 * keeps unsupported precision/cache configurations on their legacy adapter.
 * A GPU candidate can defer CPU lookup preparation until plan rejection. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_get_lookup_configuration(sixel_dither_t const *dither,
    int pixelformat, sixel_lookup_policy_configuration_t *configuration);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_prepare_indexed_components(sixel_dither_t *dither,
    int parallel, int prepare_lookup, int include_mask);

/* Discard a construction-time float palette once the requested application
 * precision is byte-only, so every application route observes one palette.
 * Call it after the entries reach their final working coordinates. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_freeze_application_precision(sixel_dither_t *dither);

SIXEL_INTERNAL_API SIXELSTATUS sixel_dither_lookup_preparers(
    sixel_dither_t *, sixel_palette_apply_prepare_request_t *);

/* All three objects outlive the synchronous encode and its band workers. */
struct sixel_icc_workspace {
    sixel_color_def_t const *profile;
    sixel_color_def_t const *linear;
    sixel_palette_t *wire_palette;
    int reuse_fhedt;
    int readonly_source;
};

/* Read canonical linear pixels into an ICC work row, or copy a native row. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_readonly_load(float *output, float const *input, size_t count,
    struct sixel_icc_workspace const *workspace);

/* dither context object */
struct sixel_dither {
    int clamp_policy;
    double clamp_threshold;
    sixel_atomic_u32_t ref;         /* reference counter */
    sixel_palette_t *palette;       /* palette definition */
    int reqcolors;                  /* requested colors */
    int force_palette;              /* keep palette size when non-zero */
    int ncolors;                    /* active colors */
    int origcolors;                 /* original colors */
    /* Generated rate=1 palettes retain their grid at the output boundary. */
    int palette_snap_exact;
    /* The encoder retains this frame for the duration of the apply call. */
    sixel_frame_t *pipeline_metal_frame;
    int pipeline_readonly_pixels;
    int resident_indexed; /* The pixel source already contains final indexes. */
    unsigned int resident_gpu_colors; /* Exclusive bound from a fixed kernel. */
    int optimized;                  /* pixel is 15bpp compressible */
    int bodyonly;                   /* do not output palette section if true */
    int method_for_largest;         /* method for finding the largest dimension
                                       for splitting */
    int method_for_rep;             /* method for choosing a color from the box */
    int method_for_diffuse;         /* method for diffusing */
    int method_for_scan;            /* scan order for diffusing */
    /* Paired FS coefficient perturbation; zero preserves classic weights. */
    double diffusion_deadzone;
    int diffusion_deadzone_override;
    float diffusion_perturb;
    int diffusion_perturb_override;
    int diffusion_perturb_seed;
    int diffusion_perturb_seed_override;
    int dither_parallel_band_overwrap_override; /* explicit overlap flag */
    unsigned int dither_parallel_band_overwrap; /* requested overlap */
    int dither_parallel_band_width_override; /* explicit height flag */
    unsigned int dither_parallel_band_width; /* requested band height */
    int a_dither_strength_override; /* CLI A-dither strength flag */
    float a_dither_strength;       /* parsed A-dither strength */
    int x_dither_strength_override; /* CLI X-dither strength flag */
    float x_dither_strength;       /* parsed X-dither strength */
    int bluenoise_strength_override; /* CLI bluenoise strength flag */
    float bluenoise_strength;       /* parsed bluenoise strength */
    int bluenoise_phase_override;   /* CLI bluenoise phase flag */
    int bluenoise_phase_x;          /* parsed bluenoise phase x offset */
    int bluenoise_phase_y;          /* parsed bluenoise phase y offset */
    int bluenoise_seed_override;    /* CLI bluenoise seed flag */
    int bluenoise_seed;             /* parsed bluenoise seed */
    int bluenoise_channel_override; /* CLI bluenoise channel flag */
    int bluenoise_channel_rgb;      /* non-zero for rgb channel mode */
    int bluenoise_size_override;    /* CLI bluenoise size flag */
    int bluenoise_size;             /* parsed bluenoise tile size */
    int lso2_gain; /* Frozen LSO2 coefficient curve. */
    /* The encoder admitted this frame's diffusion to its GPU component.
     * method_for_diffuse still names the method; the component that runs
     * it is the GPU one of that method, never a shared solver. */
    int diffuse_on_gpu;
    int gpu_dither_method; /* Method of the prepared gpu_dither. */
    int bluenoise_gradient_factor_override; /* CLI gradient gamma override */
    float bluenoise_gradient_factor; /* parsed gradient gamma */
    int quality_mode;               /* quality of histogram */
    int requested_quality_mode;     /* original quality mode request */
    int keycolor;                   /* background color */
    /*
     * Non-zero when keycolor names an entry appended solely to carry
     * transparency rather than a color the image uses.  Such an entry must
     * never win a nearest-color lookup: a pixel that resolved to it would be
     * emitted as the transparent index, and a P2=1 terminal would leave
     * whatever it happened to be showing there.
     */
    int keycolor_reserved;
    int indexed_palette_colors;     /* preserve frame register definitions */
    unsigned char transparent_bgcolor[3]; /* keycolor compositing backdrop */
    int transparent_bgcolor_valid;  /* non-zero when backdrop is configured */
    int pixelformat;                /* pixelformat for internal processing */
    int prefer_float32;             /* opt-in flag for float32 internals */
    /* --precision-policy=8bit: round float work samples and the palette to
     * gamma bytes just before palette application, then stay on bytes. */
    int apply_8bit;
    sixel_allocator_t *allocator;   /* allocator */
    int lut_policy;                 /* histogram LUT policy */
    int lut_policy_override;        /* explicit lookup policy flag */
    int lut_policy_shared_instance_override; /* CLI shared override flag */
    int lut_policy_shared_instance; /* parsed shared instance setting */
    int lut_policy_packing_override; /* CLI dense packing override flag */
    int lut_policy_packing;         /* parsed dense packing setting */
    int lut_policy_fhedt_resolution_override;
    int lut_policy_fhedt_resolution;
    int lut_policy_fhedt_refine_override;
    int lut_policy_fhedt_refine;
    int lut_policy_fhedt_weights_override;
    double lut_policy_fhedt_weights[3];
    int lut_policy_fhedt_shared_override;
    int lut_policy_fhedt_shared;
    int lut_policy_fhedt_use_dist2_override;
    int lut_policy_fhedt_use_dist2;
    int lut_policy_fhedt_use_cache_override;
    int lut_policy_fhedt_use_cache;
    int lut_policy_fhedt_tile_xy_override;
    unsigned int lut_policy_fhedt_tile_xy;
    int lut_policy_fhedt_tile_depth_override;
    unsigned int lut_policy_fhedt_tile_depth;
    int lut_policy_fhedt_first_touch_override;
    int lut_policy_fhedt_first_touch;
    int gpu_policy;                 /* upper-level GPU accelerator policy */
    struct sixel_gpu_palette_test_hooks *gpu_test_hooks;
    size_t gpu_palette_threshold;   /* AUTO policy pixel threshold */
    sixel_gpu_lookup_preparer_interface_t *gpu_lookup;
    sixel_lookup_policy_configuration_t gpu_lookup_configuration;
    struct sixel_icc_workspace const *icc_workspace;
    /* Owned -Y evaluator; NULL keeps the source as the diffusion target. */
    struct sixel_target_color *target_color;
    sixel_lookup_policy_interface_t *lookup_policy; /* prepared lookup cache */
    sixel_gpu_dither_preparer_interface_t *gpu_dither;
    struct sixel_dither_policy_interface *dither_policy; /* apply strategy */
    char const *dither_policy_class_name; /* selected class id cache */
    int quantize_model;             /* palette solver selector */
    int final_merge_mode;           /* final merge policy */
    sixel_dither_pipeline_row_fn pipeline_row_callback; /* producer hook */
    void *pipeline_row_priv;        /* callback private data */
    sixel_index_t *pipeline_index_buffer; /* externally supplied index buf */
    size_t pipeline_index_size;     /* size of external index buffer */
    int pipeline_index_owned;       /* buffer ownership flag */
    int pipeline_parallel_active;   /* enable overlapped dither bands */
    int pipeline_band_height;       /* band thickness for dither */
    int pipeline_band_overlap;      /* overlap rows for burn-in */
    int pipeline_last_mode;         /* resolved dither/encode phase mode */
    int pipeline_last_band_height;  /* last band height used by encoder */
    int pipeline_last_band_overlap; /* last overlap used by encoder */
    int pipeline_last_dither_threads; /* last dither worker count */
    int pipeline_last_encode_threads; /* last encode worker count */
    int pipeline_dither_threads;    /* thread budget for dither */
    int pipeline_pin_threads;       /* pin palette/encode workers */
    int pipeline_image_width;       /* total image columns for masks */
    int pipeline_image_height;      /* total image rows for logging */
    unsigned char const *pipeline_transparent_mask; /* alpha==0 pixels */
    size_t pipeline_transparent_mask_size; /* transparent mask length */
    int pipeline_transparent_keycolor; /* keycolor applied to mask hits */
    /* Frame-absolute target-minus-source triplets for one apply call. */
    float const *pipeline_target_offset;
    size_t pipeline_target_offset_size; /* offset float count */
    int pipeline_last_target_offset; /* last apply diffused to a target */
    unsigned char const *pipeline_accumulation_pixels; /* retained RGB888 */
    size_t pipeline_accumulation_pixels_size; /* retained RGB byte length */
    unsigned char const *pipeline_accumulation_valid_mask; /* valid pixels */
    size_t pipeline_accumulation_valid_mask_size; /* valid mask length */
    int pipeline_accumulation_width; /* retained plane width */
    int pipeline_accumulation_height; /* retained plane height */
    int pipeline_accumulation_origin_x; /* frame origin inside the plane */
    int pipeline_accumulation_origin_y; /* frame origin inside the plane */
    int pipeline_accumulation_frame_width; /* encoded frame width */
    int pipeline_accumulation_frame_height; /* encoded frame height */
    int pipeline_accumulation_keycolor; /* keycolor for previous hits */
    int pipeline_6delta_enabled; /* non-zero enables early keep */
    /* Encode-call hint: chosen byte RGB competes after wire rounding. */
    int pipeline_6delta_rgb101;
    /* Native comparison uses the prepared HLS roundtrip instead of RGB101.
     * Bound by the output owner; immutable for the worker lifetime. */
    int pipeline_6delta_hls;
    /* Output-owned byte HLS table; borrowed only during one encode call. */
    unsigned char const *pipeline_6delta_hls_bytes;
    unsigned int pipeline_6delta_hls_count;
    unsigned int pipeline_6delta_threshold; /* early-keep threshold */
    int pipeline_6delta_metric;
    int pipeline_6delta_compare; /* target or positional lookup query */
    /* Squared RGB distance charged per estimated SIXEL byte; 0 disables. */
    unsigned int pipeline_6delta_byte_weight;
    sixel_delta_mask_t pipeline_residual_mask;
    int pipeline_6delta_error_mode; /* kept-pixel error handling */
    /* Nonzero omits the pixel. Bit 1 additionally records a nonexact
     * threshold keep. Distinct pixel writes need no shared worker counter. */
    unsigned char *pipeline_accumulation_result_mask;
    size_t pipeline_accumulation_result_mask_size; /* result mask length */
    size_t pipeline_accumulation_result_mask_capacity; /* mask bytes */
    unsigned char *pipeline_accumulation_result_rgb; /* encoded RGB plane */
    size_t pipeline_accumulation_result_rgb_size; /* encoded RGB byte length */
    size_t pipeline_accumulation_result_rgb_capacity; /* RGB bytes */
    size_t pipeline_accumulation_index_count; /* deferred RGB expansion */
    unsigned char pipeline_accumulation_wire[SIXEL_PALETTE_MAX * 3];
    int pipeline_accumulation_metal; /* defer expansion to retained plane */
    int pipeline_accumulation_result_enabled; /* retain RGB for 6delta */
    unsigned char *bluenoise_gradient_map; /* owned gradient-strength map */
    size_t bluenoise_gradient_map_size; /* gradient map byte length */
    int bluenoise_gradient_width; /* gradient map width */
    int bluenoise_gradient_height; /* gradient map height */
    sixel_timeline_logger_t *pipeline_logger; /* parallel timeline logger */
    sixel_dither_frame_context_t frame_context; /* encoder frame metadata */
    unsigned long apply_count;     /* palette applications started */
    unsigned long apply_success_count; /* palette applications completed */
    int last_apply_status;         /* status of the latest application */
    int last_apply_depth;          /* pipeline bytes per pixel it used */
    /* Keep extended working values and separate RGB101/HLS output views.
     * This algorithm contract is independent of the output primaries. */
    int use_rgb101_palette;
    /* Standalone typed float initialization owns a native palette.
     * Zero is legacy, -1 requires reinitialization after a failed build,
     * and a positive count identifies the immutable compatibility shadow.
     * Comparing this bounded snapshot detects writes through get_palette()
     * without penalizing read-only access or allocating per image pixel. */
    int standalone_palette_colors;
    unsigned char standalone_palette_bytes[SIXEL_PALETTE_MAX * 3];
    /* Palette coordinates belong to initialization, not a later query
     * layout. Keep this tag even when byte assignment narrows precision. */
    int standalone_palette_pixelformat;
    /* High-color skips palette preparation. Its per-encoder destination
     * definition is refreshed on every frame, including cached contexts.
     * The core prepares one local transform before any band workers start. */
    int highcolor_output_definition;
    /* Owned endpoint; frame coordinates retain their independent tag. */
    struct sixel_color_def *highcolor_icc;
};

#ifdef __cplusplus
extern "C" {
#endif

/* Reconcile mutable byte access before workers borrow a native palette. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_prepare_standalone_palette(sixel_dither_t *dither);

/* apply palette */
SIXEL_INTERNAL_API sixel_index_t *
sixel_dither_apply_palette(struct sixel_dither /* in */ *dither,
                           unsigned char       /* in */ *pixels,
                           int                 /* in */ width,
                           int                 /* in */ height);

/*
 * Attach frame metadata from the encoder to the dither object so timeline
 * events recorded during palette application carry the frame position.
 */
SIXEL_INTERNAL_API void
sixel_dither_set_frame_context(sixel_dither_t *dither,
                               int frame_no,
                               int loop_no,
                               int multiframe);

SIXEL_INTERNAL_API void
sixel_dither_clear_frame_context(sixel_dither_t *dither);

/*
 * Set the effective lookup policy together with its request origin.  The
 * origin distinguishes an encoder default from a policy explicitly selected
 * by the caller, which matters for fixed palettes that normally bypass LUTs.
 */
SIXEL_INTERNAL_API void
sixel_dither_set_lut_policy_with_override(sixel_dither_t *dither,
                                           int lut_policy,
                                           int lut_policy_override);

/*
 * Set or clear a caller-provided transparent mask hint used by the
 * dithering pipeline. The mask pointer is borrowed and must stay valid
 * for the duration of sixel_dither_apply_palette().
 */
SIXEL_INTERNAL_API void
sixel_dither_set_pipeline_transparent_mask_hint(
    sixel_dither_t *dither,
    unsigned char const *transparent_mask,
    size_t transparent_mask_size,
    int keycolor);

void
sixel_dither_clear_pipeline_transparent_mask_hint(
    sixel_dither_t *dither);

/*
 * WIDTH/HEIGHT describe the retained plane, which may be larger than the
 * frame being encoded.  ORIGIN_X/ORIGIN_Y place the frame inside that plane so
 * a moving damage rectangle still compares against the pixels the terminal
 * shows at the same screen position.  FRAME_WIDTH/FRAME_HEIGHT are the encoded
 * frame extents used to map frame coordinates onto the plane.
 */
SIXEL_INTERNAL_API void
sixel_dither_set_pipeline_accumulation_buffer_hint(
    sixel_dither_t *dither,
    unsigned char const *pixels,
    size_t pixels_size,
    unsigned char const *valid_mask,
    size_t valid_mask_size,
    int width,
    int height,
    int origin_x,
    int origin_y,
    int frame_width,
    int frame_height,
    int keycolor,
    int sixdelta_enabled,
    unsigned int threshold,
    int error_mode);

/*
 * Per-row view of the retained plane for the keep tests below.  Everything
 * that depends only on the dither state and Y is validated once per row;
 * PIXELS stays NULL when no pixel of the row can be kept.  The row forms
 * give the same results as the X/Y forms, which are built on them.
 */
typedef struct sixel_dither_6delta_row {
    unsigned char const *pixels;   /* plane color at frame x = 0 */
    unsigned char const *valid;    /* valid mask at frame x = 0, or NULL */
    int x_limit;                   /* frame x must stay below this */
    int y;
    int threshold_uniform;         /* residual mask cannot vary along x */
    unsigned int threshold;
} sixel_dither_6delta_row_t;

SIXEL_INTERNAL_API void
sixel_dither_6delta_row_prepare(sixel_dither_t const *dither, int y,
                                sixel_dither_6delta_row_t *row);

SIXEL_INTERNAL_API int
sixel_dither_6delta_row_try_keep_rgb888(
    sixel_dither_t *dither,
    sixel_dither_6delta_row_t const *row,
    size_t index,
    int x,
    unsigned char const *rgb,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out);

SIXEL_INTERNAL_API int
sixel_dither_6delta_row_try_keep_after_lookup(
    sixel_dither_t *dither,
    sixel_dither_6delta_row_t const *row,
    size_t index,
    int x,
    unsigned char const *rgb,
    unsigned char const *chosen_rgb,
    int chosen_index,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out);

/*
 * INDEX addresses the frame-local result mask, while X/Y are frame-local
 * coordinates translated onto the retained plane by the stored origin.
 */
SIXEL_INTERNAL_API int
sixel_dither_pipeline_6delta_try_keep_rgb888(
    sixel_dither_t *dither,
    size_t index,
    int x,
    int y,
    unsigned char const *rgb,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out);

/*
 * Post-lookup keep.  CHOSEN_RGB is the palette color the nearest-color lookup
 * settled on for this pixel. The output owner can bind RGB101 comparison
 * or an indexed HLS reconstruction for byte gamma palettes. CHOSEN_INDEX
 * identifies that derived entry; the query and palette remain unchanged.
 * The retained plane's color at the same position
 * competes against it in the same metric, and wins ties, because emitting
 * nothing is free.  This is what makes keeping principled rather than a
 * threshold guess -- and it is safe to let the plane compete, unlike a
 * transparency key carrying one fixed color for the whole image.
 */
SIXEL_INTERNAL_API int
sixel_dither_pipeline_6delta_try_keep_after_lookup(
    sixel_dither_t *dither,
    size_t index,
    int x,
    int y,
    unsigned char const *rgb,
    unsigned char const *chosen_rgb,
    int chosen_index,
    int record_result,
    unsigned char const **accumulation_rgb_out,
    int *keycolor_out);

SIXEL_INTERNAL_API int
sixel_dither_6delta_to_output(sixel_dither_t const *dither, int pixelformat,
                              double const *working, double *output);

SIXEL_INTERNAL_API int
sixel_dither_6delta_from_output(sixel_dither_t const *dither, int pixelformat,
                                double const *output, double *working);

SIXEL_INTERNAL_API unsigned char const *
sixel_dither_6delta_wire(sixel_dither_t const *dither, unsigned int *count);

SIXEL_INTERNAL_API int
sixel_dither_6delta_keep_float(
    sixel_dither_t *dither, size_t index, int x, int y, int pixelformat,
    float const *rgb, float const *chosen, int chosen_index, int record,
    float *retained);

SIXEL_INTERNAL_API int
sixel_dither_pipeline_6delta_error_mode(sixel_dither_t const *dither);

SIXEL_INTERNAL_API void
sixel_dither_clear_pipeline_accumulation_buffer_hint(
    sixel_dither_t *dither);

/* Prepare a combined source/delta omission mask before parallel writers
 * borrow it. A later same-size PaletteApply reuses the owned allocation. */
SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_prepare_delta_mask(sixel_dither_t *dither,
                                unsigned char const *transparent_mask,
                                size_t transparent_mask_size,
                                size_t total_pixels);

SIXEL_INTERNAL_API void
sixel_dither_clear_pipeline_accumulation_result_mask(
    sixel_dither_t *dither);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_set_pipeline_accumulation_result_mask(
    sixel_dither_t *dither,
    unsigned char *mask,
    size_t mask_size);

SIXEL_INTERNAL_API unsigned char const *
sixel_dither_get_pipeline_accumulation_result_mask(
    sixel_dither_t const *dither,
    size_t *mask_size);

SIXEL_INTERNAL_API void
sixel_dither_clear_pipeline_accumulation_result_rgb(
    sixel_dither_t *dither);

SIXEL_INTERNAL_API void
sixel_dither_expand_pipeline_accumulation_indexes(sixel_dither_t *dither);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_set_pipeline_accumulation_result_rgb(
    sixel_dither_t *dither,
    sixel_index_t const *indexes,
    size_t index_count,
    unsigned char const *palette,
    size_t palette_count);

SIXEL_INTERNAL_API unsigned char const *
sixel_dither_get_pipeline_accumulation_result_rgb(
    sixel_dither_t const *dither,
    size_t *rgb_size);

SIXEL_INTERNAL_API void
sixel_dither_set_pipeline_accumulation_result_enabled(
    sixel_dither_t *dither,
    int enabled);

SIXEL_INTERNAL_API void
sixel_dither_clear_bluenoise_gradient_map_hint(
    sixel_dither_t *dither);

SIXEL_INTERNAL_API SIXELSTATUS
sixel_dither_set_bluenoise_gradient_map_hint(
    sixel_dither_t *dither,
    unsigned char *gradient_map,
    size_t gradient_map_size,
    int width,
    int height);

/*
 * Configure the alpha preblend backdrop used when transparent keycolor
 * handling keeps alpha-bearing pixels in the palette stage.
 */
void
sixel_dither_set_transparent_bgcolor_hint(
    sixel_dither_t *dither,
    unsigned char const *bgcolor);

void
sixel_dither_clear_transparent_bgcolor_hint(
    sixel_dither_t *dither);


/* Terminal monochrome uses coverage and the terminal foreground register. */
static inline int
sixel_dither_is_terminal_mono(sixel_dither_t const *dither)
{
    return dither->ncolors == 2 && dither->keycolor >= 0 &&
        !(dither->keycolor_reserved || dither->indexed_palette_colors);
}

/*
 * Number of palette entries the nearest-color lookup may choose from.  A
 * reserved transparency key sits at the end of the palette and is excluded:
 * it is not a color the image contains, and letting it win would silently
 * turn those pixels transparent.  The key entry stays in the palette so the
 * encoder can still emit it.
 */
static inline int
sixel_dither_lookup_ncolors(sixel_dither_t const *dither)
{
    if (dither == NULL) {
        return 0;
    }
    if (dither->keycolor_reserved != 0
            && dither->keycolor == dither->ncolors - 1
            && dither->ncolors > 1) {
        return dither->ncolors - 1;
    }

    return dither->ncolors;
}


/* Offset from the working source to its -Y target at one pixel, or NULL
 * when diffusion targets the source itself. Bands span full rows, so the
 * frame-absolute index matches the transparent mask convention. */
static inline float const *
sixel_dither_target_offset_at(sixel_dither_t const *dither, int x,
                              int absolute_y, int width)
{
    size_t index;

    if (dither == NULL || dither->pipeline_target_offset == NULL ||
            x < 0 || absolute_y < 0 || width <= 0) {
        return NULL;
    }
    index = ((size_t)absolute_y * (size_t)width + (size_t)x) * 3u;
    if (index > dither->pipeline_target_offset_size ||
            dither->pipeline_target_offset_size - index < 3u) {
        return NULL;
    }
    return dither->pipeline_target_offset + index;
}

/* Take ownership of TARGET, replacing any previous evaluator. */
SIXEL_INTERNAL_API void
sixel_dither_set_target_color(sixel_dither_t *dither,
                              struct sixel_target_color *target);

#ifdef __cplusplus
}
#endif

#endif /* LIBSIXEL_DITHER_H */

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
