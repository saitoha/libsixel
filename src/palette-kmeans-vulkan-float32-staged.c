/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include <math.h>
#include <string.h>
#include "palette-kmeans-vulkan-float32-staged.h"
#include "palette.h"
#include "allocator.h"
#include "gpu-compute-vulkan.h"
#include "loader-common.h"
#include "compat_stub.h"
#include "options.h"

/* The same diagnostic control as Metal keeps Lloyd and mapping fixed
 * while comparing the optional preparation and scoring stages. */
int
sixel_vk_staged_enabled(void)
{
    char const *profile;

    if (!sixel_diagnostics_trace_topic_is_enabled("kmeans_backend"))
        return 1;
    profile = sixel_compat_getenv("SIXEL_KMEANS_GPU_PROFILE");
    return profile == NULL || strcmp(profile, "cpu-stages") != 0;
}

static char const *const vk_staged_source[] = {
#include "generated-vulkan/palette-kmeans-vulkan-float32-staged-shader.inc.h"
};
#define VK_STAGED_CHUNKS (sizeof(vk_staged_source) / sizeof(char const *))

typedef struct vk_staged_params {
    uint32_t count, passes, bits, soft, adaptive, fused;
    double scale[3], offset[3];
    uint32_t previous_mask, unused;
} vk_staged_params_t;

/* The last pass reads sorted runs. The two merge slots never alias. */
static unsigned int
vk_staged_sort(vk_staged_params_t *p, sixel_vk_io_t *io, uint32_t *jobs)
{
    unsigned int i;

    for (i = 0; (1u << i) < p->count; ++i) {}
    p->passes = i;
    for (i = 0; i <= p->passes + 1; ++i) jobs[i] = p->count;
    io[0] = (sixel_vk_io_t){p, NULL, sizeof(*p)};
    io[2] = io[3] = (sixel_vk_io_t){NULL, NULL, p->count * 16u};
    return p->passes + 2;
}

int
sixel_vk_sort_projections(sixel_kmeans_projection_entry_t *entries,
    unsigned int count, sixel_allocator_t *allocator)
{
    static sixel_vk_steps_t stage = SIXEL_VK_STEPS_INIT;
    vk_staged_params_t p = {0};
    sixel_vk_io_t io[5];
    uint32_t jobs[32], *order;
    double *keys;
    sixel_kmeans_projection_entry_t *sorted;
    unsigned int i, steps;
    int ok;

    if (count < 2 || count > (1u << 20)) return 0;
    keys = sixel_allocator_malloc(allocator, count * sizeof(*keys));
    order = sixel_allocator_malloc(allocator, count * sizeof(*order));
    sorted = sixel_allocator_malloc(allocator, count * sizeof(*sorted));
    ok = 0;
    if (!keys || !order || !sorted) goto end;
    for (i = 0; i < count; ++i) {
        keys[i] = entries[i].projection;
        if (!isfinite(keys[i])) goto end;
    }
    p.count = count;
    steps = vk_staged_sort(&p, io, jobs);
    io[1] = (sixel_vk_io_t){keys, NULL, count * sizeof(*keys)};
    io[4] = (sixel_vk_io_t){NULL, order, count * sizeof(*order)};
    if (sixel_vk_run_steps(&stage, vk_staged_source, VK_STAGED_CHUNKS,
            "staged_pca", 1, io, 5, jobs, steps) != SIXEL_OK) goto end;
    for (i = 0; i < count; ++i) {
        if (order[i] >= count) goto end;
        sorted[i] = entries[order[i]];
        if (i && sorted[i].projection < sorted[i-1].projection) goto end;
    }
    memcpy(entries, sorted, count * sizeof(*entries));
    sixel_trace_topic_message("kmeans_backend",
        "LSXKMPCA1|backend=vulkan|samples=%u", count);
    ok = 1;
end:
    sixel_allocator_free(allocator, sorted);
    sixel_allocator_free(allocator, order);
    sixel_allocator_free(allocator, keys);
    return ok;
}

