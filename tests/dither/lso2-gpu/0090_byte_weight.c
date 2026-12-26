/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <math.h>
#include "tests/_support/lso2-gpu/fixture.h"
#include "src/lso2-device-coefficients.h"

#if defined(HAVE_METAL)
#define BWG_WEIGHT 40

/* The fixture palette. Entry 4 is the reserved key. */
static int const bwg_gray[4] = { 0, 13, 26, 51 };

/* Share of a channel error for one tap of the standard curve. */
static float
bwg_share(float error, int tap)
{
    int level;

    level = (int)(fabsf(error) + .5f);
    level = level > 255 ? 255 : level;
    return error * ((float)lso2_gpu_ratios[level][tap] /
        (float)lso2_gpu_ratios[level][6]);
}

static float
bwg_scale(lso2_gpu_fixture_t const *f, int x, int top, int rows)
{
    unsigned int sum, squares, count, value;
    int left, right, row, column;

    sum = squares = count = 0u;
    left = x / 8 * 8;
    right = left + 8 < LSO2_GPU_WIDTH ? left + 8 : LSO2_GPU_WIDTH;
    for (row = top; row < top + rows; ++row) {
        for (column = left; column < right; ++column) {
            value = f->pixels[(row * LSO2_GPU_WIDTH + column) * 3 + 1];
            sum += value;
            squares += value * value;
            ++count;
        }
    }
    value = (count * squares - sum * sum) / (count * count);
    return fminf(1.f + (float)value / 25.f, 24.f);
}

/* Scalar form of the column-first rule. The image is narrower than one
 * segment, so each band is a single uninterrupted walk. RETAINED is the gray
 * level of the whole valid baseline. */
static void
bwg_reference(lso2_gpu_fixture_t const *f, int retained,
    unsigned char *indexes, unsigned char *skip)
{
    float carry[LSO2_GPU_WIDTH + 2][6][3];
    float query[3], error, best, total, unit;
    int painted[4]; /* latest column that used each color */
    int top, rows, x, n, row, step, c, k, choice, shown, age, exact, tap;
    int target[6][2];

    for (top = 0; top < LSO2_GPU_HEIGHT; top += 6) {
        rows = LSO2_GPU_HEIGHT - top < 6 ? LSO2_GPU_HEIGHT - top : 6;
        memset(carry, 0, sizeof(carry));
        for (k = 0; k < 4; ++k) painted[k] = -1024;
        for (x = 0; x < LSO2_GPU_WIDTH; ++x) {
            unit = BWG_WEIGHT * bwg_scale(f, x, top, rows);
            step = x % 2 ? -1 : 1;
            for (n = 0; n < rows; ++n) {
                row = step > 0 ? n : rows - 1 - n;
                best = 0.f;
                exact = 1;
                for (c = 0; c < 3; ++c) {
                    query[c] = f->pixels[((top + row) * LSO2_GPU_WIDTH + x)
                        * 3 + c] + carry[x][row][c];
                    query[c] = fminf(fmaxf(query[c], 0.f), 255.f);
                    error = query[c] - (float)retained;
                    best += error * error;
                    exact = exact && fabsf(error) < .5f;
                }
                choice = -1;
                for (k = 0; k < 4; ++k) {
                    total = 0.f;
                    for (c = 0; c < 3; ++c) {
                        error = query[c] - (float)bwg_gray[k];
                        total += error * error;
                    }
                    age = x - painted[k];
                    total += unit * (age == 0 ? .3f : age == 1 ? 1.f
                        : age <= 6 ? 3.f : 5.f);
                    if (total < best) {
                        best = total;
                        choice = k;
                    }
                }
                shown = choice < 0 ? retained : bwg_gray[choice];
                if (choice >= 0) painted[choice] = x;
                k = (top + row) * LSO2_GPU_WIDTH + x;
                indexes[k] = (unsigned char)(choice < 0 ? 4 : choice);
                skip[k] = (unsigned char)(choice >= 0 ? 0 : exact ? 1 : 3);
                /* Columns and rows of the six receivers. */
                target[0][0] = row + step >= 0 && row + step < rows ? 0 : 1;
                target[0][1] = target[0][0] ? row : row + step;
                target[1][0] = row + 2 * step >= 0 && row + 2 * step < rows
                    ? 0 : 1;
                target[1][1] = row + 2 * step;
                target[2][0] = target[3][0] = target[4][0] = 1;
                target[2][1] = row - step;
                target[3][1] = target[5][1] = row;
                target[4][1] = row + step;
                target[5][0] = 2;
                for (tap = 0; tap < 6; ++tap) {
                    k = target[tap][1];
                    k = k < 0 ? 0 : k >= rows ? rows - 1 : k;
                    for (c = 0; c < 3; ++c) {
                        carry[x + target[tap][0]][k][c] +=
                            bwg_share(query[c] - (float)shown, tap);
                    }
                }
            }
        }
    }
}

