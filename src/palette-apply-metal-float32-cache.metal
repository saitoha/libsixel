/* SPDX-License-Identifier: MIT */
constant uint hb_f32_hash_slots = 1024u;
constant uint hb_f32_raw_probes = 16u;
constant uint hb_f32_decline_srgb = 8u;
constant uint hb_f32_repair_overflow = 16u;
constant uint hb_f32_repair_slots = 64u;

static uint3
hb_f32_read(device const uchar *source, constant const float *decode,
            uint byte_input, uint index)
{
    if (byte_input != 0u) {
        uint offset = 3u * index;
        return as_type<uint3>(float3(decode[source[offset]],
            decode[source[offset + 1u]], decode[source[offset + 2u]]));
    }
    return uint3(((device const packed_uint3 *)source)[index]);
}

static bool
hb_f32_supported(uint3 key)
{
    // Positive finite SDR includes +0. Preserve -0 through the CPU path.
    return all(key <= 0x3f800000u);
}

static uint
hb_f32_hash(uint3 key)
{
    uint h = (key.x * 0x9e3779b1u) ^ (key.y * 0x85ebca77u) ^
        (key.z * 0xc2b2ae3du);
    h ^= h >> 16u;
    h *= 0x7feb352du;
    return (h ^ (h >> 15u)) & (hb_f32_hash_slots - 1u);
}

static uint
hb_f32_sample_pixel(uint width, uint stride, uint columns, uint sample)
{
    return ((sample / columns) * width + sample % columns) * stride;
}

/* The first word records errors from apply. Remaining words are a
 * bounded, deduplicated set of linear inputs requiring CPU rounding. */
static void
hb_f32_record_rounding(uint key, device atomic_uint *repair)
{
    uint slot = (key ^ (key >> 11u) ^ (key >> 21u)) &
        (hb_f32_repair_slots - 1u);
    for (uint i = 0u; i < 16u; ++i) {
        device atomic_uint *entry = repair + 1u + slot;
        uint previous = atomic_load_explicit(entry, memory_order_relaxed);
        if (previous == 0u &&
            atomic_compare_exchange_weak_explicit(entry, &previous, key,
                memory_order_relaxed, memory_order_relaxed))
            return;
        if (previous == key) return;
        if (atomic_load_explicit(repair, memory_order_relaxed) &
                hb_f32_repair_overflow)
            return;
        if (previous != 0u)
            slot = (slot + 1u) & (hb_f32_repair_slots - 1u);
    }
    atomic_fetch_or_explicit(repair, hb_f32_repair_overflow,
                             memory_order_relaxed);
}

static uint3
hb_f32_srgb(uint3 raw, device const float4 *table,
            constant srgb_repair_entry *exact,
            uint first, uint entries, device atomic_uint *repair,
            thread bool &uncertain)
{
    bool r, g, b;
    uint3 gamma;
    gamma.x = srgb_transfer(raw.x, table, exact, first, entries, r);
    gamma.y = srgb_transfer(raw.y, table, exact, first, entries, g);
    gamma.z = srgb_transfer(raw.z, table, exact, first, entries, b);
    uncertain = r || g || b;
    if (r) hb_f32_record_rounding(raw.x, repair);
    if (g) hb_f32_record_rounding(raw.y, repair);
    if (b) hb_f32_record_rounding(raw.z, repair);
    return gamma;
}

// The count and status live in the GPU-produced histogram result.
struct ApplyCache {
    uint width, stride, columns, pixels, byte_input, linear;
    uint srgb_first, srgb_entries, exact_limit;
};

/* The byte sentinel is outside the useful result range only when checked
 * as uint. A palette with 256 colors can still publish register 255. */
