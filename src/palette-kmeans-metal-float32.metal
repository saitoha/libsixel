/* SPDX-License-Identifier: MIT */
#define KF(i) [[buffer(i)]]
#define KF_ID uint i [[thread_position_in_grid]]

struct KFGeometry {
    uint width, stride, columns, pixels, samples, colors, minimum;
    float threshold;
    uint byte_input, linear, first, entries, build_groups, small_build_groups;
    uint oversplit, binbits, cover_histogram;
};

struct KFCell {
    atomic_uint sum[6];
    atomic_uint count;
};

static void kf_add_bin(device KFCell &cell, ulong3 sums, uint count)
{
    // Q40 moments fit in 56 bits. Add the carry to the high word; no
    // consumer reads either word until the histogram dispatch completes.
    for (uint j = 0; j < 3; ++j) {
        uint low = uint(sums[j]);
        uint old = atomic_fetch_add_explicit(&cell.sum[2u * j], low,
                                              memory_order_relaxed);
        uint high = uint(sums[j] >> 32u) + uint(old > UINT_MAX - low);
        atomic_fetch_add_explicit(&cell.sum[2u * j + 1u], high,
                                  memory_order_relaxed);
    }
    atomic_fetch_add_explicit(&cell.count, count, memory_order_relaxed);
}

static uint kf_bin_key(float3 c, uint bits)
{
    uint side = 1u << bits;
    uint3 b = min(uint3(c * float(side)), uint3(side - 1u));
    return (b.x << (2u * bits)) | (b.y << bits) | b.z;
}

