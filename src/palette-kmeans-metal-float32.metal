/* SPDX-License-Identifier: MIT */
#define KF(i) [[buffer(i)]]
#define KF_ID uint i [[thread_position_in_grid]]

struct KFGeometry {
    uint width, stride, columns, pixels, samples, colors, minimum;
    float threshold;
    uint byte_input, linear, first, entries, build_groups, small_build_groups;
    uint oversplit, binbits;
};

struct KFCell {
    atomic_uint sum[6];
    atomic_uint count;
};

/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_histogram(device const uchar *rgb KF(10),
    device KFCell *hist KF(11), constant KFGeometry &g KF(22),
    constant float *decode KF(23), device const float4 *table KF(19),
    constant srgb_repair_entry *exact KF(20), device State &state KF(7),
    device atomic_uint *repair KF(25), KF_ID)
{
    if (i >= g.samples)
        return;
    uint pixel = ((i / g.columns) * g.width + i % g.columns) * g.stride;
    bool miss;
    float3 c = resident_grid_color(rgb, pixel, g.byte_input, g.linear, g.first, g.entries,
                        decode, table, exact, repair, miss);
    if (miss || !all(isfinite(c)) || any(c < 0) || any(c > 1)) {
        atomic_fetch_or_explicit(&state.failed, miss ? 2u : 1u,
                                 memory_order_relaxed);
        return;
    }
    uint side = 1u << g.binbits;
    uint3 b = min(uint3(c * float(side)), uint3(side - 1u));
    uint key = (b.x << (2u * g.binbits)) | (b.y << g.binbits) | b.z;
    // Q40 sums preserve each admitted input exactly and stay below 2^56.
    // Separate atomic low and high words are read only after this pass.
    for (uint j = 0; j < 3; ++j) {
        ulong q = ulong(c[j] * 0x1p40f);
        if (float(q) * 0x1p-40f != c[j]) {
            atomic_fetch_or_explicit(&state.failed, 1u, memory_order_relaxed);
            return;
        }
        uint low = uint(q);
        uint old = atomic_fetch_add_explicit(&hist[key].sum[2 * j], low,
                                              memory_order_relaxed);
        uint high = uint(q >> 32) + uint(old > UINT_MAX - low);
        atomic_fetch_add_explicit(&hist[key].sum[2 * j + 1], high,
                                  memory_order_relaxed);
    }
    atomic_fetch_add_explicit(&hist[key].count, 1u, memory_order_relaxed);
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
    out[i] = a[t];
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
/* Accel: KMEANS-RESIDENT-FLOAT32 metal-fp32 */
kernel void kf_seed(device const packed_float3 *pts KF(0),
                 device const float *w KF(1),
                 device packed_float3 *centers KF(2),
                 device const Key *keys KF(17), device const float4 *v KF(15),
                 constant Params &p KF(9), KF_ID)
{
    uint cursor = 0;
    float cumulative = 0;
    for (uint c = 0; c < p.centers; ++c) {
        float4 sum = 0;
        float end = v[0].w * (c + 1) / p.centers;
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