void
sixel_vk_score_hints(sixel_kmeans_refine_request_t const *r,
    unsigned int *hints)
{
    static sixel_vk_steps_t stage = SIXEL_VK_STEPS_INIT;
    vk_staged_params_t p = {0};
    sixel_vk_io_t io[4];

    /* The sentinel delegates all ties and declined submissions to the
     * existing ordered scorer, preserving incumbent membership. */
    memset(hints, 0xff, (size_t)r->point_count * sizeof(*hints));
    if (r->point_count > UINT32_MAX / 24u) return;
    p.count = r->point_count;
    p.passes = r->center_count;
    io[0] = (sixel_vk_io_t){&p, NULL, sizeof(p)};
    io[1] = (sixel_vk_io_t){r->points, NULL, p.count * 24u};
    io[2] = (sixel_vk_io_t){r->centers, NULL, p.passes * 24u};
    io[3] = (sixel_vk_io_t){NULL, hints, p.count * sizeof(*hints)};
    if (sixel_vk_run_steps(&stage, vk_staged_source, VK_STAGED_CHUNKS,
            "staged_score", 1, io, 4, &p.count, 1) == SIXEL_OK)
        sixel_trace_topic_message("kmeans_backend",
            "LSXKMASSIGN1|backend=vulkan|samples=%u", p.count);
}

/* ICC conversion stays with its owning profile. Compact only visible
 * samples, in raster order, before generating the eight contributions. */
static SIXELSTATUS
vk_bins_window(sixel_palette_bin_histogram_t *histogram,
    double const *samples, float const *raster, unsigned char const *mask,
    size_t count, sixel_filter_binning_config_t const *config,
    sixel_palette_bin_range_t const *range, int soft,
    sixel_allocator_t *allocator)
{
    static sixel_vk_steps_t stage = SIXEL_VK_STEPS_INIT;
    vk_staged_params_t p = {0};
    sixel_vk_io_t io[8];
    sixel_palette_bin_entry_t *entry, empty_bin = {0};
    sixel_palette_bin_entry_t *bins;
    sixel_palette_icc_sample_cache_t cache = {0};
    float converted[3];
    float const *pixel;
    double *packed, v;
    uint32_t *keys, jobs[32], empty;
    void const *key_input, *prior_input;
    size_t key_size;
    unsigned int i, c, j, used, steps, levels;
    int fused;
    SIXELSTATUS status;

    if (histogram->bits_per_axis < 4 ||
            histogram->bits_per_axis > 8 || !count || count > (1u << 20) ||
            sizeof(*bins) != 40 || (!samples && !raster) ||
            config->binning->grid_map != SIXEL_PALETTE_BINNING_GRID_UNIFORM)
        return SIXEL_FALSE;
    fused = soft ? sixel_palette_bin_histogram_fma_mask() : 0;
    if (fused < 0) return SIXEL_FALSE;
    status = SIXEL_FALSE;
    packed = NULL;
    bins = NULL;
    keys = NULL;
    used = (unsigned int)count;
    if (raster) {
        packed = sixel_allocator_malloc(allocator, count * 24u);
        if (!packed) goto end;
        used = 0;
        for (i = 0; i < count; ++i) {
            if (mask && mask[i]) continue;
            pixel = raster + i * 3u;
            for (c = 0; c < 3; ++c)
                if (!isfinite(pixel[c])) goto end;
            if (config->icc_samples) {
                if (sixel_palette_read_icc_sample(converted, pixel,
                        config->icc_samples, &cache) != SIXEL_OK) goto end;
                pixel = converted;
            }
            for (c = 0; c < 3; ++c)
                packed[3u*used+c] = pixel[c];
            ++used;
        }
        samples = packed;
    }
    if (!used) {
        status = SIXEL_OK;
        goto end;
    }
    if (soft && used > (1u << 17)) goto end;
    p.count = used * (soft ? 8u : 1u);
    p.soft = soft;
    p.bits = histogram->bits_per_axis;
    p.fused = fused;
    memcpy(p.scale, config->scale, sizeof(p.scale));
    memcpy(p.offset, config->offset, sizeof(p.offset));
    /* Range adaptation uses the original safe-coordinate evidence. Keep
     * that addressing step on the host, retaining GPU moment reduction. */
    if (range) {
        p.adaptive = 1;
        levels = 1u << p.bits;
        keys = sixel_allocator_malloc(allocator, used * sizeof(*keys));
        if (!keys) goto end;
        for (i = 0; i < used; ++i) {
            keys[i] = 0;
            for (c = 0; c < 3; ++c) {
                v = sixel_palette_bin_map_sample_to_unit(samples[3*i+c],
                    1, c, p.scale, p.offset, config->binning->grid_map);
                j = v >= 1.0 ? levels - 1u : (unsigned int)(v * levels);
                j = sixel_palette_bin_range_sample_index(range,c,j,v,i);
                keys[i] = keys[i]*levels + j;
            }
        }
    }
    bins = sixel_allocator_malloc(allocator, p.count * sizeof(*bins));
    if (!bins) goto end;
    p.previous_mask = histogram->size ? histogram->mask : 0;
    steps = vk_staged_sort(&p, io, jobs);
    io[1] = (sixel_vk_io_t){samples, NULL, used * 24u};
    io[4] = (sixel_vk_io_t){NULL, bins, p.count * sizeof(*bins)};
    io[5] = (sixel_vk_io_t){NULL, NULL, p.count * 8u};
    empty = 0;
    /* PCC needs conditional expressions outside aggregate initializers.
     * Keep real buffers and their fallback sizes paired for empty inputs. */
    key_input = keys ? keys : &empty;
    key_size = keys ? used * sizeof(*keys) : sizeof(empty);
    prior_input = p.previous_mask ? histogram->entries : &empty_bin;
    io[6] = (sixel_vk_io_t){key_input, NULL, key_size};
    io[7] = (sixel_vk_io_t){prior_input, NULL,
        ((size_t)p.previous_mask + 1u) * sizeof(*bins)};
    if (sixel_vk_run_steps(&stage, vk_staged_source, VK_STAGED_CHUNKS,
            "staged_bins", 1, io, 8, jobs, steps) != SIXEL_OK) goto end;
    /* Once insertion starts an allocation error belongs to the caller.
     * Restarting on CPU would insert the successfully published bins twice. */
    status = SIXEL_OK;
    for (i = 0; i < p.count; ++i) {
        if (bins[i].weight == 0.0) continue;
        if (p.previous_mask) {
            entry = sixel_palette_bin_histogram_entry(histogram, bins[i].key);
            if (entry->weight != 0.0) {
                entry->weight = bins[i].weight;
                memcpy(entry->sum, bins[i].sum, sizeof(entry->sum));
                continue;
            }
        }
        status = sixel_palette_bin_histogram_reserve_next(histogram, allocator);
        if (status != SIXEL_OK) goto end;
        sixel_palette_bin_histogram_insert_moments(histogram, bins[i].key,
            bins[i].weight, bins[i].sum);
    }
    sixel_trace_topic_message("kmeans_backend",
        "LSXKMBINS1|backend=vulkan|samples=%u|soft=%d|icc=%d|bits=%u",
        used, soft, config->icc_samples != NULL, p.bits);
end:
    sixel_allocator_free(allocator, keys);
    sixel_allocator_free(allocator, bins);
    sixel_allocator_free(allocator, packed);
    return status;
}

