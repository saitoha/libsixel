/* SPDX-License-Identifier: MIT */
/* The Heckbert program provides Q40 histogram tuples and SSE box statistics.
 * Keep them intact across Ward and Lloyd so output rounds only at export. */
#pragma clang fp contract(off)
constant uint hb_ward_uncertain_pair = 32u;
constant uint hb_ward_uncertain_owner = 64u;
constant uint hb_ward_uncertain_mean = 128u;
struct HBWardCandidate {
    float low, high;
    uint row, peer;
};

struct HBWardRow {
    HBWardCandidate best, next;
};

static HBWardCandidate hb_ward_none()
{
    return {INFINITY, INFINITY, UINT_MAX, UINT_MAX};
}

static HBWardRow hb_ward_push(HBWardRow row, HBWardCandidate candidate)
{
    if (candidate.low < row.best.low) {
        row.next = row.best;
        row.best = candidate;
    } else if (candidate.low < row.next.low) {
        row.next = candidate;
    }
    return row;
}

static float3 hb_ward_center(ulong4 sum)
{
    return float3(sum.xyz) * (0x1p-40f / float(sum.w));
}

static HBWardCandidate hb_ward_cost(float4 a, float4 b, uint row, uint peer)
{
    float3 d = a.xyz - b.xyz;
    float magnitude = dot(d, d);
    float scale = a.w * b.w / (a.w + b.w);
    // The centroids are Q40 means rounded by three binary32 operations.
    // Bound the error in the squared distance before weighting the pair.
    float error = (abs(d.x) + abs(d.y) + abs(d.z)) * 0x1p-18f +
        magnitude * 0x1p-19f + 0x1p-39f;
    return {max(0.0f, (magnitude - error) * scale),
            (magnitude + error) * scale, row, peer};
}

static HBWardStats hb_ward_join(HBWardStats a, HBWardStats b)
{
    return {a.weighted + b.weighted, a.distinct + b.distinct,
            min(a.low, b.low), max(a.high, b.high), a.support | b.support};
}

static HBWardRow hb_ward_simd_min(HBWardRow row, uint lane)
{
    float low = simd_min(row.best.low);
    uint winner = simd_min(row.best.low == low ? lane : UINT_MAX);
    HBWardCandidate first = {
        low, simd_shuffle(row.best.high, ushort(winner)),
        simd_shuffle(row.best.row, ushort(winner)),
        simd_shuffle(row.best.peer, ushort(winner))
    };
    HBWardCandidate second = hb_ward_none();
    second.low = simd_min(lane == winner ? row.next.low : row.best.low);
    return {first, second};
}

/* Accel: PALETTE-WARD-RESIDENT metal-fp32 */

