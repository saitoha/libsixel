#include <metal_stdlib>
using namespace metal;

static uint eytzinger_key(constant uchar *palette, uint i)
{
    return uint(palette[3*i]) + palette[3*i+1] + palette[3*i+2];
}

struct EytzingerFractionalTable {
    uint sorted[256];
    uchar ranks[767];
};
static_assert(sizeof(EytzingerFractionalTable) == 1792, "workspace layout");

/* A bounded parallel rank sort constructs the same projection ordering.
 * Equal projections use palette order so GPU scheduling cannot change it. */
/* Accel: LOOKUP-EYTZINGER metal */
kernel void eytzinger_sort(constant uchar *palette [[buffer(0)]],
    constant uint &count [[buffer(1)]],
    device EytzingerFractionalTable &table [[buffer(3)]],
    uint lane [[thread_index_in_threadgroup]])
{
    threadgroup uint keys[256];

    if (lane < count) keys[lane] = eytzinger_key(palette, lane);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lane < count) {
        uint key = keys[lane];
        uint rank = 0U;
        for (uint j = 0; j < count; ++j)
            rank += keys[j] < key || (keys[j] == key && j < lane);
        table.sorted[rank] = (key << 8U) | lane;
    }
    threadgroup_barrier(mem_flags::mem_device);
    for (uint key = lane; key < 767U; key += 256U) {
        uint low = 0U, high = count - 1U;
        while (low < high) {
            uint middle = (low + high) / 2U;
            if ((table.sorted[middle] >> 8U) < key) low = middle + 1U;
            else high = middle;
        }
        table.ranks[key] = uchar(low);
    }
}

static float eytzinger_distance(float3 query, constant uchar *palette,
    uint i)
{
    float3 gap;

    gap = query-float3(palette[3*i], palette[3*i+1], palette[3*i+2]);
    return dot(gap, gap);
}

/* Preserve the byte policy's approximate six-neighbor window and heuristic
 * projection stop. Only the query and distance arithmetic become fractional;
 * this is deliberately not advertised as an exhaustive nearest-color scan. */
static uint lookup_rgb8_fractional(float3 query, constant uchar *palette,
    uint count, constant uchar *configuration,
    device const uchar *workspace)
{
    uint rank, best, left, right, step, candidate, packed, index;
    float key, minimum, distance, difference;
    bool left_open, right_open;

    (void)configuration;
    device const EytzingerFractionalTable &table =
        *(device const EytzingerFractionalTable *)workspace;
    key = query.x + query.y + query.z;
    // Projection keys are integers, so the ceil is only an address.
    // Continue measuring the original unrounded fractional query.
    rank = isnan(key) ? 0U : table.ranks[uint(ceil(clamp(key, 0.0f, 766.0f)))];
    best = table.sorted[rank] & 255U;
    minimum = eytzinger_distance(query, palette, best);
    left = right = rank;
    left_open = right_open = true;
    for (step = 0; step < 6; ++step) {
        if (left_open) {
            if (left == 0) left_open = false;
            else {
                candidate = left-1;
                packed = table.sorted[candidate];
                index = packed & 255U;
                difference = key - float(packed >> 8U);
                if (difference*difference <= minimum) {
                    distance = eytzinger_distance(query, palette, index);
                    if (distance < minimum ||
                            (distance == minimum && index < best)) {
                        minimum = distance; best = index;
                    }
                    left = candidate;
                } else left_open = false;
            }
        }
        if (right_open) {
            if (right+1 >= count) right_open = false;
            else {
                candidate = right+1;
                packed = table.sorted[candidate];
                index = packed & 255U;
                difference = key - float(packed >> 8U);
                if (difference*difference <= minimum) {
                    distance = eytzinger_distance(query, palette, index);
                    if (distance < minimum ||
                            (distance == minimum && index < best)) {
                        minimum = distance; best = index;
                    }
                    right = candidate;
                } else right_open = false;
            }
        }
    }
    return best;
}

static uint lookup_rgb8(uchar3 query, constant uchar *palette, uint count,
    constant uchar *configuration, device const uchar *workspace)
{
    return lookup_rgb8_fractional(float3(query), palette, count,
        configuration, workspace);
}
