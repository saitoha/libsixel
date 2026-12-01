/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include "tests/_support/processing/gpu-palette/component_common.h"

#if defined(HAVE_METAL)
static int
certlut_test_complete(sixel_gpu_lookup_plan_interface_t *plan, int rebuild)
{
    sixel_gpu_lookup_binding_interface_t *binding;
    sixel_gpu_lookup_binding_view_t view;
    SIXELSTATUS status;
    int matches;

    if (plan->vtbl->begin(plan, &binding) != SIXEL_OK) return 0;
    status = binding->vtbl->get_view(binding, &view);
    matches = status == SIXEL_OK && view.needs_build == rebuild;
    status = binding->vtbl->finish(binding, matches ? SIXEL_OK : SIXEL_FALSE);
    binding->vtbl->unref(binding);
    return matches && status == SIXEL_OK;
}

static int
certlut_test_grid_cache(gpu_component_fixture_t *f, size_t coarse_size)
{
    sixel_palette_entries_request_t entries;
    sixel_gpu_lookup_program_view_t view;
    unsigned char colors[33 * 3];
    unsigned int i;
    size_t size;

    for (i = 0; i < sizeof(colors); ++i) colors[i] = (unsigned char)i;
    entries.entries = colors;
    entries.colors = 33;
    entries.depth = 3;
    if (f->palette->vtbl->init_entries(f->palette, &entries) != SIXEL_OK)
        return 0;

    /* Moving across the threshold must not evict the other fractional
     * allocation or label it valid for a different grid size. */
    for (i = 0; i < 4; ++i) {
        f->request.ncolors = 32 + i % 2;
        size = i % 2 == 0 ? coarse_size :
            (coarse_size - 256 * sizeof(uint32_t)) * 8 +
            256 * sizeof(uint32_t);
        if (f->provider->vtbl->prepare(f->provider, &f->request, &f->device,
                &f->other) != SIXEL_OK ||
            f->other->vtbl->describe(f->other, &view) != SIXEL_OK ||
            view.workspace_size != size ||
            !certlut_test_complete(f->other, i < 2))
            return 0;
        f->other->vtbl->unref(f->other);
        f->other = NULL;
    }
    return 1;
}
#endif

/* Precision belongs to the immutable plan's cache key. A byte plan held
 * across fractional preparation must remain usable with its byte ABI. */
int
test_gpu_certlut_fractional_cache(int argc, char **argv)
{
    gpu_component_fixture_t f;
    sixel_gpu_lookup_program_view_t byte_view, fractional_view;
    int result;

    (void)argc;
    (void)argv;
    result = 1;
    if (!gpu_component_open(&f, 4)) goto end;
    f.request.query_kind = SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL;
    if (f.provider->vtbl->prepare(f.provider, &f.request, &f.device,
            &f.other) != SIXEL_OK) goto end;
    if (f.plan == f.other) goto end;
    if (f.plan->vtbl->describe(f.plan, &byte_view) != SIXEL_OK) goto end;
    if (f.other->vtbl->describe(f.other, &fractional_view) != SIXEL_OK)
        goto end;
    if (byte_view.query_kind != SIXEL_GPU_LOOKUP_QUERY_BYTE ||
            fractional_view.query_kind != SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL)
        goto end;
#if defined(HAVE_METAL)
    if (!certlut_test_complete(f.plan, 1) ||
            !certlut_test_complete(f.other, 1)) goto end;
    f.other->vtbl->unref(f.other);
    f.other = NULL;

    /* Selecting the byte plan evicts the fractional plan. Both completed
     * tables still have to be available to subsequently prepared plans. */
    f.request.query_kind = SIXEL_GPU_LOOKUP_QUERY_BYTE;
    if (f.provider->vtbl->prepare(f.provider, &f.request, &f.device,
            &f.other) != SIXEL_OK || !certlut_test_complete(f.other, 0))
        goto end;
    f.other->vtbl->unref(f.other);
    f.other = NULL;
    f.request.query_kind = SIXEL_GPU_LOOKUP_QUERY_FRACTIONAL;
    if (f.provider->vtbl->prepare(f.provider, &f.request, &f.device,
            &f.other) != SIXEL_OK || !certlut_test_complete(f.other, 0))
        goto end;
    f.other->vtbl->unref(f.other);
    f.other = NULL;
    if (!certlut_test_grid_cache(&f, fractional_view.workspace_size))
        goto end;
#endif
    result = 0;
end:
    gpu_component_close(&f);
    return result;
}
