/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif
#include "filter-sample.h"
#include "filter-sample-cpu-float32.h"

/* Match the byte scan's stride and five-pixel cross in native RGB.
 * Test ordered bounds so nonfinite neighbors cannot certify a solid line. */
static int
sixel_sample_solid_float32_line(float const *pixels, int width, int height,
    int x, int y, int dx, int dy, float const *center)
{
    float const *point;
    float difference;
    float const tolerance = (float)SIXEL_SAMPLE_SOLID_TOL / 255.0f;
    int i, c;

    if (x - 2 * dx < 0 || x + 2 * dx >= width ||
            y - 2 * dy < 0 || y + 2 * dy >= height)
        return 0;
    /* Apply the signed tap offsets before forming the unsigned index. */
    for (i = -2; i <= 2; ++i) {
        point = pixels + 3u * ((size_t)(y + i * dy) * (size_t)width +
                               (size_t)(x + i * dx));
        for (c = 0; c < 3; ++c) {
            difference = point[c] - center[c];
            if (!(difference >= -tolerance && difference <= tolerance))
                return 0;
        }
    }
    return 1;
}

typedef struct sixel_sample_solid_float32_color {
    double channels[3];
    double nearest;
    uint32_t count;
} sixel_sample_solid_float32_color_t;

unsigned int
sixel_sample_solid_float32_select(uint32_t const *cells, float *out,
    sixel_allocator_t *allocator)
{
    sixel_sample_solid_float32_color_t *live;
    uint32_t const *cell;
    uint64_t sum;
    double score, best_score, distance, d;
    unsigned int found, index, count, best;
    int c;

    live = sixel_allocator_malloc(allocator,
        SIXEL_SAMPLE_SOLID_CELLS * sizeof(*live));
    if (live == NULL)
        return 0u;
    count = 0u;
    for (index = 0u; index < SIXEL_SAMPLE_SOLID_CELLS; ++index) {
        cell = cells + 7u * index;
        if (cell[0] == 0u)
            continue;
        live[count].count = cell[0];
        live[count].nearest = 4.0;
        for (c = 0; c < 3; ++c) {
            sum = ((uint64_t)cell[4 + c] << 32) | cell[1 + c];
            live[count].channels[c] = (double)sum / (16777216.0 * cell[0]);
        }
        ++count;
    }
    /* Visit cells in key order for the same tie rule as byte sampling. */
    for (found = 0u; found < SIXEL_SAMPLE_SOLID_MAX; ++found) {
        best_score = found == 0u ? 0.0 :
            (double)SIXEL_SAMPLE_SOLID_SEPARATION_SQ / (255.0 * 255.0);
        best = count;
        for (index = 0u; index < count; ++index) {
            score = found == 0u ? live[index].count : live[index].nearest;
            if (score > best_score) {
                best_score = score;
                best = index;
            }
        }
        if (best == count)
            break;
        for (c = 0; c < 3; ++c)
            out[3u * found + c] = (float)live[best].channels[c];
        for (index = 0u; index < count; ++index) {
            distance = 0.0;
            for (c = 0; c < 3; ++c) {
                d = live[best].channels[c] - live[index].channels[c];
                distance += d * d;
            }
            if (distance < live[index].nearest)
                live[index].nearest = distance;
        }
    }
    sixel_allocator_free(allocator, live);
    return found;
}

void
sixel_sample_solid_float32_histogram(float const *pixels,
    unsigned char const *mask, int width, int height, int clip_x, int clip_y,
    unsigned int columns, unsigned int rows, uint32_t *cells)
{
    uint32_t *cell, q[3];
    uint64_t sum;
    unsigned int key, row, column;
    float const *center;
    size_t offset;
    int x, y, c;

    for (row = 0u; row < rows; ++row) {
        y = clip_y + row * SIXEL_SAMPLE_SOLID_STRIDE;
        for (column = 0u; column < columns; ++column) {
            x = clip_x + column * SIXEL_SAMPLE_SOLID_STRIDE;
            offset = (size_t)y * width + x;
            if (mask != NULL && mask[offset])
                continue;
            center = pixels + 3u * offset;
            for (c = 0; c < 3; ++c) {
                if (!(center[c] >= 0.0f && center[c] <= 1.0f))
                    break;
                q[c] = (uint32_t)(center[c] * 16777216.0f);
            }
            if (c != 3 || (!sixel_sample_solid_float32_line(pixels,
                    width, height, x, y, 1, 0, center) &&
                    !sixel_sample_solid_float32_line(pixels, width,
                        height, x, y, 0, 1, center)))
                continue;
            key = 0u;
            for (c = 0; c < 3; ++c) {
                key = (key << 4u) | (q[c] == 16777216u ? 15u :
                    q[c] >> 20u);
            }
            cell = cells + 7u * key;
            ++cell[0];
            for (c = 0; c < 3; ++c) {
                /* Keep the two-word histogram layout shared with Metal. */
                sum = (uint64_t)cell[1 + c] + q[c];
                cell[1 + c] = (uint32_t)sum;
                cell[4 + c] += (uint32_t)(sum >> 32);
            }
        }
    }
}
