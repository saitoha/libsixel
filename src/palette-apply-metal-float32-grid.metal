/* SPDX-License-Identifier: MIT */
#define PA_BUF(i) [[buffer(i)]]
#define PA_GID uint i [[thread_position_in_grid]]

static float3 resident_grid_color(device const uchar *rgb, uint i,
    uint byte_input, uint linear, uint first, uint entries,
    constant float *decode,
    device const float4 *table, constant srgb_repair_entry *exact,
    device atomic_uint *repair, thread bool &uncertain)
{
    uncertain = false;
    if (byte_input) {
        uchar3 c = uchar3(((device const packed_uchar3 *)rgb)[i]);
        return float3(decode[c.x], decode[c.y], decode[c.z]);
    }
    float3 c = float3(((device const packed_float3 *)rgb)[i]);
    if (linear) {
        for (uint j = 0; j < 3; ++j) {
            bool miss;
            uint bits = as_type<uint>(c[j]);
            c[j] = as_type<float>(srgb_transfer(bits, table, exact,
                                                first, entries, miss));
            if (miss) {
                // Keep distinct keys for a bounded host rounding retry.
                uint slot = (bits ^ (bits >> 11u) ^ (bits >> 21u)) & 63u;
                uint prior = atomic_load_explicit(&repair[slot],
                                                  memory_order_relaxed);
                while (!prior && !atomic_compare_exchange_weak_explicit(
                        &repair[slot], &prior, bits, memory_order_relaxed,
                        memory_order_relaxed)) {
                }
                if (prior && prior != bits)
                    atomic_store_explicit(&repair[64], 1u,
                                          memory_order_relaxed);
                uncertain = true;
            }
        }
    }
    return c;
}

// The producer supplies the device-written palette count and failure word.
struct ApplyGrid {
    uint count, byte_input, linear, first, entries;
    uint width, diffuse, phase_x, phase_y, channel_rgb, recheck_limit;
    uint dynamic_strength;
    float strength;
};

// For palette growth, the final count selects the automatic amplitude.
static float3 kf_positional_shift(uint i, constant ApplyGrid &g,
    device const float *shifts, uint colors)
{
    if (!g.diffuse)
        return float3(0);
    float strength = g.dynamic_strength ? shifts[4096u + colors] : g.strength;
    uint x = i % g.width, y = i / g.width;
    if (g.diffuse == 1u) {
        uint phase = ((x + 236u * y) * 119u) & 255u;
        float3 noise = ((device const packed_float3 *)shifts)[phase];
        return g.dynamic_strength ? (noise * strength) * (32.0f / 255.0f)
                                  : noise;
    }
    if (g.diffuse == 2u) {
        uint3 phase = (((x & 511u) + uint3(0u, 29u, 58u)) ^
                       (149u * (y & 511u))) * 1234u;
        float3 noise =
            (float3(phase & 511u) / 256.0f - 1.0f) * strength;
        return noise * (32.0f / 255.0f);
    }
    uint3 channels = g.channel_rgb * uint3(1u, 2u, 3u);
    uint3 bx = (x + g.phase_x + 17u * channels) & 63u;
    uint3 by = (y + g.phase_y + 31u * channels) & 63u;
    uint3 offsets = by * 64u + bx;
    float3 noise = float3(shifts[offsets.x], shifts[offsets.y],
                          shifts[offsets.z]);
    return g.dynamic_strength ? (noise * strength) * (32.0f / 255.0f) : noise;
}

#if !defined(KF_LOOKUP_PROGRAM)
static float kf_distance(float3 delta)
{
    return delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
}

// Cull a center only if its affine distance gap stays positive throughout
// the cell, including a guard for FP32 distance and gap arithmetic.
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_lut(device const packed_float3 *centers PA_BUF(2),
    constant uint &count PA_BUF(9), device uint *masks PA_BUF(18), PA_GID)
{
    if (!count)
        return;
    uint3 b = uint3(i >> 8, (i >> 4) & 15u, i & 15u);
    float3 low = float3(b) / 16.0f;
    float3 high = low + (1.0f / 16.0f);
    // Edge cells cover admitted positional offsets outside the unit cube.
    low = select(low, float3(-0.126f), b == 0u);
    high = select(high, float3(1.126f), b == 15u);
    float3 q = (low + high) * 0.5f;
    float3 span = high - low + 0x1p-16f;
    float best = INFINITY;
    uint seed = 0;
    for (uint c = 0; c < count; ++c) {
        float d = kf_distance(q - float3(centers[c]));
        if (d < best) {
            best = d;
            seed = c;
        }
    }
    uint masks_per_cell = (count + 31u) / 32u;
    uint mask[8] = {};
    mask[seed / 32u] = 1u << (seed % 32u);
    for (uint c = 0; c < count; ++c) {
        float3 center = float3(centers[c]);
        float d = kf_distance(q - center);
        float3 gap = abs(center - float3(centers[seed])) * span;
        float bound = gap.x + gap.y + gap.z +
            max(d, best) * 0x1p-15f + 0x1p-112f;
        if (d - best <= bound)
            mask[c / 32u] |= 1u << (c % 32u);
    }
    for (uint word = 0; word < masks_per_cell; ++word)
        masks[i * masks_per_cell + word] = mask[word];
}

