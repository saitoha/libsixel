/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) 2026 libsixel developers. See `AUTHORS`.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#if HAVE_MATH_H
# include <math.h>
#endif  /* HAVE_MATH_H */

#include "compat_stub.h"
#include "dither-policy-none-cpu-8bit.h"
#include "dither.h"
#include "dither-policy-private.h"
#include "dither-common-pipeline.h"
#include "pixelformat.h"
#include "lookup-policy.h"
#include "timeline-logger.h"
#include "sixel_atomic.h"

static void
none_sixel_dither_scanline_params_fixed_8bit(int serpentine,
                             int index,
                             int limit,
                             int *start,
                             int *end,
                             int *step,
                             int *direction)
{
    if (serpentine && (index & 1)) {
        *start = limit - 1;
        *end = -1;
        *step = -1;
        *direction = -1;
    } else {
        *start = 0;
        *end = limit;
        *step = 1;
        *direction = 1;
    }
}

static SIXELSTATUS
sixel_dither_apply_none_8bit(
    sixel_index_t *result,
    unsigned char *data,
    int width,
    int height,
    int band_origin,
    int output_start,
    int depth,
    unsigned char *palette,
    int method_for_scan,
    sixel_lookup_policy_interface_t const *lookup_policy,
    sixel_dither_t *dither)
{
    int lookup_hint;
    SIXELSTATUS status;
    int serpentine;
    int y;
    int start;
    int end;
    int step;
    int direction;
    int x;
    int absolute_y;
    int pos;
    size_t base;
    unsigned char const *source_pixel;
    int color_index;
    int output_index;
    unsigned char const *transparent_mask;
    size_t transparent_mask_size;
    int transparent_keycolor;
    int use_transparent_fence;
    int is_transparent;
    size_t absolute_index;
    unsigned char const *accumulation_pixel;
    int accumulation_keycolor;
    sixel_dither_6delta_row_t delta_row;
    int is_6delta_keep;
    int record_result;

    status = SIXEL_FALSE;

    if (dither == NULL || result == NULL) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    if (data == NULL || palette == NULL) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }
    if (lookup_policy == NULL || lookup_policy->vtbl == NULL
            || lookup_policy->vtbl->map_pixel == NULL
            || lookup_policy->vtbl->map_pixel_hint == NULL) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    if (depth > SIXEL_MAX_CHANNELS) {
        status = SIXEL_BAD_ARGUMENT;
        goto end;
    }

    transparent_mask = NULL;
    transparent_mask_size = 0U;
    transparent_keycolor = (-1);
    use_transparent_fence = 0;
    accumulation_pixel = NULL;
    accumulation_keycolor = (-1);
    is_6delta_keep = 0;
    record_result = 0;
    if (dither != NULL
            && dither->pipeline_transparent_mask != NULL
            && dither->pipeline_transparent_keycolor >= 0
            && dither->pipeline_transparent_keycolor < SIXEL_PALETTE_MAX) {
        transparent_mask = dither->pipeline_transparent_mask;
        transparent_mask_size = dither->pipeline_transparent_mask_size;
        transparent_keycolor = dither->pipeline_transparent_keycolor;
        use_transparent_fence = 1;
    }

    serpentine = (method_for_scan == SIXEL_SCAN_SERPENTINE);

    /* Preserve row notifications and scan order, including approximate cache
     * insertion order. Only unconstrained rows may bypass per-pixel fences. */
    if (sixel_lookup_policy_select_batch(dither->method_for_diffuse)
            && !use_transparent_fence && !dither->pipeline_6delta_enabled
            && band_origin >= output_start && band_origin >= 0
            && width > 0 && height > 0
            && lookup_policy->vtbl->map_pixels != NULL) {
        if (dither->pipeline_logger != NULL) {
            sixel_timeline_logger_logf(dither->pipeline_logger,
                "lookup", "policy", "none-batch", -1, -1, 0, 0, 0, 0,
                "byte");
        }
        for (y = 0; y < height; ++y) {
            absolute_y = band_origin + y;
            none_sixel_dither_scanline_params_fixed_8bit(
                serpentine, absolute_y, width,
                &start, &end, &step, &direction);
            pos = y * width + start;
            lookup_policy->vtbl->map_pixels(lookup_policy,
                data + (size_t)pos * (size_t)depth, (size_t)width,
                step * depth, result + pos, step, NULL);
            sixel_dither_pipeline_row_notify(dither, absolute_y);
        }
        return SIXEL_OK;
    }

    lookup_hint = -1;
    for (y = 0; y < height; ++y) {
        absolute_y = band_origin + y;
        none_sixel_dither_scanline_params_fixed_8bit(
            serpentine, absolute_y, width,
            &start, &end, &step, &direction);
        sixel_dither_6delta_row_prepare(dither, absolute_y, &delta_row);
        for (x = start; x != end; x += step) {
            pos = y * width + x;
            base = (size_t)pos * (size_t)depth;
            is_transparent = 0;
            absolute_index = 0U;
            if (absolute_y >= 0) {
                absolute_index = (size_t)absolute_y * (size_t)width
                    + (size_t)x;
            }
            if (use_transparent_fence && absolute_y >= 0) {
                if (absolute_index < transparent_mask_size
                        && transparent_mask[absolute_index] != 0U) {
                    is_transparent = 1;
                }
            }
            if (is_transparent) {
                if (absolute_y >= output_start) {
                    result[pos] = (sixel_index_t)transparent_keycolor;
                }
                continue;
            }

            source_pixel = data + base;
            record_result = absolute_y >= output_start ? 1 : 0;
            is_6delta_keep = 0;
            if (absolute_y >= 0) {
                is_6delta_keep =
                    sixel_dither_6delta_row_try_keep_rgb888(
                        dither,
                        &delta_row,
                        absolute_index,
                        x,
                        source_pixel,
                        record_result,
                        &accumulation_pixel,
                        &accumulation_keycolor);
            }
            if (is_6delta_keep != 0) {
                if (record_result != 0) {
                    result[pos] = (sixel_index_t)accumulation_keycolor;
                }
                continue;
            }
            color_index = lookup_policy->vtbl->map_pixel_hint(
                lookup_policy,
                source_pixel,
                lookup_hint);
            lookup_hint = color_index;
            /*
             * Now that the palette has had its say, let the color already on
             * screen compete with it.  Keeping wins ties because it costs no
             * output at all, and it can only be chosen when it is at least as
             * close in this local RGB metric as the selected emitted entry.
             * Later diffusion and perceptual quality are separate concerns.
             */
            if (absolute_y >= 0 && depth >= 3) {
                is_6delta_keep =
                    sixel_dither_6delta_row_try_keep_after_lookup(
                        dither,
                        &delta_row,
                        absolute_index,
                        x,
                        source_pixel,
                        palette + (size_t)color_index * (size_t)depth,
                        color_index,
                        record_result,
                        &accumulation_pixel,
                        &accumulation_keycolor);
                if (is_6delta_keep != 0) {
                    if (record_result != 0) {
                        result[pos] = (sixel_index_t)accumulation_keycolor;
                    }
                    continue;
                }
            }
            output_index = color_index;

            if (absolute_y >= output_start) {
                /*
                 * Palette indices are bounded by SIXEL_PALETTE_MAX,
                 * which fits in sixel_index_t (unsigned char).
                 */
                result[pos] = (sixel_index_t)output_index;
            }
        }
        if (absolute_y >= output_start) {
            sixel_dither_pipeline_row_notify(dither, absolute_y);
        }
    }

    status = SIXEL_OK;