static uint
hb_f32_certified(uint3 key, device const packed_uint3 *palette, uint count)
{
    float3 sample = as_type<float3>(key);
    float best = INFINITY;
    float next = INFINITY;
    uint winner = 0u;
    for (uint i = 0u; i < count; ++i) {
        float3 gap = sample - as_type<float3>(uint3(palette[i]));
        float score = (gap.x * gap.x + gap.y * gap.y) + gap.z * gap.z;
        if (score < best) {
            next = best;
            best = score;
            winner = i;
        } else {
            next = min(next, score);
        }
    }
    return count == 1u || next - best > next * 0x1p-19f + 0x1p-118f
        ? winner : 256u;
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_cache(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *slots [[buffer(2)]],
    device const uint *occupied [[buffer(3)]],
    device atomic_uint *result [[buffer(4)]],
    device const packed_uint3 *palette [[buffer(5)]],
    device uint4 *registers [[buffer(6)]],
    constant ApplyCache &p [[buffer(7)]],
    uint tid [[thread_position_in_grid]])
{
    uint colors = atomic_load_explicit(result + 2u, memory_order_relaxed);
    if (p.exact_limit != 0u || colors == 0u ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u ||
        tid >= atomic_load_explicit(result, memory_order_relaxed))
        return;
    uint slot = occupied[tid];
    uint index = atomic_load_explicit(slots + slot, memory_order_relaxed);
    uint3 key = hb_f32_read(source, decode, p.byte_input, index - 1u);
    uint winner = hb_f32_certified(key, palette, colors);
    if (winner == 256u)
        atomic_store_explicit(result + 1u, 7u, memory_order_relaxed);
    else
        registers[slot] = uint4(key, winner + 1u);
}

static uint
hb_f32_register(uint3 key, device const uint4 *registers,
                device const packed_uint3 *palette, uint count)
{
    uint slot = hb_f32_hash(key);
    for (uint probe = 0u; probe < hb_f32_hash_slots; ++probe) {
        uint4 entry = registers[slot];
        if (entry.w == 0u) break;
        if (all(key == entry.xyz))
            return entry.w - 1u;
        slot = (slot + 1u) & (hb_f32_hash_slots - 1u);
    }

    return hb_f32_supported(key) ? hb_f32_certified(key, palette, count)
                                : 256u;
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_cache_srgb(device const packed_uint3 *source [[buffer(0)]],
    device atomic_uint *result [[buffer(4)]],
    device const packed_uint3 *palette [[buffer(5)]],
    device const uint4 *registers [[buffer(6)]],
    constant ApplyCache &p [[buffer(7)]],
    device const packed_uint3 *samples [[buffer(10)]],
    device atomic_uint *raw_slots [[buffer(11)]],
    device uint4 *raw_registers [[buffer(12)]],
    uint tid [[thread_position_in_grid]])
{
    if (tid >= hb_f32_hash_slots ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u ||
        (p.exact_limit != 0u &&
         atomic_load_explicit(result, memory_order_relaxed) > p.exact_limit))
        return;
    uint ordinal = atomic_load_explicit(raw_slots + tid, memory_order_relaxed);
    if (ordinal == 0u) return;

    uint count = atomic_load_explicit(result + 2u, memory_order_relaxed);
    if (count == 0u)
        count = atomic_load_explicit(result, memory_order_relaxed);
    uint3 gamma = uint3(samples[ordinal - 1u]);
    uint winner = hb_f32_register(gamma, registers, palette, count);
    if (winner == 256u) {
        atomic_store_explicit(result + 1u, 7u, memory_order_relaxed);
        return;
    }
    uint pixel = hb_f32_sample_pixel(p.width, p.stride, p.columns,
                                      ordinal - 1u);
    uint3 raw = uint3(source[pixel]);
    raw_registers[tid] = uint4(raw, winner + 1u);
}

static uint
hb_f32_pixel_register(uint3 key, device const uint4 *registers,
    device const uint4 *raw_registers, device const packed_uint3 *palette,
    uint count, device const float4 *table, constant srgb_repair_entry *exact,
    constant ApplyCache &p, device atomic_uint *repair)
{
    if (p.linear) {
        uint slot = hb_f32_hash(key);
        for (uint i = 0u; i < hb_f32_raw_probes; ++i) {
            uint4 entry = raw_registers[slot];
            if (entry.w == 0u) break;
            if (all(key == entry.xyz))
                return entry.w - 1u;
            slot = (slot + 1u) & (hb_f32_hash_slots - 1u);
        }
        bool uncertain;
        key = hb_f32_srgb(key, table, exact, p.srgb_first, p.srgb_entries,
                          repair, uncertain);
        if (uncertain) return 257u;
    }
    return hb_f32_register(key, registers, palette, count);
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_apply(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *result [[buffer(4)]],
    device const packed_uint3 *palette [[buffer(5)]],
    device const uint4 *registers [[buffer(6)]],
    constant ApplyCache &p [[buffer(7)]],
    device uchar *indexes [[buffer(8)]],
    device const uint4 *raw_registers [[buffer(12)]],
    device const float4 *table [[buffer(13)]],
    constant srgb_repair_entry *exact [[buffer(14)]],
    device atomic_uint *repair [[buffer(15)]],
    uint tid [[thread_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]])
{
    uint count = 0u;
    if (lane == 0u &&
        atomic_load_explicit(result + 1u, memory_order_relaxed) == 0u &&
        (p.exact_limit == 0u ||
         atomic_load_explicit(result, memory_order_relaxed) <=
            p.exact_limit)) {
        count = atomic_load_explicit(result + 2u, memory_order_relaxed);
        if (count == 0u)
            count = atomic_load_explicit(result, memory_order_relaxed);
    }
    count = simd_broadcast_first(count);
    uint first = tid * 4u;
    if (first >= p.pixels || count == 0u)
        return;

    /* A lane handles four adjacent pixels. Reuse the exact lookup when
     * a run keeps the same source bits, and write full groups together. */
    uint3 key = hb_f32_read(source, decode, p.byte_input, first);
    uint winner = hb_f32_pixel_register(key, registers, raw_registers, palette,
                                        count, table, exact, p, repair);
    uint stop = min(4u, p.pixels - first);
    uchar4 output = uchar4(uchar(winner));
    uint reason = winner == 257u ? hb_f32_decline_srgb :
                  (winner >= count ? 7u : 0u);
    for (uint i = 1u; i < stop; ++i) {
        uint3 next = hb_f32_read(source, decode, p.byte_input, first + i);
        if (any(next != key)) {
            key = next;
            winner = hb_f32_pixel_register(key, registers, raw_registers,
                                           palette, count, table, exact, p,
                                           repair);
            if (winner >= count)
                reason |= winner == 257u ? hb_f32_decline_srgb : 7u;
        }
        output[i] = uchar(winner);
    }
    if (reason) {
        // Keep the apply status separate so late lanes still report misses.
        device atomic_uint *failure = p.linear ? repair : result + 1u;
        atomic_fetch_or_explicit(failure, reason, memory_order_relaxed);
    } else if (stop == 4u) {
        ((device uchar4 *)indexes)[tid] = output;
    } else {
        for (uint i = 0u; i < stop; ++i)
            indexes[first + i] = output[i];
    }
}

/* Diffusion reads neighbors from working RGB. Exact-palette frames retain
 * their direct input and skip this materialization. */
/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void resident_fp32_diffusion_source(
    device const uchar *source [[buffer(0)]],
    constant float *decode [[buffer(1)]],
    device atomic_uint *result [[buffer(4)]],
    constant ApplyCache &p [[buffer(7)]],
    device packed_float3 *gamma [[buffer(8)]],
    device const float4 *table [[buffer(13)]],
    constant srgb_repair_entry *exact [[buffer(14)]],
    device atomic_uint *repair [[buffer(15)]],
    uint i [[thread_position_in_grid]])
{
    if (i >= p.pixels ||
        atomic_load_explicit(result, memory_order_relaxed) <= p.exact_limit ||
        atomic_load_explicit(result + 1u, memory_order_relaxed))
        return;
    uint3 key = hb_f32_read(source, decode, p.byte_input, i);
    if (p.linear) {
        bool uncertain;
        key = hb_f32_srgb(key, table, exact, p.srgb_first, p.srgb_entries,
                          repair, uncertain);
        if (uncertain)
            atomic_fetch_or_explicit(repair, hb_f32_decline_srgb,
                                     memory_order_relaxed);
    }
    gamma[i] = as_type<float3>(key);
}
