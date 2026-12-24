/* SPDX-License-Identifier: MIT */
static float resident_cover_distance(float3 a, float3 b)
{
    float3 d = a - b;
    return dot(d, d);
}

struct ResidentCoverPair {
    float best, next;
    uint left, right;
};

static ResidentCoverPair resident_cover_reduce(ResidentCoverPair a,
                                               ResidentCoverPair b)
{
    if (a.best <= b.best) {
        a.next = min(a.next, b.best);
        return a;
    }
    b.next = min(b.next, a.best);
    return b;
}

struct ResidentCoverBin {
    atomic_uint sum[6];
    atomic_uint mass;
};

// The Heckbert route already has converted samples for linear input.
struct ResidentCoverGrid {
    uint width, stride, columns, samples, bytes, contiguous;
};

/* Accel: KMEANS-RESIDENT-COVER metal-fp32 */
kernel void resident_cover_hist_float32(
    device const uchar *input [[buffer(0)]],
    constant float *decode [[buffer(1)]],
    device ResidentCoverBin *hist [[buffer(2)]],
    device atomic_uint *failed [[buffer(3)]],
    constant ResidentCoverGrid &g [[buffer(4)]],
    uint i [[thread_position_in_grid]])
{
    if (i >= g.samples || atomic_load_explicit(failed, memory_order_relaxed))
        return;
    uint px = g.contiguous ? i :
        ((i / g.columns) * g.width + i % g.columns) * g.stride;
    float3 c;
    if (g.bytes != 0u) {
        uchar3 rgb = ((device const packed_uchar3 *)input)[px];
        c = float3(decode[rgb.x], decode[rgb.y], decode[rgb.z]);
    } else {
        c = ((device const packed_float3 *)input)[px];
    }
    if (!all(isfinite(c)) || any(c < 0.0f) || any(c > 1.0f)) {
        atomic_fetch_or_explicit(failed, 1u, memory_order_relaxed);
        return;
    }
    uint3 b = min(uint3(c * 16.0f), uint3(15));
    uint key = (b.x << 8u) | (b.y << 4u) | b.z;
    for (uint j = 0; j < 3; ++j) {
        ulong q = ulong(c[j] * 0x1p40f);
        if (float(q) * 0x1p-40f != c[j]) {
            atomic_fetch_or_explicit(failed, 1u, memory_order_relaxed);
            return;
        }
        uint low = uint(q);
        uint old = atomic_fetch_add_explicit(&hist[key].sum[2u * j], low,
                                              memory_order_relaxed);
        atomic_fetch_add_explicit(&hist[key].sum[2u * j + 1u],
            uint(q >> 32u) + uint(old > UINT_MAX - low),
            memory_order_relaxed);
    }
    atomic_fetch_add_explicit(&hist[key].mass, 1u, memory_order_relaxed);
}

static float resident_cover_mean(ulong total, uint mass, thread bool &certain)
{
    if (total == 0ul)
        return 0.0f;
    ulong scaled = ulong(mass) << 40u;
    int exponent = 0;
    while (total < scaled) {
        total <<= 1u;
        --exponent;
    }
    ulong unit = scaled >> 23u;
    uint mantissa = uint(total / unit);
    ulong remainder = total - ulong(mantissa) * unit;
    ulong twice = remainder * 2ul;
    ulong gap = twice > unit ? twice - unit : unit - twice;
    // Protect against binary64 division rounding to a binary32 midpoint.
    if (gap != 0ul && gap <= (unit >> 27u) + 1ul)
        certain = false;
    mantissa += twice > unit || (twice == unit && (mantissa & 1u));
    return ldexp(float(mantissa), exponent - 23);
}

