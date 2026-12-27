/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#if defined(HAVE_VULKAN)
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gpu-palette-vulkan.h"

/* The small data-dependent trees are built once per palette. Their
 * implicit children use one-based heap indices. Each node stores the site
 * and a projection or radius separating the left and right subtrees. */
typedef struct {
    uint32_t index;
    float key;
} vk_site_t;

static int
vk_site_compare(void const *a, void const *b)
{
    vk_site_t const *x, *y;

    x = a;
    y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return (int)x->index - (int)y->index;
}

static float
vk_site_distance(float const *p, unsigned int i, unsigned int j)
{
    float x, y, z;

    x = p[3 * i] - p[3 * j];
    y = p[3 * i + 1] - p[3 * j + 1];
    z = p[3 * i + 2] - p[3 * j + 2];
    return sqrtf(x * x + y * y + z * z);
}

static void
vk_site_tree(uint32_t *out, float const *p, vk_site_t *sites,
    unsigned int n, unsigned int node, int vp)
{
    unsigned int i, level, left, index;
    float key;

    if (!n) return;
    /* Fill the last heap level from the left, keeping all n nodes dense. */
    level = 1;
    while (level * 2 <= n) level *= 2;
    left = n == 1 ? 0 : level / 2 - 1 +
        (n - level + 1 < level / 2 ? n - level + 1 : level / 2);
    if (vp) {
        index = sites[n - 1].index;
        for (i = 0; i + 1 < n; ++i)
            sites[i].key = vk_site_distance(p, index, sites[i].index);
        qsort(sites, n - 1, sizeof(*sites), vk_site_compare);
        key = left ? sites[left - 1].key : 0.0f;
    } else {
        index = sites[left].index;
        key = sites[left].key;
    }
    out[2 * node] = index;
    memcpy(out + 2 * node + 1, &key, sizeof(key));
    vk_site_tree(out, p, sites, left, node * 2, vp);
    vk_site_tree(out, p, sites + left + !vp, n - left - 1,
        node * 2 + 1, vp);
}

/* A ball is a representative, an enclosing radius and an eight-word
 * register mask. Stratification keeps the centers distinct for any n. */
static void
vk_site_cover(uint32_t *out, float const *p, unsigned int n)
{
    unsigned int i, j, balls, owner;
    float radii[16] = {0}, best, d;

    balls = (n + 15) / 16;
    memset(out, 0, 10 * balls * sizeof(*out));
    for (j = 0; j < balls; ++j)
        out[10 * j] = (j * n + n / 2) / balls;
    for (i = 0; i < n; ++i) {
        owner = 0;
        best = vk_site_distance(p, i, out[0]);
        for (j = 1; j < balls; ++j) {
            d = vk_site_distance(p, i, out[10 * j]);
            if (d >= best) continue;
            owner = j;
            best = d;
        }
        if (best > radii[owner]) radii[owner] = best;
        out[10 * owner + 2 + i / 32] |= 1u << (i % 32);
    }
    for (j = 0; j < balls; ++j)
        memcpy(out + 10 * j + 1, radii + j, sizeof(float));
}

void
sixel_gpu_vulkan_lookup_pack(uint32_t *out, int policy, float const *palette,
    unsigned int colors)
{
    vk_site_t sites[SIXEL_PALETTE_MAX];
    unsigned int i;

    if (policy == SIXEL_LUT_POLICY_RBC) {
        vk_site_cover(out, palette, colors);
        return;
    }
    for (i = 0; i < colors; ++i) {
        sites[i].index = i;
        sites[i].key = palette[3 * i];
    }
    if (policy == SIXEL_LUT_POLICY_EYTZINGER)
        qsort(sites, colors, sizeof(*sites), vk_site_compare);
    vk_site_tree(out, palette, sites, colors, 1,
        policy == SIXEL_LUT_POLICY_VPTREE);
}
#else
typedef int lookup_vulkan_float32_disabled;
#endif
