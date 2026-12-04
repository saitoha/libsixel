/* SPDX-License-Identifier: MIT */
#include <metal_stdlib>
using namespace metal;

constant uint hb_f32_hash_slots = 1024u;
constant uint hb_f32_bins = 256u;

struct hb_f32_params {
    uint width, stride, columns, samples, pixels, limit, byte_input;
    uint split;
};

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

static bool
hb_f32_less(uint3 a, uint3 b)
{
    if (a.x != b.x) return a.x < b.x;
    if (a.y != b.y) return a.y < b.y;
    return a.z < b.z;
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
    uint row = tid / p.columns;
    uint col = tid % p.columns;
    uint index = (row * p.width + col) * p.stride;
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
    if (tid >= count || count > p.limit ||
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
        atomic_load_explicit(result, memory_order_relaxed) <= p.limit)
        return;
    uint row = tid / p.columns;
    uint col = tid % p.columns;
    uint3 key = hb_f32_read(source, decode, p.byte_input,
                           (row * p.width + col) * p.stride);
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

static ulong
hb_f32_sse(hb_f32_moment m)
{
    ulong result = 0u;
    for (uint i = 0u; i < 3u; ++i) {
        ulong a = ulong(abs(m.sum[i]));
        ulong bias = hb_f32_square_q32(a) / m.weight;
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
hb_f32_mean(ulong sum, uint population)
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
    // The CPU's positive weighted accumulation and two divisions cost
    // fewer than 264 binary64 unit roundoffs relative to the mean. A
    // float significand is below 2^24, so 2^-19 bounds twice that
    // error at the halfway boundary in significand units.
    if (max(twice, divisor) - min(twice, divisor) <= (divisor >> 19u) + 1u)
        return 0xffffffffu;
    quotient += ulong(twice > divisor);
    return (uint(exponent + 126) << 23u) + uint(quotient);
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
    uint tid [[thread_index_in_threadgroup]])
{
    uint count = atomic_load_explicit(result, memory_order_relaxed);
    if (!p.split || count <= p.limit || count > hb_f32_bins ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
        return;
    threadgroup long3 points[hb_f32_bins];
    threadgroup uint counts[hb_f32_bins];
    threadgroup uint lookup[hb_f32_bins];
    threadgroup uint sorted[hb_f32_bins];
    threadgroup hb_f32_box boxes[hb_f32_bins];
    threadgroup hb_f32_prefix prefix[hb_f32_bins];
    threadgroup uint chosen;
    threadgroup uint axis;
    threadgroup atomic_uint truncated;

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

    for (uint n = 1u; n < p.limit; ++n) {
        if (tid == 0u) {
            chosen = 0xffffffffu;
            for (uint i = 0u; i < n; ++i) {
                if (boxes[i].size > 1u && (chosen == 0xffffffffu ||
                        boxes[i].score > boxes[chosen].score))
                    chosen = i;
            }
            hb_f32_box box = boxes[chosen];
            for (uint i = 0u; i < n; ++i) {
                if (i != chosen && boxes[i].size > 1u &&
                    box.score - boxes[i].score <= box.bound + boxes[i].bound)
                    atomic_store_explicit(result + 1u, 3u,
                                          memory_order_relaxed);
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
        if (tid < box.size) {
            uint index = lookup[box.start + tid];
            long3 v = points[index];
            uint rank = 0u;
            for (uint i = 0u; i < box.size; ++i)
                rank += hb_f32_axis_less(points[lookup[box.start + i]], v,
                                         axis);
            sorted[rank] = index;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (tid < box.size) {
            uint index = sorted[tid];
            hb_f32_moment zero = {long3(0), ulong3(0), 0u};
            lookup[box.start + tid] = index;
            prefix[tid] = hb_f32_pack(hb_f32_add(zero,
                (points[index] - points[sorted[0]]) >> 8u, counts[index]));
        }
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
        ulong bound = hb_f32_bound(total.weight,
            atomic_load_explicit(&truncated, memory_order_relaxed) != 0u);
        ulong l = 0u;
        ulong r = 0u;
        if (tid + 1u < box.size) {
            hb_f32_moment left = hb_f32_unpack(prefix[tid]);
            hb_f32_moment right = { total.sum - left.sum,
                total.square - left.square, total.weight - left.weight };
            l = hb_f32_sse(left);
            r = hb_f32_sse(right);
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        // Reuse the scan's storage after all lanes have loaded their moments.
        if (tid + 1u < box.size) {
            prefix[tid].qx = l;
            prefix[tid].qy = r;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (tid == 0u) {
            ulong best = ~0ul;
            ulong second = ~0ul;
            uint cut = 0u;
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
            if (second - best <= 2u * bound)
                atomic_store_explicit(result + 1u, 4u, memory_order_relaxed);
            boxes[chosen] = {box.start, cut, prefix[cut - 1u].qx, bound};
            boxes[n] = {box.start + cut, box.size - cut,
                        prefix[cut - 1u].qy, bound};
        }
        threadgroup_barrier(mem_flags::mem_threadgroup |
                            mem_flags::mem_device);
        if (atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
            return;
    }

    if (tid < p.limit) {
        hb_f32_box box = boxes[tid];
        uint rank = 0u;
        for (uint j = 0u; j < p.limit; ++j) {
            if (tid == j) continue;
            ulong a = box.score;
            ulong b = boxes[j].score;
            if (max(a, b) - min(a, b) <= box.bound + boxes[j].bound) {
                atomic_store_explicit(result + 1u, 5u, memory_order_relaxed);
                return;
            }
            rank += b > a;
        }
        ulong3 sum = ulong3(0);
        uint weight = 0u;
        for (uint j = box.start; j < box.start + box.size; ++j) {
            uint index = lookup[j];
            sum += ulong3(points[index]) * ulong(counts[index]);
            weight += counts[index];
        }
        uint3 value;
        for (uint k = 0u; k < 3u; ++k)
            value[k] = hb_f32_mean(sum[k], weight);
        if (any(value == 0xffffffffu)) {
            atomic_store_explicit(result + 1u, 6u, memory_order_relaxed);
            return;
        }
        palette[rank] = packed_uint3(value);
    }
    if (tid == 0u)
        atomic_store_explicit(result + 2u, p.limit, memory_order_relaxed);
}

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
    constant hb_f32_params &p [[buffer(7)]],
    uint tid [[thread_position_in_grid]])
{
    uint colors = atomic_load_explicit(result + 2u, memory_order_relaxed);
    if (colors == 0u ||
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
heckbert_f32_apply(device const uchar *source [[buffer(0)]],
    constant const float *decode [[buffer(1)]],
    device atomic_uint *result [[buffer(4)]],
    device const packed_uint3 *palette [[buffer(5)]],
    device const uint4 *registers [[buffer(6)]],
    constant hb_f32_params &p [[buffer(7)]],
    device uchar *indexes [[buffer(8)]],
    uint tid [[thread_position_in_grid]],
    uint lane [[thread_index_in_simdgroup]])
{
    uint count = 0u;
    if (lane == 0u &&
        atomic_load_explicit(result + 1u, memory_order_relaxed) == 0u) {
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
    uint winner = hb_f32_register(key, registers, palette, count);
    uint stop = min(4u, p.pixels - first);
    uchar4 output = uchar4(uchar(winner));
    bool uncertain = winner == 256u;
    for (uint i = 1u; i < stop; ++i) {
        uint3 next = hb_f32_read(source, decode, p.byte_input, first + i);
        if (any(next != key)) {
            key = next;
            winner = hb_f32_register(key, registers, palette, count);
            uncertain = uncertain || winner == 256u;
        }
        output[i] = uchar(winner);
    }
    if (uncertain) {
        atomic_store_explicit(result + 1u, 7u, memory_order_relaxed);
    } else if (stop == 4u) {
        ((device uchar4 *)indexes)[tid] = output;
    } else {
        for (uint i = 0u; i < stop; ++i)
            indexes[first + i] = output[i];
    }
}