/* Accel: KMEANS-RESIDENT-COVER metal-fp32 */
kernel void resident_cover_cells_float32(
    device const packed_float3 *palette [[buffer(0)]],
    device const uint *count [[buffer(1)]],
    device atomic_uint *failed [[buffer(2)]],
    device const uint *hist [[buffer(3)]],
    constant uint2 &params [[buffer(4)]],
    device float4 *cells [[buffer(5)]],
    uint i [[thread_position_in_grid]])
{
    if (i >= 4096u || !*count ||
        atomic_load_explicit(failed, memory_order_relaxed))
        return;
    uint3 b = uint3(i >> 8u, (i >> 4u) & 15u, i & 15u);
    // A cover cell collects every finer histogram bin inside its 4-bit
    // edges. Merge the integer moments before rounding the anchor mean.
    uint bits = params.y;
    uint shift = bits - 4u;
    uint side = 1u << shift;
    uint bins = side * side * side;
    ulong total[3] = {};
    uint mass = 0u;
    for (uint j = 0u; j < bins; ++j) {
        uint3 fine = side * b + uint3(j >> (2u * shift),
            (j >> shift) & (side - 1u), j & (side - 1u));
        uint key = (fine.x << (2u * bits)) | (fine.y << bits) | fine.z;
        device const uint *cell = hist + 7u * key;
        mass += cell[6];
        for (uint c = 0u; c < 3u; ++c)
            total[c] += (ulong(cell[2u * c + 1u]) << 32u) | cell[2u * c];
    }
    if (mass < params.x) {
        cells[i] = float4(0.0f, 0.0f, 0.0f, -INFINITY);
        return;
    }
    bool certain = true;
    float3 anchor;
    for (uint c = 0u; c < 3u; ++c)
        anchor[c] = resident_cover_mean(total[c], mass, certain);
    if (!certain) {
        atomic_fetch_or_explicit(failed, 1u, memory_order_relaxed);
        return;
    }
    float gap = INFINITY;
    for (uint c = 0u; c < *count; ++c)
        gap = min(gap, resident_cover_distance(anchor, palette[c]));
    cells[i] = float4(anchor, gap);
}

