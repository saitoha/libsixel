#version 450
/* SPDX-License-Identifier: MIT
 * vulkan-stages: staged_pca staged_bins staged_score
 */
layout(local_size_x = 128) in;
layout(push_constant) uniform Iteration { uint pass; };
layout(std430,binding=0) readonly buffer Params {
    uint count, passes, bits, soft, adaptive, fused;
    double scale[3], offset[3];
    uint previousMask;
};
layout(std430,binding=1) readonly buffer Input { double samples[]; };
struct Item { double key; uint position; };
layout(std430,binding=2) buffer Even { Item evenItems[]; };
layout(std430,binding=3) buffer Odd { Item oddItems[]; };
layout(std430,binding=4) writeonly buffer Order { uint order[]; };

uint position()
{
    return (gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x)
        * 128u + gl_LocalInvocationIndex;
}

Item read_item(uint i)
{
    if ((pass & 1u) == 1u) return evenItems[i];
    return oddItems[i];
}

/* Each lane searches the other sorted run for its own destination.
 * The secondary position key preserves the exact source addition order
 * for equal projections, repeated colors and shared trilinear corners. */
void merge_runs(uint i)
{
    uint span = 1u << (pass-1u);
    uint start = i & ~(span-1u);
    uint peer = start ^ span;
    uint lo = peer, hi = min(peer + span, count);
    Item a = read_item(i);
    while (lo < hi) {
        uint mid = (lo + hi) / 2u;
        Item b = read_item(mid);
        if (b.key < a.key || (b.key == a.key && b.position < a.position))
            lo = mid + 1u;
        else hi = mid;
    }
    uint slot = min(start,peer) + (i-start) + (lo-peer);
    if ((pass & 1u) == 1u) oddItems[slot] = a;
    else evenItems[slot] = a;
}

/* Accel: KMEANS-STAGED-PCA vulkan-fp32 */
void staged_pca()
{
    uint i = position();
    if (i >= count) return;
    if (pass == 0u) evenItems[i] = Item(samples[i],i);
    else if (pass <= passes) merge_runs(i);
    else order[i] = read_item(i).position;
}

struct Moment { uint key; uint unused; double weight; double sum[3]; };
layout(std430,binding=4) buffer Output { Moment moments[]; };
layout(std430,binding=5) buffer Weights { double weights[]; };
layout(std430,binding=6) readonly buffer Addresses { uint keys[]; };

dvec3 sample_at(uint i)
{
    uint base = 3u * (soft == 0u ? i : i/8u);
    return dvec3(samples[base],samples[base+1],samples[base+2]);
}

layout(std430,binding=7) readonly buffer Prior { Moment prior[]; };

/* Mirror sixel_palette_bin_hash_u32 for a continuation window. */
uint previous_slot(uint key)
{
    uint x = key ^ (key >> 16);
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    uint slot = (x ^ (x >> 16)) & previousMask;
    while (prior[slot].weight != 0.0LF && prior[slot].key != key)
        slot = (slot + 1u) & previousMask;
    return slot;
}

uint bin_key(uint i)
{
    uint levels = 1u << bits;
    precise dvec3 v = sample_at(i);
    for (uint c = 0u; c < 3u; ++c)
        v[c] = clamp((v[c]*scale[c]+offset[c])/255.0LF,0.0LF,1.0LF);
    uvec3 code;
    precise double weight = 1.0LF;
    if (soft == 0u) {
        code = min(uvec3(v*double(levels)),uvec3(levels-1u));
    } else {
        v *= double(levels-1u);
        code = uvec3(v);
        for (uint c = 0u; c < 3u; ++c) {
            double t = v[c] - double(code[c]);
            uint high = (i >> (2u-c)) & 1u;
            weight *= high != 0u ? t : 1.0LF-t;
            code[c] += high;
        }
    }
    weights[i] = weight;
    if (weight <= 0.0LF) return 0xffffffffu;
    if (adaptive != 0u) return keys[i];
    return (code.x << (2u*bits)) | (code.y << bits) | code.z;
}

/* Accel: KMEANS-STAGED-BINS vulkan-fp32 */
/* Accel: KMEANS-STAGED-SOFT-BINS vulkan-fp32 */
/* Accel: KMEANS-STAGED-ICC-SOFT-BINS vulkan-fp32 */
void staged_bins()
{
    uint i = position();
    if (i >= count) return;
    if (pass == 0u) {
        evenItems[i] = Item(double(bin_key(i)),i);
        moments[i].weight = 0.0LF;
    } else if (pass <= passes) merge_runs(i);
    else {
        Item first = read_item(i);
        if (first.key > 16777215.0LF ||
                (i > 0u && read_item(i-1u).key == first.key)) return;
        precise double total = 0.0LF;
        precise dvec3 sum = dvec3(0.0LF);
        if (previousMask != 0u) {
            uint slot = previous_slot(uint(first.key));
            total = prior[slot].weight;
            if (total != 0.0LF)
                for (uint c = 0u; c < 3u; ++c) sum[c] = prior[slot].sum[c];
        }
        for (uint j = i; j < count; ++j) {
            Item next = read_item(j);
            if (next.key != first.key) break;
            double w = weights[next.position];
            dvec3 sampleValue = sample_at(next.position);
            total += w;
            for (uint c = 0u; c < 3u; ++c)
                sum[c] = (fused & (1u << c)) != 0u ?
                    fma(sampleValue[c], w, sum[c]) : sum[c]+sampleValue[c]*w;
        }
        /* First-occurrence slots restore the reference hash insertion order. */
        moments[first.position].key = uint(first.key);
        moments[first.position].weight = total;
        for (uint c = 0u; c < 3u; ++c)
            moments[first.position].sum[c] = sum[c];
    }
}

layout(std430,binding=2) readonly buffer Centers { double centers[]; };
layout(std430,binding=3) writeonly buffer Hints { uint hints[]; };
/* Accel: KMEANS-STAGED-ASSIGN vulkan-fp32 */
void staged_score()
{
    uint i = position();
    if (i >= count) return;
    uint best = passes;
    double first = 1.7976931348623157e308LF, second = first;
    for (uint j = 0u; j < passes; ++j) {
        precise double d = 0.0LF;
        for (uint c = 0u; c < 3u; ++c) {
            double t = samples[3u*i+c]-centers[3u*j+c];
            d += t*t;
        }
        if (d < first) {
            second = first;
            first = d;
            best = j;
        } else second = min(second,d);
    }
    /* Preserve the CPU incumbent on ties or uncertain rounding. */
    hints[i] = second-first > 1e-14LF*second+1e-290LF ? best : passes;
}