static int
bwg_open(lso2_gpu_fixture_t *f, char const *lookup)
{
    sixel_lookup_policy_configuration_t configuration;

    memset(&configuration, 0, sizeof(configuration));
    configuration.kind = strcmp(lookup, "blockcull") == 0
        ? SIXEL_LUT_POLICY_BLOCKCULL : SIXEL_LUT_POLICY_NONE;
    configuration.pixelformat = SIXEL_PIXELFORMAT_RGB888;
    return lso2_gpu_fixture_open_lookup(f, SIXEL_DIFFUSE_LSO2,
        &configuration);
}

/* Usage: MODE is full or offset (a partial frame of a larger plane), then
 * the lookup policy that supplies new colors. */
int
test_lso2_gpu_byte_weight(int argc, char **argv)
{
    lso2_gpu_fixture_t f;
    unsigned char indexes[LSO2_GPU_PIXELS];
    unsigned char skip[LSO2_GPU_PIXELS];
    sixel_palette_apply_deferred_interface_t *deferred;
    int painted;
    int outcome;
    int i;

    if (argc < 3) return 1;
    outcome = bwg_open(&f, argv[2]);
    if (outcome != 0) goto end;
    if (strcmp(f.device->vtbl->program_format(f.device),
            "metal.lookup-rgb8.v1") != 0) {
        outcome = 77;
        goto end;
    }
    outcome = 1;
    deferred = NULL;
    f.configuration.options.delta_byte_weight = BWG_WEIGHT;
    LSO2_GPU_CHECK(lso2_gpu_fixture_baseline(&f,
        strcmp(argv[1], "offset") == 0) == SIXEL_OK);
    f.run.delta.byte_weight = BWG_WEIGHT;
    f.run.delta.error_mode = SIXEL_6DELTA_ERROR_DIFFUSE;
    LSO2_GPU_CHECK(lso2_gpu_fixture_prepare(&f) == SIXEL_OK);
    /* Choices need the baseline, so no solve may run ahead of it. */
    LSO2_GPU_CHECK(f.apply->vtbl->get_deferred(f.apply, &deferred)
        == SIXEL_FEATURE_ERROR);
    LSO2_GPU_CHECK(lso2_gpu_fixture_run(&f) == SIXEL_OK);
    bwg_reference(&f, 31, indexes, skip);
    painted = 0;
    for (i = 0; i < LSO2_GPU_PIXELS; ++i) {
        if (f.image->indexes[i] != indexes[i] ||
                f.image->skip[i] != skip[i]) {
            fprintf(stderr, "x=%d y=%d index %d/%d skip %d/%d\n",
                i % LSO2_GPU_WIDTH, i / LSO2_GPU_WIDTH,
                f.image->indexes[i], indexes[i], f.image->skip[i], skip[i]);
            goto end;
        }
        painted += skip[i] == 0;
    }
    /* The scene must exercise both outcomes. */
    LSO2_GPU_CHECK(painted > 20 && painted < LSO2_GPU_PIXELS - 20);
    outcome = 0;
end:
    lso2_gpu_fixture_close(&f);
    return outcome;
}
#else
int
test_lso2_gpu_byte_weight(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return 77;
}
#endif