/* Bound scratch by a window, preserving addition order across windows.
 * A declined later submission restarts from the original empty table. */
SIXELSTATUS
sixel_vk_kmeans_bins(sixel_palette_bin_histogram_t *histogram,
    double const *samples, float const *raster, unsigned char const *mask,
    size_t count, sixel_filter_binning_config_t const *config,
    sixel_palette_bin_range_t const *range, int soft,
    sixel_allocator_t *allocator)
{
    size_t first, n;
    SIXELSTATUS status;

    if (histogram->size || !count ||
            (mask && !config->visible_sample_count)) return SIXEL_FALSE;
    if (!soft || count <= (1u << 17))
        return vk_bins_window(histogram, samples, raster, mask, count, config,
            range, soft, allocator);
    for (first = 0; first < count; first += n) {
        n = count - first;
        if (n > (1u << 17)) n = 1u << 17;
        status = vk_bins_window(histogram, samples ? samples + 3*first : NULL,
            raster ? raster + 3*first : NULL, mask ? mask + first : NULL,
            n, config, NULL, 1, allocator);
        if (status == SIXEL_FALSE) {
            memset(histogram->entries, 0,
                histogram->capacity * sizeof(*histogram->entries));
            histogram->size = 0;
            if (histogram->reference_occupied)
                memset(histogram->reference_occupied, 0,
                    (histogram->reference_mask + 1u) / 8u);
        }
        if (status != SIXEL_OK) return status;
    }
    return SIXEL_OK;
}
#else
typedef int palette_kmeans_vulkan_float32_staged_disabled;
#endif
