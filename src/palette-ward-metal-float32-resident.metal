/* SPDX-License-Identifier: MIT */
#define WF_ARG(i) [[buffer(i)]]
#define WF_ID uint i [[thread_position_in_grid]]

struct WardFloatLimits {
    uint target, capacity, lookup_groups, lookup_small_groups;
};

struct WardFloatState {
    WardParameters pairs;
    uint initial, active, primary_iterations;
};

/* Refresh membership against the final oversplit centers. If the grid
 * already fits, preserve the ordinary K-means result and its ordering. */
/* Accel: PALETTE-WARD-RESIDENT metal-fp32 */
kernel void ward_float32_refresh(device const Params &p WF_ARG(9),
    device State &s WF_ARG(7), constant WardFloatLimits &limit WF_ARG(10),
    device WardFloatState &ward WF_ARG(11))
{
    ward.primary_iterations = s.iterations;
    s.done = p.centers <= limit.target ||
        atomic_load_explicit(&s.failed, memory_order_relaxed) != 0;
}

/* The shared Ward search works on weighted FP32 means. Keep the original
 * moments separately so the replay adds population sums without converting
 * through the mean used to rank candidate merges. */
/* Accel: PALETTE-WARD-RESIDENT metal-fp32 */
kernel void ward_float32_seed(device const Params &p WF_ARG(9),
    device const State &s WF_ARG(7), device const float4 *sums WF_ARG(6),
    constant WardFloatLimits &limit WF_ARG(10),
    device WardFloatState &ward WF_ARG(11), device float4 *means WF_ARG(12),
    device float4 *moments WF_ARG(13), WF_ID)
{
    if (i >= limit.capacity) return;
    bool assigned = !s.done && !atomic_load_explicit(&s.failed,
                                                    memory_order_relaxed);
    float4 sum = assigned && i < p.centers ? sums[i] : float4(0);
    moments[i] = sum;
    means[i] = sum.w > 0.0f ? float4(sum.xyz / sum.w, sum.w) : float4(0);
    if (i == 0u) {
        uint occupied = 0u;
        if (assigned)
            for (uint c = 0u; c < p.centers; ++c)
                occupied += sums[c].w > 0.0f;
        ward.initial = assigned ? p.centers : 0u;
        ward.active = min(occupied, limit.target);
        ward.pairs = {limit.capacity, occupied - ward.active};
    }
}

/* Compact surviving centers in slot order. A zero-count or invalid Ward
 * tree leaves no publishable result, so the encoder can retry staged. */
/* Accel: PALETTE-WARD-RESIDENT metal-fp32 */
kernel void ward_float32_replay(device Params &p WF_ARG(9),
    device State &s WF_ARG(7), constant WardFloatLimits &limit WF_ARG(10),
    device const WardFloatState &ward WF_ARG(11),
    device float4 *moments WF_ARG(13),
    device const ushort2 *pairs WF_ARG(14),
    device packed_float3 *centers WF_ARG(2), device uint *dispatch WF_ARG(8))
{
    if (ward.initial) {
        uint count = 0u;
        for (uint step = 0u; step < ward.pairs.merges; ++step) {
            ushort2 pair = pairs[step];
            if (pair.x >= pair.y || pair.y >= ward.initial ||
                    moments[pair.x].w <= 0.0f || moments[pair.y].w <= 0.0f) {
                atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);
                break;
            }
            moments[pair.x] += moments[pair.y];
            moments[pair.y] = float4(0);
        }
        for (uint c = 0u; c < ward.initial && count < ward.active; ++c) {
            float4 sum = moments[c];
            if (sum.w > 0.0f)
                centers[count++] = packed_float3(sum.xyz / sum.w);
        }
        p.centers = count;
        if (count != ward.active || !count)
            atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);
        // A new owner set is required after compacting cluster identities.
        s.iterations = 0u;
        p.min_iterations = 0u;
    }
    bool failed = atomic_load_explicit(&s.failed, memory_order_relaxed) != 0;
    if (failed)
        p.centers = 0u;
    s.done = failed || !ward.initial;
    dispatch[6] = !p.centers ? 0u : p.centers <= 32u ?
        limit.lookup_small_groups : limit.lookup_groups;
}
#undef WF_ID
#undef WF_ARG
