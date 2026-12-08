/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

constant uint hb_f32_bins = 256u;

struct hb_f32_params {
    uint width, stride, columns, samples, pixels, limit, byte_input;
    uint split, linear, srgb_first, srgb_entries, publish_count, average_colors;
    uint target, ward, lloyd, representative;
};

struct HBWardStats {
    ulong4 weighted, distinct, low, high, support;
};

struct HBWardWork {
    ulong4 points[256];
    HBWardStats clusters[256];
};

static HBWardStats hb_ward_empty()
{
    return {ulong4(0), ulong4(0), ulong4(~0ul), ulong4(0), ulong4(0)};
}

static HBWardStats hb_ward_add(HBWardStats a, ulong4 point)
{
    a.weighted += ulong4(point.xyz * point.w, point.w);
    a.distinct += ulong4(point.xyz, 1ul);
    a.low = min(a.low, point);
    a.high = max(a.high, point);
    a.support |= point;
    return a;
}

static bool
hb_f32_less(uint3 a, uint3 b)
{
    if (a.x != b.x) return a.x < b.x;
    if (a.y != b.y) return a.y < b.y;
    return a.z < b.z;
}

static uint
hb_f32_sample_pixel(constant hb_f32_params &p, uint sample)
{
    return hb_f32_sample_pixel(p.width, p.stride, p.columns, sample);
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_sample_srgb(device const packed_uint3 *source [[buffer(0)]],
    device atomic_uint *result [[buffer(4)]],
    constant hb_f32_params &p [[buffer(7)]],
    device packed_uint3 *samples [[buffer(10)]],
    device atomic_uint *raw_slots [[buffer(11)]],
    device const float4 *table [[buffer(13)]],
    constant srgb_repair_entry *exact [[buffer(14)]],
    device atomic_uint *repair [[buffer(15)]],
    uint tid [[thread_position_in_grid]])
{
    if (tid >= p.samples) return;
    uint3 raw = uint3(source[hb_f32_sample_pixel(p, tid)]);
    bool uncertain;
    uint3 gamma = hb_f32_srgb(raw, table, exact, p.srgb_first, p.srgb_entries,
                             repair, uncertain);
    samples[tid] = packed_uint3(gamma);
    if (uncertain) {
        atomic_store_explicit(result + 1u, hb_f32_decline_srgb,
                              memory_order_relaxed);
        return;
    }
    // Store an ordinal so collisions compare all three original words.
    // The bounded table is optional. A missing entry converts on demand.
    uint slot = hb_f32_hash(raw);
    for (uint i = 0u; i < hb_f32_raw_probes; ++i) {
        uint previous = atomic_load_explicit(raw_slots + slot,
                                             memory_order_relaxed);
        if (previous == 0u &&
            atomic_compare_exchange_weak_explicit(raw_slots + slot, &previous,
                tid + 1u, memory_order_relaxed, memory_order_relaxed))
            return;
        if (previous == 0u)
            continue;
        if (all(raw == uint3(source[hb_f32_sample_pixel(p, previous - 1u)])))
            return;
        slot = (slot + 1u) & (hb_f32_hash_slots - 1u);
    }
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_collect(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *slots [[buffer(2)]],
    device uint *occupied [[buffer(3)]],
    device atomic_uint *result [[buffer(4)]],
    constant hb_f32_params &p [[buffer(7)]],
    uint tid [[thread_position_in_grid]])
{
    if (tid >= p.samples ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
        return;
    // Hash and count the rounded gamma tuple, including raw aliases.
    uint index = p.linear ? tid : hb_f32_sample_pixel(p, tid);
    uint3 key = hb_f32_read(source, decode, p.byte_input, index);
    if (!hb_f32_supported(key)) {
        atomic_store_explicit(result + 1u, 1u, memory_order_relaxed);
        return;
    }
    uint slot = hb_f32_hash(key);
    for (uint probe = 0u; probe < hb_f32_hash_slots; ++probe) {
        uint previous = atomic_load_explicit(slots + slot,
                                             memory_order_relaxed);
        if (previous == 0u) {
            if (atomic_compare_exchange_weak_explicit(slots + slot,
                    &previous, index + 1u, memory_order_relaxed,
                    memory_order_relaxed)) {
                uint out = atomic_fetch_add_explicit(result, 1u,
                                                     memory_order_relaxed);
                if (out < (p.split ? hb_f32_bins : p.limit))
                    occupied[out] = slot;
                else
                    atomic_store_explicit(result + 1u, 1u,
                                          memory_order_relaxed);
                return;
            }
            if (previous == 0u)
                continue;
        }
        if (all(key == hb_f32_read(source, decode, p.byte_input,
                                  previous - 1u)))
            return;
        slot = (slot + 1u) & (hb_f32_hash_slots - 1u);
    }
    atomic_store_explicit(result + 1u, 1u, memory_order_relaxed);
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_palette(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *slots [[buffer(2)]],
    device const uint *occupied [[buffer(3)]],
    device atomic_uint *result [[buffer(4)]],
    device packed_uint3 *palette [[buffer(5)]],
    device uint4 *registers [[buffer(6)]],
    constant hb_f32_params &p [[buffer(7)]],
    uint tid [[thread_position_in_grid]])
{
    uint count = atomic_load_explicit(result, memory_order_relaxed);
    if (tid >= count || count > (p.ward ? p.target : p.limit) ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
        return;
    uint slot = occupied[tid];
    uint index = atomic_load_explicit(slots + slot, memory_order_relaxed);
    uint3 key = hb_f32_read(source, decode, p.byte_input, index - 1u);
    uint rank = 0u;
    for (uint i = 0u; i < count; ++i) {
        uint entry = atomic_load_explicit(slots + occupied[i],
                                          memory_order_relaxed);
        rank += hb_f32_less(hb_f32_read(source, decode, p.byte_input,
                                       entry - 1u), key);
    }
    if (tid == 0u && p.publish_count)
        atomic_store_explicit(result + 2u, count, memory_order_relaxed);
    // The CPU's few-colors path publishes the sampled tuples in this order.
    palette[rank] = packed_uint3(key);
    registers[slot] = uint4(key, rank + 1u);
}

/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_weights(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *slots [[buffer(2)]],
    device atomic_uint *result [[buffer(4)]],
    constant hb_f32_params &p [[buffer(7)]],
    device atomic_uint *weights [[buffer(9)]],
    uint tid [[thread_position_in_grid]])
{
    if (tid >= p.samples || !p.split ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u ||
        atomic_load_explicit(result, memory_order_relaxed) <=
            (p.ward ? p.target : p.limit))
        return;
    uint index = p.linear ? tid : hb_f32_sample_pixel(p, tid);
    uint3 key = hb_f32_read(source, decode, p.byte_input, index);
    uint slot = hb_f32_hash(key);
    for (uint probe = 0u; probe < hb_f32_hash_slots; ++probe) {
        uint index = atomic_load_explicit(slots + slot, memory_order_relaxed);
        if (index == 0u) break;
        if (all(key == hb_f32_read(source, decode, p.byte_input, index - 1u))) {
            atomic_fetch_add_explicit(weights + slot, 1u,
                                      memory_order_relaxed);
            return;
        }
        slot = (slot + 1u) & (hb_f32_hash_slots - 1u);
    }
    atomic_store_explicit(result + 1u, 1u, memory_order_relaxed);
}

struct hb_f32_moment {
    long3 sum;
    ulong3 square;
    uint weight;
};

struct hb_f32_box {
    uint start, size;
    ulong score, bound;
};

/* Signed sums fit below 2^48 even with 65536 samples: a left or
 * right child omits at least one sample, and the full box contains its
 * own zero-valued origin. That bound keeps the shifted square in ulong. */
static ulong
hb_f32_square_q32(ulong x)
{
    ulong hi = x >> 32u;
    ulong lo = x & 0xfffffffful;
    return (hi * hi << 32u) + (hi * lo << 1u) + (lo * lo >> 32u);
}

static hb_f32_moment
hb_f32_add(hb_f32_moment m, long3 delta, uint weight)
{
    m.sum += delta * long(weight);
    for (uint i = 0u; i < 3u; ++i) {
        ulong a = ulong(abs(delta[i]));
        m.square[i] += hb_f32_square_q32(a) * ulong(weight);
    }
    m.weight += weight;
    return m;
}

/* Each quotient digit is at most 65535. A binary32 reciprocal
 * estimates it to within one integer; the residual makes it exact. */
static uint
hb_f32_div_digit(uint value, uint weight, float inverse)
{
    uint digit = min(uint(float(value) * inverse), 65535u);
    uint product = digit * weight;
    if (product > value)
        return digit - 1u;
    return digit + uint(value - product >= weight);
}

/* A child has at most 65536 samples. Carry each remainder into the
 * next 16-bit digit so every intermediate dividend fits in uint. */
static ulong
hb_f32_div_small(ulong square, uint weight, float inverse)
{
    uint head = uint(square >> 32u);
    uint qhead = hb_f32_div_digit(head, weight, inverse);
    uint middle = ((head - qhead * weight) << 16u) |
        (uint(square) >> 16u);
    uint qmiddle = hb_f32_div_digit(middle, weight, inverse);
    uint tail = ((middle - qmiddle * weight) << 16u) |
        (uint(square) & 0xffffu);
    return (ulong(qhead) << 32u) | (ulong(qmiddle) << 16u) |
        ulong(hb_f32_div_digit(tail, weight, inverse));
}

static ulong
hb_f32_sse(hb_f32_moment m, bool small_box)
{
    ulong result = 0u;
    float inverse = small_box ? 1.0f / float(m.weight) : 0.0f;
    for (uint i = 0u; i < 3u; ++i) {
        ulong a = ulong(abs(m.sum[i]));
        ulong square = hb_f32_square_q32(a);
        ulong bias = small_box ? hb_f32_div_small(square, m.weight, inverse) :
                                 square / m.weight;
        result += m.square[i] - min(m.square[i], bias);
    }
    return result;
}

static bool
hb_f32_axis_less(long3 a, long3 b, uint axis)
{
    if (a[axis] != b[axis]) return a[axis] < b[axis];
    if (a.x != b.x) return a.x < b.x;
    if (a.y != b.y) return a.y < b.y;
    return a.z < b.z;
}

struct hb_f32_prefix {
    long sx, sy, sz;
    ulong qx, qy, qz;
    uint weight;
};

static hb_f32_moment
hb_f32_unpack(hb_f32_prefix p)
{
    return {long3(p.sx, p.sy, p.sz), ulong3(p.qx, p.qy, p.qz), p.weight};
}

static hb_f32_prefix
hb_f32_pack(hb_f32_moment m)
{
    return {m.sum.x, m.sum.y, m.sum.z, m.square.x, m.square.y, m.square.z,
        m.weight};
}

/* Q32 deltas have magnitude at most 2^32. With at most 65536 samples,
 * the weighted sums and shifted squares have magnitude at most 2^48.
 * Across 32 lanes the low 27-bit parts fit in uint and the signed high
 * parts fit in int. Recombining the two prefixes propagates carries. */
static ulong3
hb_f32_simd_scan(long3 value)
{
    const long mask = (1l << 27u) - 1l;
    uint3 low = simd_prefix_inclusive_sum(uint3(value & mask));
    int3 high = simd_prefix_inclusive_sum(int3(value >> 27u));
    return ulong3(low) + (as_type<ulong3>(long3(high)) << 27u);
}

static ulong3
hb_f32_simd_read(ulong3 value, ushort lane)
{
    uint3 low = simd_shuffle(uint3(value), lane);
    uint3 high = simd_shuffle(uint3(value >> 32u), lane);
    return ulong3(low) | (ulong3(high) << 32u);
}

/* Compare the unsigned high and low words in lexicographic order. */
static ulong
hb_f32_simd_min(ulong value)
{
    uint high = uint(value >> 32u);
    uint best_high = simd_min(high);
    uint best_low = simd_min(high == best_high ? uint(value) : ~0u);
    return (ulong(best_high) << 32u) | ulong(best_low);
}

static hb_f32_moment
hb_f32_right(hb_f32_moment total, hb_f32_moment left)
{
    return {total.sum - left.sum, total.square - left.square,
        total.weight - left.weight};
}

/* Bound the CPU's normalized binary64 score in units of 2^-32.
 * A 256-term binary64 sum has error below 2^-44 times the sum of
 * magnitudes. Even after cancellation and propagation through the
 * squared-sum term this costs less than one unit per sample. Flooring
 * a square costs at most one unit per occurrence and the division at
 * most one unit per channel. Truncating a Q40 delta adds at most one
 * unit to its magnitude error and two to its square, per occurrence.
 * The bias term is Lipschitz with slope at most two over these means.
 * Right-child moments share the parent's bound because they subtract
 * its prefix. Do not resolve an ordering with intersecting bounds. */
static ulong
hb_f32_bound(uint population, bool truncated)
{
    return (truncated ? 32u : 8u) * ulong(population) + 32u;
}

static uint
hb_f32_mean(ulong sum, uint population, bool unweighted)
{
    if (sum == 0u) return 0u;
    ulong divisor = ulong(population);
    int exponent = int(clz(divisor)) - int(clz(sum));
    if (exponent < 0 ? (sum << uint(-exponent)) < divisor :
                       sum < (divisor << uint(exponent)))
        --exponent;
    int shift = exponent - 23;
    exponent -= 40;
    if (shift > 0)
        divisor <<= uint(shift);
    else
        sum <<= uint(-shift);
    ulong quotient = sum / divisor;
    ulong remainder = sum - quotient * divisor;
    ulong twice = remainder * 2ul;
    // The caller can prove that binary64 gives the same side of the
    // binary32 midpoint, including ties.
    if (unweighted) {
        quotient += ulong(twice > divisor ||
                          (twice == divisor && (quotient & 1ul)));
        return (uint(exponent + 126) << 23u) + uint(quotient);
    }
    // The CPU's positive weighted accumulation and two divisions cost
    // fewer than 264 binary64 unit roundoffs relative to the mean. A
    // float significand is below 2^24, so 2^-19 bounds twice that
    // error at the halfway boundary in significand units.
    if (max(twice, divisor) - min(twice, divisor) <= (divisor >> 19u) + 1u)
        return 0xffffffffu;
    quotient += ulong(twice > divisor);
    return (uint(exponent + 126) << 23u) + uint(quotient);
}

template <uint Capacity>
struct HBSplitScratch {
    long3 points[Capacity];
    uint counts[Capacity], lookup[Capacity], sorted[Capacity];
    hb_f32_box boxes[Capacity];
    hb_f32_prefix prefix[Capacity];
    uint chosen, axis;
    atomic_uint truncated;
};

template <uint Capacity>
static void
hb_f32_split(device const uchar *source, constant const float *decode,
    device atomic_uint *slots, device const uint *occupied,
    device atomic_uint *result, device packed_uint3 *palette,
    constant hb_f32_params &p, device atomic_uint *weights,
    device ulong4 *ward_buffer, threadgroup HBSplitScratch<Capacity> &scratch,
    uint tid, uint simd_width)
{
    uint count = atomic_load_explicit(result, memory_order_relaxed);
    if ((Capacity == 32u && count > 32u) ||
        (Capacity != 32u && p.ward && count <= 32u))
        return;
    uint limit = min(count, p.limit);
    bool all_leaves = p.ward && limit == count;
    if (!p.split || count <= (p.ward ? p.target : p.limit) ||
        count > hb_f32_bins ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
        return;
    threadgroup long3 *points = scratch.points;
    threadgroup uint *counts = scratch.counts;
    threadgroup uint *lookup = scratch.lookup;
    threadgroup uint *sorted = scratch.sorted;
    threadgroup hb_f32_box *boxes = scratch.boxes;
    threadgroup hb_f32_prefix *prefix = scratch.prefix;
    threadgroup uint &chosen = scratch.chosen;
    threadgroup uint &axis = scratch.axis;
    threadgroup atomic_uint &truncated = scratch.truncated;

    if (tid == 0u)
        atomic_store_explicit(&truncated, 0u, memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (tid < count) {
        uint slot = occupied[tid];
        uint index = atomic_load_explicit(slots + slot, memory_order_relaxed);
        uint3 key = hb_f32_read(source, decode, p.byte_input, index - 1u);
        // Test the bits before a floating-point operation can flush a
        // subnormal source to zero. Such a value cannot enter Q40.
        if (any((key != 0u) & (key < 0x2b800000u)))
            atomic_store_explicit(result + 1u, 2u, memory_order_relaxed);
        float3 scaled = as_type<float3>(key) * 0x1p40f;
        points[tid] = long3(scaled);
        counts[tid] = atomic_load_explicit(weights + slot,
                                           memory_order_relaxed);
        lookup[tid] = tid;
        if (any(float3(points[tid]) != scaled))
            atomic_store_explicit(result + 1u, 2u, memory_order_relaxed);
        if (any((points[tid] & 255l) != 0l))
            atomic_store_explicit(&truncated, 1u, memory_order_relaxed);
    }
    if (tid == 0u)
        boxes[0] = {0u, count, 0u, 0u};
    threadgroup_barrier(mem_flags::mem_threadgroup | mem_flags::mem_device);
    if (atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
        return;

    for (uint n = 1u; n < limit; ++n) {
        if (tid == 0u) {
            chosen = 0xffffffffu;
            for (uint i = 0u; i < n; ++i) {
                if (boxes[i].size < 2u)
                    continue;
                // When all leaves survive, independent boxes can be split in
                // any order. Their final register order still follows start.
                if (all_leaves) {
                    chosen = i;
                    break;
                }
                if (chosen == 0xffffffffu || boxes[i].score > boxes[chosen].score)
                    chosen = i;
            }
            hb_f32_box box = boxes[chosen];
            if (!all_leaves) {
                for (uint i = 0u; i < n; ++i) {
                    if (i != chosen && boxes[i].size > 1u &&
                            box.score - boxes[i].score <= box.bound + boxes[i].bound)
                        atomic_store_explicit(result + 1u, 3u, memory_order_relaxed);
                }
            }
            long3 low = points[lookup[box.start]];
            long3 high = low;
            for (uint i = 1u; i < box.size; ++i) {
                long3 v = points[lookup[box.start + i]];
                low = min(low, v);
                high = max(high, v);
            }
            long3 spread = high - low;
            axis = 0u;
            if (spread[1] > spread[axis]) axis = 1u;
            if (spread[2] > spread[axis]) axis = 2u;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup |
                            mem_flags::mem_device);
        if (atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
            return;

        hb_f32_box box = boxes[chosen];
        if (p.ward && box.size == 2u) {
            // A two-color box has one possible cut. Its singleton children
            // have exact zero SSE and need neither a scan nor division.
            if (tid == 0u) {
                uint left = lookup[box.start], right = lookup[box.start + 1u];
                if (hb_f32_axis_less(points[right], points[left], axis)) {
                    lookup[box.start] = right;
                    lookup[box.start + 1u] = left;
                }
                boxes[chosen] = {box.start, 1u, 0ul, 0ul};
                boxes[n] = {box.start + 1u, 1u, 0ul, 0ul};
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
            continue;
        }
        bool simd_box = box.size <= simd_width && simd_width <= 32u;
        if (tid < box.size) {
            uint index = lookup[box.start + tid];
            long3 v = points[index];
            uint rank = 0u;
            for (uint i = 0u; i < box.size; ++i)
                rank += hb_f32_axis_less(points[lookup[box.start + i]], v,
                                         axis);
            sorted[rank] = index;
        }
        if (simd_box) {
            // All sorted entries in a small box belong to the first group.
            if (tid < simd_width)
                simdgroup_barrier(mem_flags::mem_threadgroup);
        } else {
            threadgroup_barrier(mem_flags::mem_threadgroup);
        }
        uint population = 0u;
        uint cut = 0u;
        ulong best = ~0ul, second = ~0ul;
        ulong2 child_scores = ulong2(0);
        hb_f32_moment moment = {long3(0), ulong3(0), 0u};
        if (tid < box.size) {
            uint index = sorted[tid];
            lookup[box.start + tid] = index;
            moment = hb_f32_add(moment,
                (points[index] - points[sorted[0]]) >> 8u, counts[index]);
        }
        if (simd_box) {
            // Run the collectives with every lane of the first SIMD group.
            // Lanes beyond the box contribute zero to the exact prefix.
            if (tid < simd_width) {
                ushort last = ushort(box.size - 1u);
                ulong3 sum = hb_f32_simd_scan(moment.sum);
                ulong3 square = hb_f32_simd_scan(long3(moment.square));
                uint weight = simd_prefix_inclusive_sum(moment.weight);
                moment = {as_type<long3>(sum), square, weight};
                hb_f32_moment total = {
                    as_type<long3>(hb_f32_simd_read(sum, last)),
                    hb_f32_simd_read(square, last),
                    simd_shuffle(weight, last)
                };
                population = total.weight;
                bool active = tid + 1u < box.size;
                ulong2 scores = ulong2(0);
                if (active) {
                    scores.x = hb_f32_sse(moment, true);
                    scores.y = hb_f32_sse(hb_f32_right(total, moment), true);
                }
                ulong score = active ? scores.x + scores.y : ~0ul;
                best = hb_f32_simd_min(score);
                uint winner = simd_min(active && score == best ? tid : ~0u);
                second = hb_f32_simd_min(tid == winner ? ~0ul : score);
                // Keep the earliest cut on a tie, as in the wide scan.
                cut = winner + 1u;
                uint2 low = simd_shuffle(uint2(scores), ushort(winner));
                uint2 high = simd_shuffle(uint2(scores >> 32u),
                                          ushort(winner));
                child_scores = ulong2(low) | (ulong2(high) << 32u);
            }
        } else {
            if (tid < box.size)
                prefix[tid] = hb_f32_pack(moment);
            threadgroup_barrier(mem_flags::mem_threadgroup);
            for (uint step = 1u; step < box.size; step <<= 1u) {
                hb_f32_prefix previous;
                if (tid < box.size && tid >= step)
                    previous = prefix[tid - step];
                threadgroup_barrier(mem_flags::mem_threadgroup);
                if (tid < box.size && tid >= step) {
                    hb_f32_moment v = hb_f32_unpack(prefix[tid]);
                    hb_f32_moment before = hb_f32_unpack(previous);
                    v.sum += before.sum;
                    v.square += before.square;
                    v.weight += before.weight;
                    prefix[tid] = hb_f32_pack(v);
                }
                threadgroup_barrier(mem_flags::mem_threadgroup);
            }
            hb_f32_moment total = hb_f32_unpack(prefix[box.size - 1u]);
            population = total.weight;
            ulong l = 0u;
            ulong r = 0u;
            if (tid + 1u < box.size) {
                hb_f32_moment left = hb_f32_unpack(prefix[tid]);
                l = hb_f32_sse(left, false);
                r = hb_f32_sse(hb_f32_right(total, left), false);
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
            // Reuse storage after every lane has loaded its moments.
            if (tid + 1u < box.size) {
                prefix[tid].qx = l;
                prefix[tid].qy = r;
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
            if (tid == 0u) {
                for (uint i = 0u; i + 1u < box.size; ++i) {
                    ulong score = prefix[i].qx + prefix[i].qy;
                    if (score < best) {
                        second = best;
                        best = score;
                        cut = i + 1u;
                    } else {
                        second = min(second, score);
                    }
                }
                child_scores = ulong2(prefix[cut - 1u].qx,
                                      prefix[cut - 1u].qy);
            }
        }
        if (tid == 0u) {
            ulong bound = hb_f32_bound(population,
                atomic_load_explicit(&truncated, memory_order_relaxed) != 0u);
            if (second - best <= 2u * bound)
                atomic_store_explicit(result + 1u, 4u, memory_order_relaxed);
            boxes[chosen] = {box.start, cut, child_scores.x, bound};
            boxes[n] = {box.start + cut, box.size - cut,
                        child_scores.y, bound};
        }
        threadgroup_barrier(mem_flags::mem_threadgroup |
                            mem_flags::mem_device);
        if (atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
            return;
    }

    device HBWardWork *ward = (device HBWardWork *)ward_buffer;
    if (p.ward && tid < count)
        ward->points[tid] = ulong4(ulong3(points[tid]), ulong(counts[tid]));
    if (tid < limit) {
        hb_f32_box box = boxes[tid];
        uint rank = all_leaves ? box.start : 0u;
        for (uint j = 0u; !all_leaves && j < limit; ++j) {
            if (tid == j) continue;
            ulong a = box.score;
            ulong b = boxes[j].score;
            if (p.ward && box.size == 1u && boxes[j].size == 1u) {
                rank += boxes[j].start < box.start;
                continue;
            }
            if (max(a, b) - min(a, b) <= box.bound + boxes[j].bound) {
                atomic_store_explicit(result + 1u, 5u, memory_order_relaxed);
                return;
            }
            rank += b > a;
        }
        if (p.ward) {
            HBWardStats stats = hb_ward_empty();
            for (uint j = box.start; j < box.start + box.size; ++j) {
                uint index = lookup[j];
                stats = hb_ward_add(stats,
                                    ulong4(ulong3(points[index]),
                                           counts[index]));
            }
            ward->clusters[rank] = stats;
        } else {
            ulong3 sum = ulong3(0);
            uint weight = 0u;
            for (uint j = box.start; j < box.start + box.size; ++j) {
                uint index = lookup[j];
                // The requested representative only changes the mean.
                uint mass = p.average_colors ? 1u : counts[index];
                sum += ulong3(points[index]) * ulong(mass);
                weight += mass;
            }
            uint3 value;
            for (uint k = 0u; k < 3u; ++k)
                value[k] = hb_f32_mean(sum[k], weight, p.average_colors != 0u);
            if (any(value == 0xffffffffu)) {
                atomic_store_explicit(result + 1u, 6u, memory_order_relaxed);
                return;
            }
            palette[rank] = packed_uint3(value);
        }
    }
    if (tid == 0u)
        atomic_store_explicit(result + 2u, limit, memory_order_relaxed);
}

/* All moment additions are integer, so a parallel prefix preserves
 * their exact order-independent values. Only box admission is serial. */
/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_split(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *slots [[buffer(2)]],
    device const uint *occupied [[buffer(3)]],
    device atomic_uint *result [[buffer(4)]],
    device packed_uint3 *palette [[buffer(5)]],
    constant hb_f32_params &p [[buffer(7)]],
    device atomic_uint *weights [[buffer(9)]],
    device ulong4 *ward_buffer [[buffer(16)]],
    uint tid [[thread_index_in_threadgroup]],
    uint simd_width [[threads_per_simdgroup]])
{
    threadgroup HBSplitScratch<256> scratch;
    hb_f32_split(source, decode, slots, occupied, result, palette, p, weights,
                 ward_buffer, scratch, tid, simd_width);
}

/* All moment additions are integer, so a parallel prefix preserves
 * their exact order-independent values. Only box admission is serial. */
/* Accel: HECKBERT-RESIDENT-FLOAT32 metal-fp32 */
kernel void
heckbert_f32_split_ward_small(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *slots [[buffer(2)]],
    device const uint *occupied [[buffer(3)]],
    device atomic_uint *result [[buffer(4)]],
    device packed_uint3 *palette [[buffer(5)]],
    constant hb_f32_params &p [[buffer(7)]],
    device atomic_uint *weights [[buffer(9)]],
    device ulong4 *ward_buffer [[buffer(16)]],
    uint tid [[thread_index_in_threadgroup]],
    uint simd_width [[threads_per_simdgroup]])
{
    threadgroup HBSplitScratch<32> scratch;
    hb_f32_split(source, decode, slots, occupied, result, palette, p, weights,
                 ward_buffer, scratch, tid, simd_width);
}
