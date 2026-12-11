/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#include "palette-kmeans-metal-float32-refine.h"
#include "allocator.h"
#include "sixel_atomic.h"

typedef struct kmeans_m32_refiner {
    sixel_kmeans_refiner_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
} kmeans_m32_refiner_t;

static void
kmeans_m32_ref(sixel_kmeans_refiner_interface_t *self)
{
    kmeans_m32_refiner_t *refiner;

    refiner = (kmeans_m32_refiner_t *)self;
    (void)sixel_atomic_fetch_add_u32(&refiner->ref, 1);
}

static void
kmeans_m32_unref(sixel_kmeans_refiner_interface_t *self)
{
    kmeans_m32_refiner_t *refiner;
    sixel_allocator_t *allocator;

    refiner = (kmeans_m32_refiner_t *)self;
    if (sixel_atomic_fetch_sub_u32(&refiner->ref, 1) != 1) return;
    allocator = refiner->allocator;
    sixel_allocator_free(allocator, refiner);
    sixel_allocator_unref(allocator);
}

static int
kmeans_m32_available(sixel_kmeans_refiner_interface_t *self)
{
    (void)self;
    return sixel_kmeans_metal_is_available();
}

static int
kmeans_m32_initialized(sixel_kmeans_refiner_interface_t *self)
{
    (void)self;
    return sixel_kmeans_metal_is_initialized();
}

static SIXELSTATUS
kmeans_m32_refine(sixel_kmeans_refiner_interface_t *self,
    sixel_kmeans_refine_request_t const *request, unsigned int *iterations)
{
    (void)self;
    return sixel_kmeans_metal_refine(request, iterations);
}

static sixel_kmeans_refiner_vtbl_t const kmeans_m32_vtbl = {
    kmeans_m32_ref, kmeans_m32_unref, kmeans_m32_available,
    kmeans_m32_initialized, kmeans_m32_refine
};

/* Ownership escapes through the returned component interface. */
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_palette_kmeans_metal_float32_refine_new(sixel_allocator_t *allocator,
    void **result)
{
    kmeans_m32_refiner_t *refiner;

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    refiner = sixel_allocator_calloc(allocator, 1, sizeof(*refiner));
    if (refiner == NULL) return SIXEL_BAD_ALLOCATION;
    refiner->iface.vtbl = &kmeans_m32_vtbl;
    refiner->ref = 1;
    refiner->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &refiner->iface;
    return SIXEL_OK;
}
#if defined(HAVE_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif
#endif /* defined(HAVE_METAL) */