end:
    return status;
}

typedef sixel_dither_policy_object_t sixel_dither_policy_none_8bit_object_t;

static sixel_dither_policy_none_8bit_object_t *
sixel_dither_policy_none_8bit_from_base(sixel_dither_policy_interface_t *policy)
{
    return (sixel_dither_policy_none_8bit_object_t *)(void *)policy;
}

static sixel_dither_policy_none_8bit_object_t const *
sixel_dither_policy_none_8bit_from_base_const(
    sixel_dither_policy_interface_t const *policy)
{
    return (sixel_dither_policy_none_8bit_object_t const *)(void const *)policy;
}

static void
sixel_dither_policy_none_8bit_ref(sixel_dither_policy_interface_t *policy)
{
    sixel_dither_policy_none_8bit_object_t *object;

    object = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_dither_policy_none_8bit_from_base(policy);
    (void)sixel_atomic_fetch_add_u32(&object->ref, 1U);
}

static void
sixel_dither_policy_none_8bit_unref(sixel_dither_policy_interface_t *policy)
{
    sixel_dither_policy_none_8bit_object_t *object;
    unsigned int previous;
    sixel_allocator_t *allocator;

    object = NULL;
    previous = 0U;
    allocator = NULL;
    if (policy == NULL) {
        return;
    }

    object = sixel_dither_policy_none_8bit_from_base(policy);
    previous = sixel_atomic_fetch_sub_u32(&object->ref, 1U);
    if (previous == 1U) {
        allocator = object->allocator;
        object->allocator = NULL;
        if (allocator != NULL) {
            sixel_allocator_free(allocator, object);
            sixel_allocator_unref(allocator);
        }
    }
}