kernel void resident_heckbert_ward_float32(
    device atomic_uint *result [[buffer(0)]],
    device packed_uint3 *palette [[buffer(1)]],
    device HBWardWork &work [[buffer(2)]],
    constant hb_f32_params &p [[buffer(3)]],
    device uint2 &statistics [[buffer(4)]],
    uint lane [[thread_index_in_threadgroup]],
    uint group [[simdgroup_index_in_threadgroup]],
    uint in_group [[thread_index_in_simdgroup]],
    uint width [[threads_per_simdgroup]],
    uint groups [[simdgroups_per_threadgroup]])
{
    uint points = atomic_load_explicit(result, memory_order_relaxed);
    if (points <= p.target ||
        atomic_load_explicit(result + 1u, memory_order_relaxed) != 0u)
        return;
    uint count = atomic_load_explicit(result + 2u, memory_order_relaxed);
    if (count <= p.target || count > hb_f32_bins) {
        if (lane == 0u)
            atomic_fetch_or_explicit(result + 1u, hb_ward_uncertain_pair, memory_order_relaxed);
        return;
    }
    threadgroup float4 centers[256];
    threadgroup HBWardRow candidates[32];
    threadgroup uint owners[256], survivors[256];
    threadgroup atomic_uint changed, failed;
    HBWardCandidate none = hb_ward_none();
    HBWardRow row = {none, none};
    ulong4 weight = lane < count ? work.clusters[lane].weighted : ulong4(0);
    centers[lane] = weight.w ? float4(hb_ward_center(weight), weight.w) :
                               float4(0);
    if (lane == 0u)
        atomic_store_explicit(&failed, 0u, memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);

    uint kept = UINT_MAX, removed = UINT_MAX;
    for (uint step = 0u; step < count - p.target; ++step) {
        float4 a = centers[lane];
        if (a.w != 0.0f) {
            if (step == 0u || lane == kept ||
                row.best.peer == kept || row.best.peer == removed ||
                row.next.peer == kept || row.next.peer == removed) {
                row = {none, none};
                for (uint j = lane + 1u; j < count; ++j) {
                    float4 b = centers[j];
                    if (b.w != 0.0f)
                        row = hb_ward_push(row, hb_ward_cost(a, b, lane, j));
                }
            } else if (lane < kept) {
                row = hb_ward_push(row,
                    hb_ward_cost(a, centers[kept], lane, kept));
            }
        } else {
            row = {none, none};
        }
        HBWardRow group_min = hb_ward_simd_min(row, in_group);
        if (in_group == 0u)
            candidates[group] = group_min;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (group == 0u) {
            HBWardRow partial = {none, none};
            for (uint j = in_group; j < groups; j += width) {
                partial = hb_ward_push(partial, candidates[j].best);
                partial = hb_ward_push(partial, candidates[j].next);
            }
            HBWardRow winner = hb_ward_simd_min(partial, in_group);
            if (in_group == 0u)
                candidates[0] = winner;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        HBWardRow winner = candidates[0];
        if (winner.best.peer == UINT_MAX ||
                winner.best.high >= winner.next.low) {
            if (lane == 0u)
                atomic_fetch_or_explicit(result + 1u, hb_ward_uncertain_pair,
                                         memory_order_relaxed);
            return;
        }
        kept = winner.best.row;
        removed = winner.best.peer;
        if (lane == kept) {
            HBWardStats joined = hb_ward_join(work.clusters[kept],
                                             work.clusters[removed]);
            work.clusters[kept] = joined;
            centers[kept] = float4(hb_ward_center(joined.weighted),
                                  joined.weighted.w);
        } else if (lane == removed) {
            centers[removed] = float4(0);
        }
        threadgroup_barrier(mem_flags::mem_threadgroup | mem_flags::mem_device);
    }

    // CPU compacts survivors in original SSE box order before refinement.
    if (lane == 0u) {
        uint n = 0u;
        for (uint i = 0u; i < count; ++i)
            if (centers[i].w != 0.0f)
                survivors[n++] = i;
    }
    owners[lane] = UINT_MAX;
    threadgroup_barrier(mem_flags::mem_threadgroup);
    uint active = p.target;
    HBWardStats stats = lane < active ? work.clusters[survivors[lane]] :
                                       hb_ward_empty();
    ulong4 point = lane < points ? work.points[lane] : ulong4(0);
    float4 color = float4(float3(point.xyz) * 0x1p-40f, 1.0f);
    uint passes = 0u;
    for (; passes < p.lloyd; ++passes) {
        centers[lane] = lane < active ?
            float4(hb_ward_center(stats.weighted), 1.0f) : float4(0);
        if (lane == 0u)
            atomic_store_explicit(&changed, 0u, memory_order_relaxed);
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (lane < points) {
            HBWardRow nearest = {none, none};
            for (uint j = 0u; j < active; ++j)
                nearest = hb_ward_push(nearest,
                    hb_ward_cost(color, centers[j], lane, j));
            if (nearest.best.high >= nearest.next.low)
                atomic_store_explicit(&failed, 1u, memory_order_relaxed);
            if (owners[lane] != nearest.best.peer) {
                owners[lane] = nearest.best.peer;
                atomic_store_explicit(&changed, 1u, memory_order_relaxed);
            }
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (atomic_load_explicit(&failed, memory_order_relaxed)) {
            if (lane == 0u)
                atomic_fetch_or_explicit(result + 1u, hb_ward_uncertain_owner,
                                         memory_order_relaxed);
            return;
        }
        bool update = atomic_load_explicit(&changed, memory_order_relaxed);
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (!update)
            break;
        if (lane < active) {
            HBWardStats next = hb_ward_empty();
            for (uint j = 0u; j < points; ++j)
                if (owners[j] == lane)
                    next = hb_ward_add(next, work.points[j]);
            if (next.weighted.w == 0ul)
                next.weighted = stats.weighted;
            stats = next;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
    }

    if (lane < active) {
        ulong4 sum = stats.weighted;
        bool unweighted = false;
        if (stats.distinct.w && p.representative == 1u) {
            sum = ulong4(stats.low.xyz + stats.high.xyz, 2ul);
            unweighted = true;
        } else if (stats.distinct.w && p.representative == 2u) {
            sum = stats.distinct;
            unweighted = true;
        }
        uint3 rgb;
        for (uint c = 0u; c < 3u; ++c) {
            bool exact = unweighted;
            if (!exact && passes != 0u && stats.support[c] != 0ul) {
                // All weighted terms are nonnegative multiples of the smallest
                // Q40 input unit. This proves exact binary64 summation at 255
                // scale. Division by the odd part must also be exact.
                ulong scaled = sum[c] * 255ul;
                uint same_unit = ctz(stats.support[c]);
                ulong odd_mass = sum.w >> ctz(sum.w);
                exact = (scaled >> same_unit) <= (1ul << 53u) &&
                    scaled % odd_mass == 0ul;
            }
            rgb[c] = hb_f32_mean(sum[c], uint(sum.w), exact);
        }
        if (any(rgb == 0xffffffffu))
            atomic_fetch_or_explicit(result + 1u, hb_ward_uncertain_mean, memory_order_relaxed);
        else
            palette[lane] = packed_uint3(rgb);
    }
    if (lane == 0u) {
        atomic_store_explicit(result + 2u, active, memory_order_relaxed);
        statistics = uint2(count - active, passes);
    }
}