static uint kf_grid_lookup(float3 q, constant packed_float3 *centers,
    uint count, device const uint *masks, float error)
{
    uint3 b = min(uint3(clamp(q, 0.0f, 1.0f) * 16.0f), uint3(15));
    uint words = (count + 31u) / 32u;
    uint cell = ((b.x << 8) | (b.y << 4) | b.z) * words;
    bool bounded = all(q >= -0.126f) && all(q <= 1.126f) &&
                   error <= 0x1p-17f;
    float best = INFINITY, second = INFINITY;
    uint owner = 0;
    for (uint word = 0; word < words; ++word) {
        uint mask = bounded ? masks[cell + word] : ~0u;
        if (!bounded && word == words - 1u && (count & 31u))
            mask = (1u << (count & 31u)) - 1u;
        while (mask) {
            uint c = word * 32u + ctz(mask);
            mask &= mask - 1;
            float d = kf_distance(q - float3(centers[c]));
            if (d < best) {
                second = best;
                best = d;
                owner = c;
            } else if (any(float3(centers[c]) != float3(centers[owner]))) {
                second = min(second, d);
            }
        }
    }
    if (isfinite(second)) {
        float clear = second - best - second * 0x1p-19f - 0x1p-118f;
        if (!(clear > 0.0f) ||
            (error > 0.0f && clear * clear <= 64.0f * error * error * second))
            return count;
    }
    return owner;
}
#endif

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_apply(device const uchar *rgb PA_BUF(10),
    constant packed_float3 *centers PA_BUF(2),
    constant uint &count PA_BUF(9),
    device const uint *masks PA_BUF(18), device uchar *indexes PA_BUF(21),
    constant ApplyGrid &g PA_BUF(22), constant float *decode PA_BUF(23),
    device const float4 *table PA_BUF(19),
    constant srgb_repair_entry *exact PA_BUF(20),
    device atomic_uint &failed PA_BUF(7),
    device atomic_uint *repair PA_BUF(25),
    device const float *shifts PA_BUF(26),
    device uint *rechecks PA_BUF(27), PA_GID)
{
#pragma clang fp contract(off)
    if (i >= g.count || (!count && !g.linear))
        return;
    // Even after a sampled transfer miss, discover the remaining keys
    // from the raster so the next command can handle the whole frame.
    bool miss;
    float3 q = resident_grid_color(rgb, i, g.byte_input, g.linear, g.first,
                                   g.entries, decode, table, exact, repair,
                                   miss);
    if (miss || !all(isfinite(q)) || any(q < 0) || any(q > 1)) {
        atomic_fetch_or_explicit(&failed, miss ? 2u : 1u,
                                 memory_order_relaxed);
        return;
    }
    if (!count)
        return;
    float3 shift = kf_positional_shift(i, g, shifts, count);
    float error = g.diffuse ?
        max(max(abs(q.x) + abs(shift.x), abs(q.y) + abs(shift.y)),
            abs(q.z) + abs(shift.z)) * 0x1p-21f + 0x1p-116f : 0.0f;
    q += shift;
    if (!all(isfinite(q))) {
        atomic_fetch_or_explicit(&failed, 1u, memory_order_relaxed);
        return;
    }
#if defined(KF_LOOKUP_PROGRAM)
    uint owner = lookup_rgbf32_certified(q, centers, count,
        (device const uchar *)masks, error);
#else
    uint owner = kf_grid_lookup(q, centers, count, masks, error);
#endif
    if (owner >= count) {
        // Publish only after the host has resolved this bounded list.
        device atomic_uint *size = (device atomic_uint *)rechecks;
        if (atomic_load_explicit(size, memory_order_relaxed) <=
                g.recheck_limit) {
            uint entry = atomic_fetch_add_explicit(size, 1u,
                                                    memory_order_relaxed);
            if (entry < g.recheck_limit)
                rechecks[1u + entry] = i;
        }
        owner = 0;
    }
    indexes[i] = uchar(owner);
}

#undef PA_GID
#undef PA_BUF
