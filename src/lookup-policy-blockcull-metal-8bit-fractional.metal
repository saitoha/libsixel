#include <metal_stdlib>
using namespace metal;

/* One 32-thread group owns an 8x8 tile, two queries per lane. The closed
 * integer box encloses every active fractional query. Its distance bounds
 * are exact integers; final distances use the original fractional values.
 * No residual, source image or retained-history buffer is visible here. */
/* Accel: LOOKUP-BLOCKCULL metal */
kernel void blockcull_fractional(
    constant uchar *palette [[buffer(0)]],
    constant uint &count [[buffer(1)]],
    device const float4 *queries [[buffer(4)]],
    device uint *indexes [[buffer(5)]],
    constant uint2 &extent [[buffer(6)]],
    uint2 tile [[threadgroup_position_in_grid]],
    uint lane [[thread_index_in_threadgroup]],
    uint simd_width [[threads_per_simdgroup]])
{
    threadgroup uchar candidates[64];
    threadgroup uint3 lows[32], highs[32];
    threadgroup uint bounds[32], prefix[33];
    float4 q[2];
    uint at[2];
    bool inside[2];
    uint2 xy;
    uint3 low, high;
    int3 color, gap;
    uint h, i, base, slot, keep, kept, bound, near, far, index, best;
    float minimum, distance;
    float3 difference;

    low = uint3(255);
    high = uint3(0);
    for (h = 0; h < 2; ++h) {
        i = lane+h*32;
        xy = tile*8+uint2(i%8, i/8);
        inside[h] = all(xy < extent);
        at[h] = inside[h] ? xy.y*extent.x+xy.x : 0;
        q[h] = inside[h] ? queries[at[h]] : float4(0.f);
        if (q[h].w != 0.f) {
            low = min(low, uint3(floor(q[h].xyz)));
            high = max(high, uint3(ceil(q[h].xyz)));
        }
        if (inside[h]) indexes[at[h]] = count;
    }
    /* A fixed threadgroup may contain several hardware SIMD groups.
     * Preserve the single-SIMD fast path, but reduce the whole tile when
     * the device executes narrower groups (including Intel GPUs). */
    if (simd_width == 32u) {
        low = uint3(simd_min(low.x), simd_min(low.y), simd_min(low.z));
        high = uint3(simd_max(high.x), simd_max(high.y), simd_max(high.z));
    } else {
        lows[lane] = low;
        highs[lane] = high;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (lane == 0) {
            for (i = 1; i < 32; ++i) {
                lows[0] = min(lows[0], lows[i]);
                highs[0] = max(highs[0], highs[i]);
            }
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        low = lows[0];
        high = highs[0];
    }
    if (any(low > high)) return;
    bound = UINT_MAX;
    for (i = lane; i < count; i += 32) {
        color = int3(palette[3*i], palette[3*i+1], palette[3*i+2]);
        gap = max(color-int3(low), int3(high)-color);
        far = uint(gap.x*gap.x+gap.y*gap.y+gap.z*gap.z);
        bound = min(bound, far);
    }
    if (simd_width == 32u) {
        bound = simd_min(bound);
    } else {
        bounds[lane] = bound;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (lane == 0) {
            for (i = 1; i < 32; ++i) bounds[0] = min(bounds[0], bounds[i]);
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        bound = bounds[0];
    }
    kept = 0;
    for (base = 0; base < count && kept <= 64; base += 32) {
        i = base+lane;
        keep = 0;
        if (i < count) {
            color = int3(palette[3*i], palette[3*i+1], palette[3*i+2]);
            gap = max(max(int3(low)-color, color-int3(high)), int3(0));
            near = uint(gap.x*gap.x+gap.y*gap.y+gap.z*gap.z);
            keep = near <= bound ? 1u : 0u;
        }
        if (simd_width == 32u) {
            slot = kept+simd_prefix_exclusive_sum(keep);
            kept += simd_sum(keep);
        } else {
            prefix[lane] = keep;
            threadgroup_barrier(mem_flags::mem_threadgroup);
            if (lane == 0) {
                prefix[32] = 0;
                for (uint j = 0; j < 32; ++j) {
                    uint present = prefix[j];
                    prefix[j] = prefix[32];
                    prefix[32] += present;
                }
            }
            threadgroup_barrier(mem_flags::mem_threadgroup);
            slot = kept+prefix[lane];
            kept += prefix[32];
            threadgroup_barrier(mem_flags::mem_threadgroup);
        }
        if (keep && slot < 64) candidates[slot] = uchar(i);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    for (h = 0; h < 2; ++h) {
        if (!inside[h] || q[h].w == 0.f) continue;
        best = 0;
        minimum = INFINITY;
        /* Overflow scans the whole palette, never a truncated list. */
        for (i = 0; i < (kept > 64 ? count : kept); ++i) {
            index = kept > 64 ? i : uint(candidates[i]);
            difference = q[h].xyz - float3(palette[3*index],
                palette[3*index+1], palette[3*index+2]);
            distance = dot(difference, difference);
            if (distance < minimum) { minimum = distance; best = index; }
        }
        indexes[at[h]] = best;
    }
}

#if SIXEL_GPU_INLINE_LOOKUP
/* The SIMD entry knows only queries and the byte palette. All lanes
 * participate, so padded or transparent pixels must pass active=false. */
static uint blockcull_fractional_scan(float3 query, constant uchar *palette,
                                      threadgroup const uchar *candidates,
                                      uint count)
{
    float minimum = INFINITY;
    uint best = 0;
    for (uint i = 0u; i < count; ++i) {
        uint c = candidates == nullptr ? i : uint(candidates[i]);
        float3 gap = query - float3(palette[3u * c], palette[3u * c + 1u],
                                   palette[3u * c + 2u]);
        float distance = dot(gap, gap);
        if (distance < minimum) {
            minimum = distance;
            best = c;
        }
    }
    return best;
}

static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    (void)configuration;
    (void)workspace;
    return blockcull_fractional_scan(query, palette, nullptr, ncolors);
}

/* Dispatches use at most 128 threads. Reserve a separate palette list
 * for each of the possible sixteen 8-lane groups. */
enum { BLOCKCULL_INLINE_SCRATCH = (128 / 8) * 256 };

template <uint Width>
static uint blockcull_fractional_simd(float3 query, bool active,
    constant uchar *palette, uint ncolors, threadgroup uchar *candidates,
    uint lane)
{
    if (!simd_any(active)) return ncolors;
    int3 lo = simd_min(active ? int3(floor(query)) : int3(255));
    int3 hi = simd_max(active ? int3(ceil(query)) : int3(0));
    uint upper = UINT_MAX;
    uint lower[256u / Width];
    /* Both bounds are exact in integer RGB8 code space. Keep the lower
     * distances in registers to load each palette entry once per group. */
#pragma unroll
    for (uint stripe = 0u; stripe < 256u / Width; ++stripe) {
        uint base = stripe * Width;
        if (base < ncolors) {
            uint c = min(base + lane, ncolors - 1u);
            int3 color = int3(palette[3u * c], palette[3u * c + 1u],
                              palette[3u * c + 2u]);
            int3 a = color - lo;
            int3 b = hi - color;
            int3 far = max(a, b);
            int3 near = max(max(-a, -b), 0);
            upper = min(upper, uint(far.x * far.x + far.y * far.y +
                                    far.z * far.z));
            lower[stripe] = uint(near.x * near.x + near.y * near.y +
                                 near.z * near.z);
        }
    }
    upper = simd_min(upper);
    uint count = 0u;
    uint bit = 1u << lane;
#pragma unroll
    for (uint stripe = 0u; stripe < 256u / Width; ++stripe) {
        uint base = stripe * Width;
        if (base < ncolors) {
            uint c = base + lane;
            bool keep = c < ncolors && lower[stripe] <= upper;
            uint mask = simd_sum(keep ? bit : 0u);
            if (keep) {
                candidates[count + popcount(mask & (bit - 1u))] = uchar(c);
            }
            count += popcount(mask);
        }
    }
    simdgroup_barrier(mem_flags::mem_threadgroup);
    return active ? blockcull_fractional_scan(query, palette, candidates,
                                            count) : ncolors;
}

static uint lookup_rgb8_fractional_simd(float3 query, bool active,
    constant uchar *palette, uint ncolors, threadgroup uchar *scratch,
    uint lane, uint group, uint width)
{
    /* Read the shader's actual width. The pipeline's reported width can
     * differ on Intel. Each group visits palette entries in index order. */
    if (ncolors > 32u) {
        if (width == 32u)
            return blockcull_fractional_simd<32u>(query, active, palette,
                ncolors, scratch + group * 256u, lane);
        if (width == 16u)
            return blockcull_fractional_simd<16u>(query, active, palette,
                ncolors, scratch + group * 256u, lane);
        if (width == 8u)
            return blockcull_fractional_simd<8u>(query, active, palette,
                ncolors, scratch + group * 256u, lane);
    }
    return active ? blockcull_fractional_scan(query, palette, nullptr,
                                            ncolors) : ncolors;
}
#endif