static SIXELSTATUS
sixel_dither_policy_none_8bit_prepare(
    sixel_dither_policy_interface_t *policy,
    sixel_dither_policy_prepare_request_t const *request)
{
    sixel_dither_policy_none_8bit_object_t *object;

    object = NULL;
    if (policy == NULL || request == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_dither_policy_none_8bit_from_base(policy);
    object->method_for_scan = request->method_for_scan;
    object->pixelformat = request->pixelformat;
    object->options = request->options;
    object->options.method_for_diffuse = SIXEL_DIFFUSE_NONE;
    object->prepared = 1;
    return SIXEL_OK;
}

static SIXELSTATUS
sixel_dither_policy_none_8bit_make_effective_request(
    sixel_dither_policy_interface_t const *policy,
    sixel_dither_policy_apply_request_t const *request,
    sixel_dither_policy_effective_t *effective)
{
    sixel_dither_policy_none_8bit_object_t const *object;

    object = NULL;
    if (policy == NULL || request == NULL || effective == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }

    object = sixel_dither_policy_none_8bit_from_base_const(policy);
    return sixel_dither_policy_bind(object, request, effective);
}

static SIXELSTATUS
sixel_dither_policy_none_apply_8bit(
    sixel_dither_policy_interface_t *policy,
    sixel_dither_policy_apply_request_t const *request)
{
    SIXELSTATUS status;
    sixel_dither_policy_effective_t effective;
    sixel_lookup_policy_interface_t *lookup;

    memset(&effective, 0, sizeof(effective));
    status = sixel_dither_policy_none_8bit_make_effective_request(
        policy, request, &effective);
    if (SIXEL_FAILED(status)) {
        return status;
    }

    lookup = effective.lookup_policy;
    if (lookup == NULL || lookup->vtbl == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    if (lookup->vtbl->map_pixel == NULL ||
            lookup->vtbl->map_pixel_hint == NULL) {
        sixel_helper_set_additional_message(
            "sixel_dither_map_pixels: lookup policy is not prepared.");
        return SIXEL_BAD_ARGUMENT;
    }

    return sixel_dither_apply_none_8bit(effective.result, effective.data,
        effective.width, effective.height, effective.band_origin,
        effective.output_start, effective.depth, effective.palette,
        effective.method_for_scan, lookup, effective.dither);
}

static sixel_dither_policy_supports_parallel_result_t
sixel_dither_policy_none_8bit_supports_parallel_bands(
    sixel_dither_policy_interface_t const *policy)
{
    (void)policy;
    return 1;
}

static sixel_dither_policy_vtbl_t const
    g_sixel_dither_policy_none_8bit_vtbl = {
    sixel_dither_policy_none_8bit_ref,
    sixel_dither_policy_none_8bit_unref,
    sixel_dither_policy_none_8bit_prepare,
    sixel_dither_policy_get_configuration,
    sixel_dither_policy_none_apply_8bit,
    sixel_dither_policy_none_8bit_supports_parallel_bands
};

#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_dither_policy_none_8bit_new(
    sixel_allocator_t *allocator,
    void **policy)
{
    sixel_dither_policy_none_8bit_object_t *object;

    object = NULL;
    if (allocator == NULL || policy == NULL) {
        return SIXEL_BAD_ARGUMENT;
    }
    *policy = NULL;

    object = (sixel_dither_policy_none_8bit_object_t *)
        sixel_allocator_malloc(allocator, sizeof(*object));
    if (object == NULL) {
        return SIXEL_BAD_ALLOCATION;
    }

    object->base.vtbl = &g_sixel_dither_policy_none_8bit_vtbl;
    object->ref = 1U;
    object->allocator = allocator;
    object->prepared = 0;
    sixel_allocator_ref(allocator);
    object->method_for_scan = SIXEL_SCAN_AUTO;
    object->pixelformat = SIXEL_PIXELFORMAT_RGB888;

    *policy = &object->base;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif

/* emacs Local Variables:      */
/* emacs mode: c               */
/* emacs tab-width: 4          */
/* emacs indent-tabs-mode: nil */
/* emacs c-basic-offset: 4     */
/* emacs End:                  */
/* vim: set expandtab ts=4 sts=4 sw=4 : */
/* EOF */