/* Accel: KMEANS-RESIDENT-COVER metal-fp32 */
kernel void resident_cover_float32(
    device packed_float3 *palette [[buffer(0)]],
    device uint *count_buffer [[buffer(1)]],
    device uint *failed [[buffer(2)]],
    constant packed_float3 *fixed [[buffer(3)]],
    constant uint *limits [[buffer(4)]],
    device uint *lookup_groups [[buffer(5)]],
    device float4 *cells [[buffer(6)]],
    uint lane [[thread_index_in_threadgroup]],
    uint simd_width [[threads_per_simdgroup]])
{
    uint count = *count_buffer;
    if (*failed != 0u || count == 0u || count > limits[0] || count > 256u)
        return;

    // Distances stay in the unit cube. The bound covers the float
    // operations and coordinates rounded once from the native mean.
    constexpr float error = 0x1p-18f;
    constexpr float near_sq = 1728.0f / 65025.0f;
    threadgroup float3 colors[256];
    threadgroup bool exact[256];
    threadgroup ResidentCoverPair pairs[256];
    threadgroup float distances[256];
    threadgroup atomic_uint missing, declined;
    threadgroup bool placed;
    threadgroup uint grown;
    threadgroup float3 anchors[26];

    if (lane == 0u) {
        atomic_store_explicit(&missing, 0u, memory_order_relaxed);
        atomic_store_explicit(&declined, 0u, memory_order_relaxed);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lane < count) {
        float3 c = float3(palette[lane]);
        if (!all(isfinite(c)) || any(c < 0) || any(c > 1))
            atomic_store_explicit(&declined, 1u, memory_order_relaxed);
        colors[lane] = c;
        exact[lane] = true;
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (limits[5] != 0u) {
        // Rank uncovered cells and certify a strict winner before updating
        // their cached nearest distances. Keep anchor order across passes.
        for (uint i = 0u; i < limits[1]; ++i) {
            ResidentCoverPair rank = {INFINITY, INFINITY, 0u, 0u};
            for (uint j = lane; j < 4096u; j += 256u) {
                float score = -cells[j].w;
                if (score < rank.best) {
                    rank.next = rank.best;
                    rank.best = score;
                    rank.left = j;
                } else {
                    rank.next = min(rank.next, score);
                }
            }
            pairs[lane] = rank;
            threadgroup_barrier(mem_flags::mem_threadgroup);
            for (uint step = 128u; step; step >>= 1u) {
                if (lane < step)
                    pairs[lane] = resident_cover_reduce(pairs[lane],
                                                         pairs[lane + step]);
                threadgroup_barrier(mem_flags::mem_threadgroup);
            }
            rank = pairs[0];
            threadgroup_barrier(mem_flags::mem_threadgroup);
            if (-rank.best < near_sq - error)
                break;
            if (-rank.best <= near_sq + error ||
                    rank.next - rank.best <= 2.0f * error) {
                if (lane == 0u)
                    atomic_store_explicit(&declined, 1u, memory_order_relaxed);
                break;
            }
            float3 anchor = cells[rank.left].xyz;
            threadgroup_barrier(mem_flags::mem_device);
            if (lane == 0u) {
                anchors[i] = anchor;
                atomic_fetch_or_explicit(&missing, 1u << i,
                                         memory_order_relaxed);
            }
            for (uint j = lane; j < 4096u; j += 256u)
                cells[j].w = min(cells[j].w,
                resident_cover_distance(anchor, cells[j].xyz));
            threadgroup_barrier(mem_flags::mem_device_and_threadgroup);
        }
    } else if (lane < limits[1]) {
        float gap = INFINITY;
        float3 a = fixed[lane];
        anchors[lane] = a;
        for (uint j = 0u; j < count; ++j)
            gap = min(gap, resident_cover_distance(a, colors[j]));
        if (abs(gap - near_sq) <= error)
            atomic_store_explicit(&declined, 1u, memory_order_relaxed);
        else if (gap > near_sq)
            atomic_fetch_or_explicit(&missing, 1u << lane,
                                     memory_order_relaxed);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);

    uint wanted = atomic_load_explicit(&missing, memory_order_relaxed);
    if (limits[2] != 0u) {
        if (lane == 0u) {
            // The CPU grows in anchor order using the original palette gaps.
            grown = count;
            for (uint i = 0u; i < limits[1] && grown < limits[0]; ++i) {
                if (!(wanted & (1u << i)))
                    continue;
                float3 anchor = float3(anchors[i]);
                colors[grown] = anchor;
                exact[grown++] = limits[5] == 0u &&
                    all((anchor == 0.0f) | (anchor == 1.0f));
            }
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        count = grown;
    }
    for (uint round = 0u; round < 4u && wanted != 0u && count >= 2u &&
         !atomic_load_explicit(&declined, memory_order_relaxed); ++round) {
        if (lane == 0u)
            placed = false;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        for (uint i = 0u; i < limits[1]; ++i) {
            if (!(wanted & (1u << i)))
                continue;
            float3 anchor = float3(anchors[i]);
            float d = lane < count ? resident_cover_distance(anchor,
                                                    colors[lane]) : INFINITY;
            distances[lane] = simd_min(d);
            threadgroup_barrier(mem_flags::mem_threadgroup);
            float gap = INFINITY;
            for (uint j = 0u; j < count; j += simd_width)
                gap = min(gap, distances[j]);
            threadgroup_barrier(mem_flags::mem_threadgroup);
            if (abs(gap - near_sq) <= error) {
                if (lane == 0u)
                    atomic_store_explicit(&declined, 1u, memory_order_relaxed);
                break;
            }
            if (gap < near_sq)
                continue;

            ResidentCoverPair pair = {INFINITY, INFINITY, lane, 0u};
            for (uint j = lane + 1u; j < count; ++j) {
                float distance = resident_cover_distance(colors[lane],
                                                         colors[j]);
                if (distance < pair.best) {
                    pair.next = pair.best;
                    pair.best = distance;
                    pair.right = j;
                } else {
                    pair.next = min(pair.next, distance);
                }
            }
            pairs[lane] = pair;
            threadgroup_barrier(mem_flags::mem_threadgroup);
            for (uint step = 128u; step != 0u; step >>= 1u) {
                if (lane < step)
                    pairs[lane] = resident_cover_reduce(pairs[lane],
                                                       pairs[lane + step]);
                threadgroup_barrier(mem_flags::mem_threadgroup);
            }

            if (lane == 0u) {
                pair = pairs[0];
                if (pair.best <= gap * 0.5f + error) {
                    uint left = pair.left, right = pair.right;
                    // Rounded means can participate in bounded comparisons
                    // but cannot fund another exact binary64 merge.
                    if (abs(pair.best - gap * 0.5f) <= error ||
                        pair.next - pair.best <= 2.0f * error ||
                        !exact[left] || !exact[right]) {
                        atomic_store_explicit(&declined, 1u,
                                              memory_order_relaxed);
                    } else {
                        float3 a = colors[left], b = colors[right];
                        float3 sum = a + b, recovered = sum - a;
                        colors[left] = sum * 0.5f;
                        exact[left] = all((a - (sum - recovered)) +
                                          (b - recovered) == 0.0f);
                        colors[right] = anchor;
                        exact[right] = limits[5] == 0u &&
                            all((anchor == 0.0f) | (anchor == 1.0f));
                        placed = true;
                    }
                }
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
            if (atomic_load_explicit(&declined, memory_order_relaxed))
                break;
        }
        bool again = placed;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (!again)
            break;
    }
    if (atomic_load_explicit(&declined, memory_order_relaxed)) {
        if (lane == 0u)
            *failed = 1u;
    } else {
        if (lane < count)
            palette[lane] = packed_float3(colors[lane]);
        if (lane == 0u) {
            *count_buffer = count;
            // Growth can switch the resident builder to the large table.
            if (limits[2] != 0u && limits[4] != 0u)
                *lookup_groups = count <= 32u ? limits[3] : limits[4];
        }
    }
}
