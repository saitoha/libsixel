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
};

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
    float3 q = (float3(i >> 8, (i >> 4) & 15u, i & 15u) + 0.5f) / 16.0f;
    float best = INFINITY;
    uint seed = 0;
    for (uint c = 0; c < count; ++c) {
        float d = kf_distance(q - float3(centers[c]));
        if (d < best) {
            best = d;
            seed = c;
        }
    }
    uint mask = 1u << seed;
    for (uint c = 0; c < count; ++c) {
        float3 center = float3(centers[c]);
        float d = kf_distance(q - center);
        float3 gap = abs(center - float3(centers[seed]));
        float bound = (gap.x + gap.y + gap.z) / 16.0f +
            max(d, best) * 0x1p-15f + 0x1p-112f;
        if (d - best <= bound)
            mask |= 1u << c;
    }
    masks[i] = mask;
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_apply(device const uchar *rgb PA_BUF(10),
    device const packed_float3 *centers PA_BUF(2),
    constant uint &count PA_BUF(9),
    device const uint *masks PA_BUF(18), device uchar *indexes PA_BUF(21),
    constant ApplyGrid &g PA_BUF(22), constant float *decode PA_BUF(23),
    device const float4 *table PA_BUF(19),
    constant srgb_repair_entry *exact PA_BUF(20),
    device atomic_uint &failed PA_BUF(7),
    device atomic_uint *repair PA_BUF(25), PA_GID)
{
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
    uint3 b = min(uint3(q * 16.0f), uint3(15));
    uint mask = masks[(b.x << 8) | (b.y << 4) | b.z];
    float best = INFINITY, second = INFINITY;
    uint owner = 0;
    while (mask) {
        uint c = ctz(mask);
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
    if (isfinite(second) &&
            second - best <= second * 0x1p-19f + 0x1p-118f)
        atomic_fetch_or_explicit(&failed, 4u, memory_order_relaxed);
    indexes[i] = uchar(owner);
}

#undef PA_GID
#undef PA_BUF