static bool kf_sample(device const uchar *rgb, uint i,
    constant KFGeometry &g, constant float *decode,
    device const float4 *table, constant srgb_repair_entry *exact,
    device State &state, device atomic_uint *repair, thread float3 &color)
{
    uint pixel = ((i / g.columns) * g.width + i % g.columns) * g.stride;
    bool miss;
    color = resident_grid_color(rgb, pixel, g.byte_input, g.linear,
        g.first, g.entries, decode, table, exact, repair, miss);
    if (miss || !all(isfinite(color)) || any(color < 0) || any(color > 1)) {
        atomic_fetch_or_explicit(&state.failed, miss ? 2u : 1u,
                                 memory_order_relaxed);
        return false;
    }
    if (any(float3(ulong3(color * 0x1p40f)) * 0x1p-40f != color)) {
        atomic_fetch_or_explicit(&state.failed, 1u, memory_order_relaxed);
        return false;
    }
    return true;
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_histogram(device const uchar *rgb KF(10),
    device KFCell *hist KF(11), constant KFGeometry &g KF(22),
    constant float *decode KF(23), device const float4 *table KF(19),
    constant srgb_repair_entry *exact KF(20), device State &state KF(7),
    device atomic_uint *repair KF(25), KF_ID)
{
    if (i >= g.samples)
        return;
    float3 c;
    if (kf_sample(rgb, i, g, decode, table, exact, state, repair, c))
        kf_add_bin(hist[kf_bin_key(c, g.binbits)], ulong3(c * 0x1p40f), 1u);
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_count(device const uint *hist KF(11),
    device uint *offset KF(12), constant KFGeometry &g KF(22), KF_ID)
{
    // Use the same contiguous key blocks for counting and ordered compaction.
    uint block = (1u << (3u * g.binbits)) / 256u;
    uint n = 0;
    for (uint j = 0; j < block; ++j)
        n += hist[7 * (block * i + j) + 6] != 0;
    offset[i] = n;
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_prefix(device uint *offset KF(12), device Params &p KF(9),
    device uint *dispatch KF(13), constant KFGeometry &g KF(22),
    device State &state KF(7))
{
    uint n = 0;
    for (uint j = 0; j < 256; ++j) {
        uint count = offset[j];
        offset[j] = n;
        n += count;
    }
    if (!n || atomic_load_explicit(&state.failed, memory_order_relaxed)) {
        n = 0;
        state.done = 1;
    }
    p = {n, min(n, max(g.colors, g.oversplit)), (n + 511) / 512,
         g.minimum, 0u, g.threshold};
    dispatch[0] = (n + 127) / 128;
    dispatch[3] = p.groups;
    dispatch[1] = dispatch[2] = dispatch[4] = dispatch[5] = 1;
    // The actual count can cross the lookup builder's layout boundary.
    dispatch[6] = !n ? 0 : p.centers <= 32 ? g.small_build_groups :
                                           g.build_groups;
    dispatch[7] = dispatch[8] = 1;
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_compact(device const uint *hist KF(11),
    device const uint *offset KF(12), device packed_float3 *pts KF(0),
    device float *w KF(1), constant Params &p KF(9),
    constant KFGeometry &g KF(22), KF_ID)
{
    if (!p.points)
        return;
    uint out = offset[i];
    uint block = (1u << (3u * g.binbits)) / 256u;
    for (uint j = 0; j < block; ++j) {
        device const uint *cell = hist + 7 * (block * i + j);
        uint mass = cell[6];
        if (!mass)
            continue;
        float3 mean;
        for (uint c = 0; c < 3; ++c) {
            ulong sum = (ulong(cell[2 * c + 1]) << 32) | cell[2 * c];
            mean[c] = float(sum) / (float(mass) * 0x1p40f);
        }
        w[out] = mass;
        pts[out++] = mean;
    }
}

struct Moment {
    float4 s, diag, cross;
};
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_moments(device const packed_float3 *pts KF(0),
                    device const float *w KF(1), device Moment *part KF(14),
                    constant Params &p KF(9), KF_ID)
{
    if (i >= (p.points + 63) / 64)
        return;
    Moment m = {};
    for (uint j = i * 64; j < min(i * 64 + 64, p.points); ++j) {
        float3 a = float3(pts[j]) - 0.5f;
        m.s += float4(a, 1) * w[j];
        m.diag.xyz += a * a * w[j];
        m.cross.xyz += a * a.yzx * w[j];
    }
    part[i] = m;
}
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_axis(device const Moment *part KF(14), device float4 *v KF(15),
                 constant Params &p KF(9), KF_ID)
{
    Moment m = {};
    for (uint j = 0; j < (p.points + 63) / 64; ++j) {
        m.s += part[j].s;
        m.diag += part[j].diag;
        m.cross += part[j].cross;
    }
    if (!p.points)
        return;
    float3 d = m.diag.xyz - m.s.xyz * m.s.xyz / m.s.w;
    float3 c = m.cross.xyz - m.s.xyz * m.s.yzx / m.s.w;
    float3 a = 1;
    for (uint j = 0; j < 16; ++j) {
        float3 q = d * a + c * a.yzx + c.zxy * a.zxy;
        if (dot(q, q) == 0)
            break;
        a = normalize(q);
    }
    v[0] = float4(a, m.s.w);
}
struct Key {
    float proj;
    uint idx;
};
bool less_key(Key a, Key b)
{
    return a.proj < b.proj || (a.proj == b.proj && a.idx < b.idx);
}
static void kf_sort_tile(threadgroup Key *a, Key k, uint t)
{
    a[t] = k;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (uint n = 2; n <= 128; n *= 2)
        for (uint h = n / 2; h; h /= 2) {
            uint u = t ^ h;
            if (t < u && less_key(a[u], a[t]) != bool(t & n)) {
                Key tmp = a[t];
                a[t] = a[u];
                a[u] = tmp;
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
        }
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_tiles(device const packed_float3 *pts KF(0),
                  device const float4 *v KF(15), device Key *out KF(17),
                  constant Params &p KF(9), KF_ID,
                  uint t [[thread_index_in_threadgroup]])
{
    threadgroup Key a[128];
    Key k = {INFINITY, i};
    if (i < p.points)
        k.proj = dot(float3(pts[i]), v[0].xyz);
    kf_sort_tile(a, k, t);
    out[i] = a[t];
}

// Wide bins sort one key per sample instead of allocating 2^(3 * bits)
// cells. Up to 24 key bits are represented exactly by the FP32 sort key.
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_sparse_tiles(device const uchar *rgb KF(10),
    device Key *out KF(17), constant KFGeometry &g KF(22),
    constant float *decode KF(23), device const float4 *table KF(19),
    constant srgb_repair_entry *exact KF(20), device State &state KF(7),
    device atomic_uint *repair KF(25), device packed_float3 *samples KF(30),
    KF_ID,
    uint t [[thread_index_in_threadgroup]])
{
    threadgroup Key a[128];
    Key key = {INFINITY, i};
    float3 c;
    if (i < g.samples &&
            kf_sample(rgb, i, g, decode, table, exact, state, repair, c)) {
        key.proj = float(kf_bin_key(c, g.binbits));
        samples[i] = packed_float3(c);
    }
    kf_sort_tile(a, key, t);
    out[i] = a[t];
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_sparse_init(device Params &p KF(9),
    constant KFGeometry &g KF(22))
{
    p.points = g.samples;
}
// Merge adjacent sorted runs by binary-searching each key's other run.
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_merge_keys(device Key *out KF(16), device const Key *in KF(17),
                       constant Params &p KF(9), constant uint &n KF(24), KF_ID)
{
    if (i >= p.points)
        return;
    uint base = (i / n) * n, other = base ^ n, lo = other,
         hi = min(other + n, p.points);
    Key key = in[i];
    while (lo < hi) {
        uint mid = (lo + hi) / 2;
        if (less_key(in[mid], key))
            lo = mid + 1;
        else
            hi = mid;
    }
    out[min(base, other) + (i - base) + (lo - other)] = key;
}

static bool kf_bin_start(device const Key *keys, uint i)
{
    return i == 0 || keys[i - 1].proj != keys[i].proj;
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_sparse_count(device const Key *keys KF(17),
    device uint *offset KF(12), constant KFGeometry &g KF(22), KF_ID)
{
    uint end = g.samples * (i + 1u) / 256u;
    uint count = 0;
    for (uint j = g.samples * i / 256u; j < end; ++j)
        count += kf_bin_start(keys, j);
    offset[i] = count;
}

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_sparse_compact(device const Key *keys KF(17),
    device const uint *offset KF(12), device packed_float3 *pts KF(0),
    device float *w KF(1), constant Params &p KF(9),
    constant KFGeometry &g KF(22), device KFCell *cover KF(11),
    device const packed_float3 *samples KF(30), KF_ID)
{
    if (!p.points)
        return;
    uint out = offset[i];
    uint end = g.samples * (i + 1u) / 256u;
    for (uint j = g.samples * i / 256u; j < end; ++j) {
        if (!kf_bin_start(keys, j))
            continue;
        // The lane owning the start also consumes the tail of a bin that
        // crosses a block boundary. Compaction follows ascending key order.
        ulong3 sums = 0;
        uint next = j;
        do {
            float3 c = float3(samples[keys[next].idx]);
            sums += ulong3(c * 0x1p40f);
            ++next;
        } while (next < g.samples && !kf_bin_start(keys, next));
        uint mass = next - j;
        w[out] = float(mass);
        pts[out++] = packed_float3(float3(sums) / (float(mass) * 0x1p40f));
        if (g.cover_histogram) {
            uint bits = g.binbits;
            uint key = uint(keys[j].proj);
            uint3 b = uint3(key >> (2u * bits), key >> bits, key);
            b = (b & ((1u << bits) - 1u)) >> (bits - 4u);
            kf_add_bin(cover[(b.x << 8u) | (b.y << 4u) | b.z], sums, mass);
        }
        j = next - 1u;
    }
}
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_seed(device const packed_float3 *pts KF(0),
                 device const float *w KF(1),
                 device packed_float3 *centers KF(2),
                 device const Key *keys KF(17), device const float4 *v KF(15),
                 constant Params &p KF(9), device State &state KF(7),
                 constant uint2 &restart KF(24))
{
    if (!p.points || atomic_load_explicit(&state.failed, memory_order_relaxed))
        return;
    state.done = state.iterations = state.repairs = 0;
    state.delta = 0;
    uint cursor = 0;
    float cumulative = 0;
    uint rng = restart.y;
    for (uint c = 0; c < p.centers; ++c) {
        float4 sum = 0;
        float end = v[0].w * (c + 1) / p.centers;
        if (restart.x != 0u && c + 1u < p.centers) {
            // Shift internal PCA bucket boundaries by less than half a
            // bucket so they stay ordered and still cover every sample.
            rng ^= rng << 13u;
            rng ^= rng >> 17u;
            rng ^= rng << 5u;
            float jitter = float(rng >> 8u) * 0x1p-24f - 0.5f;
            end += (0.75f * jitter) * (v[0].w / float(p.centers));
        }
        while (cursor < p.points && cumulative < end) {
            uint j = keys[cursor++].idx;
            sum += float4(float3(pts[j]), 1) * w[j];
            cumulative += w[j];
        }
        float3 mean =
            sum.w > 0 ? sum.xyz / sum.w : float3(pts[keys[cursor - 1].idx]);
        centers[c] = mean;
    }
}

struct KFBest {
    float first, score;
    uint completed, index, iterations, repairs, save;
};

/* Accel: KMEANS-RESIDENT-OBJECTIVE metal-fp32 */
kernel void kf_rescore(device State &state KF(7), constant Params &p KF(9))
{
    // Reuse Lloyd assignment with the converged centers and the last
    // membership, which preserves the current owner on exact ties.
    state.done = !p.points ||
        atomic_load_explicit(&state.failed, memory_order_relaxed) != 0;
}

/* Accel: KMEANS-RESIDENT-OBJECTIVE metal-fp32 */
kernel void kf_score_tiles(device const float *distances KF(4),
    device float *scores KF(14), constant Params &p KF(9),
    device const State &state KF(7), KF_ID)
{
    if (state.done || i >= (p.points + 63u) / 64u)
        return;
    float sum = 0;
    for (uint j = i * 64u; j < min((i + 1u) * 64u, p.points); ++j)
        sum += distances[j];
    scores[i] = sum;
}

/* Accel: KMEANS-RESIDENT-OBJECTIVE metal-fp32 */
kernel void kf_score(device const float *scores KF(14), device KFBest &best KF(28),
    device State &state KF(7), constant Params &p KF(9),
    constant uint2 &restart KF(24))
{
    best.save = 0;
    if (state.done || atomic_load_explicit(&state.failed, memory_order_relaxed))
        return;
    float score = 0;
    for (uint i = 0; i < (p.points + 63u) / 64u; ++i)
        score += scores[i];
    if (!isfinite(score)) {
        atomic_store_explicit(&state.failed, 1u, memory_order_relaxed);
        return;
    }
    if (best.completed == 0)
        best.first = score;
    // Strict comparison preserves the earliest restart on a tie.
    if (best.completed++ == 0 || score < best.score) {
        best.score = score;
        best.index = restart.x;
        best.iterations = state.iterations;
        best.repairs = state.repairs;
        best.save = 1;
    }
}

/* Accel: KMEANS-RESIDENT-OBJECTIVE metal-fp32 */
kernel void kf_save(device const KFBest &best KF(28), constant Params &p KF(9),
    device const packed_float3 *centers KF(2), device packed_float3 *kept KF(29),
    device const uint *members KF(3), device uint *owners KF(16), KF_ID)
{
    if (best.save) {
        if (i < p.centers)
            kept[i] = centers[i];
        if (i < p.points)
            owners[i] = members[i];
    }
}

/* Accel: KMEANS-RESIDENT-OBJECTIVE metal-fp32 */
kernel void kf_restore(device const KFBest &best KF(28), constant Params &p KF(9),
    device packed_float3 *centers KF(2), device const packed_float3 *kept KF(29),
    device uint *members KF(3), device const uint *owners KF(16),
    device State &state KF(7), KF_ID)
{
    if (!best.completed)
        return;
    if (i < p.centers)
        centers[i] = kept[i];
    if (i < p.points)
        members[i] = owners[i];
    if (i == 0) {
        state.iterations = best.iterations;
        state.repairs = best.repairs;
        state.done = 1;
    }
}
