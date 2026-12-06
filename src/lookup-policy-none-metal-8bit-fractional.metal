/* Accel: LOOKUP-NONE metal */
#include <metal_stdlib>
using namespace metal;

/* The query retains fractional RGB8 code values and reads an RGB8 palette.
 * GPU diffusion invokes lookup on selected pixels, so this scalar entry
 * cannot assume converged simdgroup participation.
 * Direct squared differences avoid cancellation in |c|^2 - 2 q.c. */
static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    (void)configuration; (void)workspace;
    constant packed_uchar3 *entries =
        reinterpret_cast<constant packed_uchar3 *>(palette);
    // Keep independent lane minima and resolve ties in palette order.
    float4 minima = float4(INFINITY);
    uint4 indexes = uint4(ncolors);
    uint i = 0u;
    for (; i + 3u < ncolors; i += 4u) {
        float3 a = query - float3(entries[i]);
        float3 b = query - float3(entries[i + 1u]);
        float3 c = query - float3(entries[i + 2u]);
        float3 d = query - float3(entries[i + 3u]);
        float4 distances = float4(dot(a, a), dot(b, b), dot(c, c), dot(d, d));
        bool4 better = distances < minima;
        minima = select(minima, distances, better);
        indexes = select(indexes, i + uint4(0u, 1u, 2u, 3u), better);
    }
    float minimum = min(min(minima.x, minima.y), min(minima.z, minima.w));
    uint4 tied = select(uint4(ncolors), indexes, minima == minimum);
    uint best = min(min(tied.x, tied.y), min(tied.z, tied.w));
    for (; i < ncolors; ++i) {
        float3 gap = query - float3(entries[i]);
        float distance = dot(gap, gap);
        if (distance < minimum) {
            minimum = distance;
            best = i;
        }
    }
    return best < ncolors ? best : 0u;
}
static uint lookup_rgb8(uchar3 query, constant uchar *palette,
    uint ncolors, constant uchar *configuration,
    device const uchar *workspace)
{
    return lookup_rgb8_fractional(float3(query), palette, ncolors,
        configuration, workspace);
}
