/* SPDX-License-Identifier: MIT */
/* Accel: PALETTE-MAP vulkan-fp32 */
/* Accel: LOOKUP-NONE vulkan-fp32 */
/* Accel: DITHER-BLUENOISE vulkan-fp32 */
/* Accel: DITHER-NONE vulkan-fp32 */
/* Accel: DITHER-A-DITHER vulkan-fp32 */
/* Accel: DITHER-X-DITHER vulkan-fp32 */

/* The byte-cost kernel borrows the point lookup and tap arithmetic.
 * Only the three additional descriptors need remapping in that pipeline. */
#ifdef COST_FRAME
#define pixels src
#define palette entry
#define indexes mapped
#define colors mapColors
#define width mapWidth
#define POINT_PARAMS_SLOT 9
#define POINT_LOOKUP_SLOT 10
#define POINT_TAPS_SLOT 11
#else
#define POINT_PARAMS_SLOT 2
#define POINT_LOOKUP_SLOT 5
#define POINT_TAPS_SLOT 6
layout(local_size_x = 128) in;
/* Scalar arrays preserve the caller's packed three-float stride in std430. */
layout(std430, binding = 0) readonly buffer Pixels { float pixels[]; };
layout(std430, binding = 1) readonly buffer Palette { float palette[]; };
layout(std430, binding = 3) buffer Result { uint indexes[]; };
layout(push_constant) uniform Pass { uint step; };
#endif
layout(std430, binding = POINT_PARAMS_SLOT) readonly buffer PointParams {
    uint count, colors, width;
    float strength;
    uint policy, edge, refine, dist2;
    uint seeds[256], links[256], extended;
    float chroma, scale;
    uint luma, keyColor, queries;
    uint omissions[];
};

uint position()
{
    /* The common dispatcher folds long rows of workgroups into Y. */
    return gl_GlobalInvocationID.x +
        gl_WorkGroupID.y * gl_NumWorkGroups.x * gl_WorkGroupSize.x;
}

/* Accel: LOOKUP-5BIT vulkan-fp32 */
/* Accel: LOOKUP-6BIT vulkan-fp32 */
/* Accel: LOOKUP-GRIDLUT vulkan-fp32 */
/* Accel: LOOKUP-CERTLUT vulkan-fp32 */
/* Accel: LOOKUP-MAHALANOBIS vulkan-fp32 */
/* Accel: LOOKUP-ORDERED vulkan-fp32 */
/* Accel: LOOKUP-DELAUNAY vulkan-fp32 */
/* Accel: LOOKUP-BLOCKCULL vulkan-fp32 */
/* Accel: LOOKUP-EYTZINGER vulkan-fp32 */
/* Accel: LOOKUP-VPTREE vulkan-fp32 */
/* Accel: LOOKUP-RBC vulkan-fp32 */
layout(std430, binding = POINT_LOOKUP_SLOT) buffer Lookup { uint table[]; };
const uint plain = 4u, certified = 5u, edt = 6u, heap = 7u, vp = 8u;
const uint cover = 9u, walk = 11u, blocks = 12u, ordered = 14u;
/* On the unit cube this exceeds the accumulated FP32 rounding error of
 * the squared distances, projection tests and shifted point queries. */
const float slack = 0.00006103515625;
#define infinity uintBitsToFloat(0x7f800000u)

vec3 colorAt(uint i)
{
    uint k = i * 3u;
    return vec3(palette[k], palette[k + 1u], palette[k + 2u]);
}

/* Keep error feedback in the original working coordinates. Only lookup
 * acceleration uses the unit cube. Subtract before scaling to retain
 * near-neutral differences and preserve the raw metric of NONE. */
vec3 unitPoint(vec3 q)
{
    return vec3(q.x, (q.yz + chroma) * scale);
}

vec3 metric()
{
    return vec3(float(luma), scale, scale);
}

vec3 unitSite(uint i)
{
    return unitPoint(colorAt(i));
}

float norm2(vec3 gap)
{
    precise float d = gap.x * gap.x + gap.y * gap.y + gap.z * gap.z;
    return d;
}

bool inside(vec3 q)
{
    return all(greaterThanEqual(q, vec3(0.0))) &&
        all(lessThanEqual(q, vec3(1.0)));
}

uint pivot(vec3 q, uint stride)
{
    uint best = 0u;
    float minimum = infinity;
    for (uint i = 0u; i < colors; i += stride) {
        float d = norm2(q - unitSite(i));
        if (d < minimum) {
            best = i;
            minimum = d;
        }
    }
    return best;
}

/* Resident FS cannot pack the final tree on the host. Construct the same
 * dense one-based heap in breadth-first order, reusing the two spare
 * words per site after the actual lookup table. */
void build_packed()
{
    if (position() != 0u) return;
    if (policy == cover) {
        uint balls = (colors+15u)/16u;
        for (uint j = 0u; j < 10u*balls; ++j) table[j] = 0u;
        for (uint j = 0u; j < balls; ++j)
            table[10u*j] = (j*colors+colors/2u)/balls;
        for (uint i = 0u; i < colors; ++i) {
            float best = infinity;
            uint target = 0u;
            for (uint j = 0u; j < 10u*balls; j += 10u) {
                float d = sqrt(norm2(unitSite(i)-unitSite(table[j])));
                if (d < best) {
                    best = d;
                    target = j;
                }
            }
            table[target+1u] = max(table[target+1u],floatBitsToUint(best));
            table[target+2u+i/32u] |= 1u << (i%32u);
        }
        return;
    }
    uint sites = 2u*(colors+1u), intervals = sites+colors;
    for (uint i = 0u; i < colors; ++i) table[sites+i] = i;
    table[intervals+1u] = colors;
    for (uint node = 1u; node <= colors; ++node) {
        uint range = table[intervals+node];
        uint start = sites+(range>>16u), n = range&65535u;
        uint level = 1u << uint(findMSB(n));
        uint left = n == 1u ? 0u : level/2u-1u+min(n-level+1u,level/2u);
        uint pivotIndex = table[start+n-1u];
        if (policy == vp || node == 1u) {
            uint size = n-uint(policy == vp);
            for (uint j = 1u; j < size; ++j) {
                uint id = table[start+j], k = j;
                float key = policy == vp ?
                    norm2(unitSite(id)-unitSite(pivotIndex)) : unitSite(id).x;
                while (k > 0u) {
                    uint other = table[start+k-1u];
                    float d = policy == vp ?
                        norm2(unitSite(other)-unitSite(pivotIndex)) :
                        unitSite(other).x;
                    if (d < key || (d == key && other < id)) break;
                    table[start+k] = other;
                    --k;
                }
                table[start+k] = id;
            }
        }
        if (policy == heap) pivotIndex = table[start+left];
        float split = policy == heap ? unitSite(pivotIndex).x :
            (left == 0u ? 0.0 : sqrt(norm2(unitSite(pivotIndex)-
                unitSite(table[start+left-1u]))));
        table[2u*node] = pivotIndex;
        table[2u*node+1u] = floatBitsToUint(split);
        if (left > 0u)
            table[intervals+2u*node] = ((start-sites)<<16u)|left;
        if (n-left > 1u)
            table[intervals+2u*node+1u] =
                ((start-sites+left+uint(policy == heap))<<16u)|(n-left-1u);
    }
}

void build_lookup()
{
    uint id = position();
    if (policy == ordered) {
        if (id >= colors * colors) return;
        uint row = id / colors, i = id % colors;
        vec3 site = unitSite(row);
        float key = norm2(site - unitSite(i));
        uint rank = 0u;
        for (uint j = 0u; j < colors; ++j) {
            float other = norm2(site - unitSite(j));
            if (other < key || (other == key && j < i)) ++rank;
        }
        table[row * colors + rank] = i;
        return;
    }
    if (policy == blocks) {
        if (id * 16u >= colors) return;
        vec3 lo = vec3(1.0), hi = vec3(0.0);
        for (uint i = id * 16u; i < min(colors, id * 16u + 16u); ++i) {
            lo = min(lo, unitSite(i));
            hi = max(hi, unitSite(i));
        }
        for (uint c = 0u; c < 3u; ++c) {
            table[id * 6u + c] = floatBitsToUint(lo[c]);
            table[id * 6u + 3u + c] = floatBitsToUint(hi[c]);
        }
        return;
    }
    uint base = id * 9u;
    vec3 lo, hi;
    uint first;
    if (policy == walk) {
        if (id >= colors) return;
        /* Contract a box around the closed Voronoi cell of site id.
         * Rejecting only bisectors outside the box preserves every
         * Delaunay edge, including coincident and degenerate sites. */
        first = id;
        vec3 site = unitSite(id);
        lo = vec3(0.0);
        hi = vec3(1.0);
        for (uint j = 0u; j < colors; ++j) {
            vec3 v = unitSite(j) - site;
            vec3 low = min(-site * v, (1.0 - site) * v);
            for (int c = 0; c < 3; ++c) {
                if (abs(v[c]) < slack) continue;
                float t = 0.5 * norm2(v) + slack -
                    low[(c + 1) % 3] - low[(c + 2) % 3];
                float limit = site[c] + t / v[c];
                if (v[c] > 0.0) hi[c] = min(hi[c], limit);
                else lo[c] = max(lo[c], limit);
            }
        }
    } else {
        uint side = edge;
        if (policy == certified && id >= 4096u) {
            side *= 2u;
            id -= 4096u;
        }
        if (id >= side * side * side) return;
        uvec3 cell = uvec3(id % side, (id / side) % side, id / (side * side));
        lo = vec3(cell) / float(side);
        hi = vec3(cell + 1u) / float(side);
        first = pivot(0.5 * (lo + hi), 1u);
    }
    /* The gap between two squared distances is affine. Its minimum
     * occurs at the corner toward the challenger. As in the Metal
     * Mahalanobis path this bound preserves native Euclidean scores. */
    vec3 site = unitSite(first);
    uint kept = 0u;
    for (uint start = 0u; start < colors; start += 32u) {
        uint mask = 0u;
        for (uint i = start; i < min(start + 32u, colors); ++i) {
            vec3 color = unitSite(i);
            vec3 corner = mix(lo, hi, greaterThan(color, site));
            if (norm2(corner - color) <= norm2(corner - site) + slack)
                mask |= 1u << (i - start);
        }
        table[base + 1u + start / 32u] = mask;
        kept += uint(bitCount(mask));
    }
    table[base] = kept;
}

uint cellBase(vec3 q, uint side)
{
    uvec3 c = min(uvec3(q * float(side)), uvec3(side - 1u));
    return 9u * (c.x + side * (c.y + side * c.z));
}

void candidates(vec3 q, out uint mask[8])
{
    uint n = (colors + 31u) / 32u;
    if (policy == plain || extended != 0u || !inside(q)) {
        for (uint w = 0u; w < n; ++w) mask[w] = 0xffffffffu;
        return;
    }
    for (uint w = 0u; w < n; ++w) mask[w] = 0u;
    if (policy == heap || policy == vp) {
        /* A 256-site heap has at most nine levels. Visit the closer
         * subtree first and retain a split whenever its bound overlaps. */
        uint stack[10];
        uint top = 1u;
        stack[0] = 1u;
        float radius = infinity;
        while (top > 0u) {
            uint node = stack[--top];
            uint i = table[node * 2u];
            mask[i / 32u] |= 1u << (i % 32u);
            float d = sqrt(norm2(q - unitSite(i)));
            radius = min(radius, d + slack);
            float gap = (policy == vp ? d : q.x) -
                uintBitsToFloat(table[node * 2u + 1u]);
            uint nearNode = node * 2u + uint(gap > 0.0);
            uint farNode = nearNode ^ 1u;
            if (abs(gap) <= radius && farNode <= colors)
                stack[top++] = farNode;
            if (nearNode <= colors) stack[top++] = nearNode;
        }
        return;
    }
    if (policy == cover) {
        float radius = infinity;
        for (uint j = 0u; j < (colors + 15u) / 16u; ++j) {
            uint k = 10u * j;
            float d = sqrt(norm2(q - unitSite(table[k])));
            radius = min(radius, d + slack);
            if (d > radius + uintBitsToFloat(table[k + 1u])) continue;
            for (uint w = 0u; w < n; ++w) mask[w] |= table[k + 2u + w];
        }
        return;
    }
    if (policy == blocks) {
        float limit = norm2(q - unitSite(pivot(q, 16u))) + slack;
        for (uint j = 0u; j * 16u < colors; ++j) {
            vec3 gap;
            for (uint c = 0u; c < 3u; ++c) {
                float lo = uintBitsToFloat(table[j * 6u + c]);
                float hi = uintBitsToFloat(table[j * 6u + c + 3u]);
                gap[c] = q[c] - clamp(q[c], lo, hi);
            }
            if (norm2(gap) <= limit)
                mask[j / 2u] |= 65535u << (16u * (j % 2u));
        }
        return;
    }
    if (policy == ordered) {
        uint row = pivot(q, 16u);
        vec3 site = unitSite(row);
        float limit = 4.0 * norm2(q - site) + slack;
        for (uint j = 0u; j < colors; ++j) {
            uint i = table[row * colors + j];
            if (norm2(site - unitSite(i)) > limit) break;
            mask[i / 32u] |= 1u << (i % 32u);
        }
        return;
    }
    uint base;
    if (policy == walk) {
        uint row = pivot(q, 16u);
        for (;;) {
            base = 9u * row;
            uint best = row;
            float minimum = norm2(q - unitSite(row));
            for (uint w = 0u; w < n; ++w) {
                uint bits = table[base + 1u + w];
                while (bits != 0u) {
                    uint i = 32u * w + uint(findLSB(bits));
                    bits &= bits - 1u;
                    float d = norm2(q - unitSite(i));
                    if (d < minimum) {
                        best = i;
                        minimum = d;
                    }
                }
            }
            if (best == row) break;
            row = best;
        }
    } else {
        base = cellBase(q, edge);
        if (policy == certified && table[base] != 1u)
            base = 4096u * 9u + cellBase(q, 2u * edge);
    }
    for (uint w = 0u; w < n; ++w) mask[w] = table[base + 1u + w];
}

/* Accel: LOOKUP-FHEDT vulkan-fp32 */
uvec3 lattice(uint i)
{
    return (uvec3(seeds[i]) >> uvec3(0u, 8u, 16u)) & 255u;
}

uint offsetOf(uvec3 c)
{
    return c.x + edge * (c.y + edge * c.z);
}

/* One invocation owns a line. A lower envelope entry stores the site
 * label and the first integer strictly closer to it. Exact crossings
 * stay with the earlier site, including after the Y and Z passes. */
void build_edt()
{
    uint id = position(), plane = edge * edge;
    if (id >= plane) return;
    uint stride = step == 0u ? 1u : (step == 1u ? edge : plane);
    uint base = step == 0u ? id * edge :
        (step == 1u ? id % edge + (id / edge) * plane : id);
    uint hull = plane * edge + id * edge;
    if (step == 0u) {
        for (uint j = 0u; j < edge; ++j) table[base + j] = 0xffffffffu;
        for (uint i = 0u; i < colors; ++i) {
            uvec3 site = lattice(i);
            if (site.y + site.z * edge == id) table[base + site.x] = i;
        }
    }
    uint length = 0u;
    for (uint j = 0u; j < edge; ++j) {
        uint cell = table[base + j * stride];
        if (cell == 0xffffffffu) continue;
        uint start = 0u;
        while (length != 0u) {
            uint prev = table[hull + length - 1u];
            uint k = lattice(prev & 255u)[step];
            uint weight = step == 0u ? luma * luma : 1u;
            int num = int(cell >> 8u) - int(table[base + k * stride] >> 8u)
                + int(weight * (j * j - k * k));
            start = num < 0 ? 0u : uint(num) / (2u * weight * (j - k)) + 1u;
            /* The CPU stores normalized axis coefficients as floats.
             * 1/9 and 1/81 round upward. At an exact integer crossing
             * the site with the smaller chroma cost therefore wins.
             * The excess is too small to affect any non-tied grid cost. */
            if (step != 0u && (luma == 3u || chroma == 1.5) && num >= 0 &&
                    uint(num) % (2u * (j - k)) == 0u) {
                int x = int(id % edge);
                int a = x - int(lattice(cell & 255u).x);
                int b = x - int(lattice(prev & 255u).x);
                if (abs(a) > abs(b)) --start;
            }
            if (start > (prev >> 8u)) break;
            --length;
        }
        if (length == 0u) start = 0u;
        if (start < edge) table[hull + length++] = (start << 8u) | (cell & 255u);
    }
    if (length == 0u) return;
    uint pos = 0u;
    for (uint j = 0u; j < edge; ++j) {
        if (pos + 1u < length && (table[hull + pos + 1u] >> 8u) <= j) ++pos;
        uint i = table[hull + pos] & 255u;
        ivec3 gap = ivec3(j, id % edge, id / edge);
        if (step == 1u) gap = gap.yxz;
        if (step == 2u) gap = gap.yzx;
        gap -= ivec3(lattice(i));
        gap.x *= int(luma);
        int cost = gap.x * gap.x + gap.y * gap.y + gap.z * gap.z;
        table[base + j * stride] = (uint(cost) << 8u) | i;
    }
}

/* The 24-bit significand times (edge - 1) fits in a uint. Extract
 * floor and half-up rounded coordinates without intermediate rounding. */
uvec2 coordinate(float channel)
{
    uint bits = floatBitsToUint(channel);
    uint exponent = (bits >> 23u) & 255u;
    if (exponent < 118u) return uvec2(0u);
    uint product = ((bits & 0x7fffffu) | 0x800000u) * (edge - 1u);
    uint shift = 150u - exponent;
    uint low = shift == 32u ? 0u : product >> shift;
    return uvec2(low, low + ((product >> (shift - 1u)) & 1u));
}

/* Opponent axes are centered on zero. On an odd grid interval count
 * this is a half-cell. Keep both the integer quotient and the discarded
 * bits so a negative displacement breaks a half tie in the right direction. */
uvec2 chromaCoordinate(float channel)
{
    if (chroma == 0.0) return coordinate(channel);
    uint mid = edge / 2u;
    uint bits = floatBitsToUint(abs(channel));
    uint exponent = bits >> 23u;
    if (exponent < 118u)
        return uvec2(mid - 1u, channel < 0.0 ? mid - 1u : mid);
    uint product = ((bits & 0x7fffffu) | 0x800000u) * (edge - 1u);
    uint shift = 150u - exponent;
    uint span = uint(2.0 * chroma);
    uint whole = shift == 32u ? 0u : product >> shift;
    uint frac = product & (0xffffffffu >> (32u - shift));
    uint low = whole / span;
    uint rem = whole % span;
    uint twice = 2u * rem + (frac >> (shift - 1u));
    bool tail = (frac & ((1u << (shift - 1u)) - 1u)) != 0u;
    if (channel >= 0.0)
        return uvec2(mid - 1u + low + uint(twice >= span), mid + low);
    return uvec2(mid - 1u - low - uint(twice > span || (twice == span && tail)),
        mid - low - uint(rem != 0u || frac != 0u));
}

vec2 twoSum(float x, float y)
{
    precise float z = x + y;
    precise float t = z - x;
    precise float tail = (x - (z - t)) + (y - t);
    return vec2(z, tail);
}

vec2 extendedDistance(vec3 q, uint i)
{
    vec3 color = colorAt(i);
    vec2 sum = vec2(0.0);
    for (int c = 0; c < 3; ++c) {
        vec2 gap = twoSum(q[c], -color[c]);
        precise float sq = gap.x * gap.x;
        precise float tail = fma(gap.x, gap.x, -sq) + 2.0 * gap.x * gap.y;
        float factor = metric()[c] * metric()[c];
        precise float product = sq * factor;
        tail = fma(sq, factor, -product) + tail * factor;
        vec2 head = twoSum(sum.x, product);
        sum = twoSum(head.x, head.y + sum.y + tail);
    }
    return sum;
}

/* Exterior FHEDT queries scan the palette directly. They need the
 * same near-tie precision as the interior collision chains. */
bool edtCloser(vec3 q, uint i, uint best, float d, float minimum)
{
    if (isinf(minimum) || abs(d - minimum) > exp2(-19.0) * minimum)
        return d < minimum;
    vec2 x = extendedDistance(q, i), y = extendedDistance(q, best);
    return x.x < y.x || (x.x == y.x && x.y < y.y);
}

bool edtInside(vec3 q)
{
    if (chroma == 0.0) return inside(q);
    return q.x >= 0.0 && q.x <= 1.0 &&
        all(lessThanEqual(abs(q.yz), vec2(chroma)));
}

uint edtQuery(vec3 q)
{
    uvec2 r = coordinate(q.x);
    uvec2 g = chromaCoordinate(q.y), b = chromaCoordinate(q.z);
    uvec3 rounded = uvec3(r.y, g.y, b.y);
    uint at = offsetOf(rounded);
    uint first = table[at] & 255u;
    if (refine == 0u) return first;
    if (links[first] == 256u) {
        /* A quarter of the squared cell diagonal is safe. */
        if (dist2 != 0u && 4u * (table[at] >> 8u) <= luma * luma + 2u)
            return first;
        bool boundary = false;
        for (int c = 0; c < 3; ++c) {
            uint stride = c == 0 ? 1u : (c == 1 ? edge : edge * edge);
            if (rounded[c] > 0u && (table[at - stride] & 255u) != first)
                boundary = true;
            if (rounded[c] + 1u < edge && (table[at + stride] & 255u) != first)
                boundary = true;
        }
        if (!boundary) return first;
    }
    /* Preserve corner order and descending collision chains. A close
     * comparison must be resolved before circulating the residual. */
    uvec3 lo = uvec3(r.x, g.x, b.x);
    float minimum = infinity;
    uint best = first;
    for (uint j = 0u; j < 8u; ++j) {
        uvec3 delta = (uvec3(j) >> uvec3(0u, 1u, 2u)) & 1u;
        uint i = table[offsetOf(min(lo + delta, uvec3(edge - 1u)))] & 255u;
        while (i < colors) {
            float d = norm2((q - colorAt(i)) * metric());
            if (edtCloser(q, i, best, d, minimum)) {
                minimum = d;
                best = i;
            }
            i = links[i];
        }
    }
    return best;
}

bool omitted(uint id)
{
    if (keyColor >= 256u) return false;
    return ((omissions[id >> 2u] >> (8u * (id & 3u))) & 255u) != 0u;
}

void nearest(uint id, vec3 shift)
{
    if (omitted(id)) {
        indexes[id] = keyColor;
        return;
    }
    uint p = id * 3u;
    vec3 rgb = vec3(pixels[p], pixels[p + 1u], pixels[p + 2u]);
    precise vec3 query = rgb + shift;
    if (queries != 0u)
        for (uint c = 0; c < 3; ++c)
            indexes[count + 1u + 3u*id + c] = floatBitsToUint(query[c]);
    if (policy == edt && edtInside(query)) {
        indexes[id] = edtQuery(query);
        return;
    }
    /* Allow for contraction of the CPU multiply-add and denormal flushing.
     * Plain mapping has no perturbation and no query rounding. */
    vec3 error = (abs(rgb) + abs(shift)) * exp2(-21.0) + exp2(-116.0);
    if (all(equal(shift, vec3(0.0)))) error = vec3(0.0);
    error *= metric();
    float minimum = uintBitsToFloat(0x7f800000u);
    float bestLower = minimum, bestUpper = minimum, otherLower = minimum;
    uint best = 256u;
    uint mask[8];
    candidates(unitPoint(query), mask);
    for (uint w = 0u; w * 32u < colors; ++w) {
        uint bits = mask[w];
        while (bits != 0u) {
            uint i = w * 32u + uint(findLSB(bits));
            bits &= bits - 1u;
            if (i >= colors) break;
            vec3 gap = (query - colorAt(i)) * metric();
            float distance2 = dot(gap, gap);
            /* Enclose the squared distance at the CPU query. Eight FP32
             * epsilons cover subtraction, products, sums and endpoints. */
            float margin = distance2 * exp2(-20.0) + exp2(-118.0) +
                2.0 * dot(2.0 * abs(gap) + error, error);
            float lower = distance2 - margin;
            float upper = distance2 + margin;
            if (isnan(upper) || isinf(upper)) {
                indexes[id] = 256u;
                return;
            }
            if (distance2 < minimum) {
                otherLower = min(otherLower, bestLower);
                minimum = distance2;
                bestLower = lower;
                bestUpper = upper;
                best = i;
            } else {
                otherLower = min(otherLower, lower);
            }
        }
    }
    /* Register 255 is valid. Reserve 256 for exact rechecks. */
    indexes[id] = bestUpper < otherLower ? best : 256u;
}

void map_none()
{
    uint id = position();
    if (id < count) nearest(id, vec3(0.0));
}

void map_a_dither()
{
    uint id = position();
    if (id >= count) return;
    uint x = id % width, y = id / width;
    uvec3 phase = (x + uvec3(0u, 67u, 134u) + y * 236u) * 119u;
    vec3 noise = (vec3(phase & 255u) / 128.0 - 1.0) * strength;
    nearest(id, noise * (32.0 / 255.0));
}

void map_x_dither()
{
    uint id = position();
    if (id >= count) return;
    uint x = id % width, y = id / width;
    uvec3 phase = ((x + uvec3(0u, 29u, 58u)) ^ (y * 149u)) * 1234u;
    vec3 noise = (vec3(phase & 511u) / 256.0 - 1.0) * strength;
    nearest(id, noise * (32.0 / 255.0));
}

/* Only the blue-noise entry uses this binding. Four gradient codes share
 * one word so no optional 8-bit storage extension is required. */
layout(std430, binding = 4) readonly buffer BlueNoise {
    uint rgbChannels, gradientWidth, gradientHeight, gradientSize;
    float tile[4096], weights[256];
    uint gradient[];
};

void map_bluenoise()
{
    uint id = position();
    if (id >= count) return;
    uint x = id % width, y = id / width;
    float weight = 1.0;
    if (x < gradientWidth && y < gradientHeight) {
        uint offset = y * gradientWidth + x;
        if (offset < gradientSize) {
            uint word = gradient[offset >> 2u];
            weight = weights[(word >> ((offset & 3u) * 8u)) & 255u];
        }
    }
    uvec3 channel = rgbChannels * uvec3(1u, 2u, 3u);
    uvec3 ix = (x + channel * 17u) & 63u;
    uvec3 iy = (y + channel * 31u) & 63u;
    uvec3 pos = 64u * iy + ix;
    vec3 noise = vec3(tile[pos.x], tile[pos.y], tile[pos.z]);
    nearest(id, (noise * strength * weight) * (32.0 / 255.0));
}

/* Accel: DITHER-FS vulkan-fp32 */
/* Accel: DITHER-ATKINSON vulkan-fp32 */
/* Accel: DITHER-JAJUNI vulkan-fp32 */
/* Accel: DITHER-STUCKI vulkan-fp32 */
/* Accel: DITHER-BURKES vulkan-fp32 */
/* Accel: DITHER-SIERRA1 vulkan-fp32 */
/* Accel: DITHER-SIERRA2 vulkan-fp32 */
/* Accel: DITHER-SIERRA3 vulkan-fp32 */
/* Accel: DITHER-LSO2 vulkan-fp32 */
layout(std430, binding = POINT_TAPS_SLOT) readonly buffer Diffusion {
    uint taps, serpentine, clampPolicy, lso;
    float margin, deadzone2, perturb;
    uint seed;
    int dx[12], dy[12];
    float coefficients[12], adaptive[1536];
    uint phases[4096], positions[4096];
};
layout(std430, binding = 7) buffer ResidualA { float a[]; };
layout(std430, binding = 8) buffer ResidualB { float b[]; };

uint scramble(uint value)
{
    value = (value ^ (value >> 16u)) * 0x7feb352du;
    value = (value ^ (value >> 15u)) * 0x846ca68bu;
    return value ^ (value >> 16u);
}

vec3 tapWeight(uint tap, uint x, uint y, vec3 error)
{
    if (lso != 0u) {
        precise vec3 row = abs(error) * 255.0 + 0.5;
        uvec3 k = tap * 256u + uvec3(min(row, vec3(255.0)));
        return vec3(adaptive[k.r], adaptive[k.g], adaptive[k.b]);
    }
    float w = coefficients[tap];
    if (perturb != 0.0) {
        /* FS pairs share a hash and opposite signs to conserve weight. */
        uint pair = tap & 1u;
        uint h = scramble(scramble(x + seed * 0x9e3779b9u) + y);
        h = scramble(h + (pair + 1u) * 0x9e3779b9u);
        float amplitude = pair == 0u ? perturb * 5.0 : perturb;
        float delta = float(int(h >> 16u) - 32768) * amplitude / 524288.0;
        w += tap < 2u ? delta : -delta;
    }
    return vec3(w);
}

vec3 corrected(vec3 source, vec3 incoming)
{
    if (norm2(incoming) < deadzone2) return source;
    precise vec3 value = source + incoming;
    if (clampPolicy == 3u) return value;
    vec3 lower = vec3(0.0, -chroma, -chroma);
    vec3 upper = chroma == 0.0 ? vec3(1.0) : vec3(1.0, chroma, chroma);
    vec3 lo = min(source, lower), hi = max(source, upper);
    if (clampPolicy == 2u) return clamp(value, lo, hi);
    lo -= margin * (upper - lower);
    hi += margin * (upper - lower);
    /* Soft clamp keeps the direction, including for extended RGB. */
    float scale = 1.0;
    for (int c = 0; c < 3; ++c) {
        if (value[c] < lo[c])
            scale = min(scale, (lo[c] - source[c]) / incoming[c]);
        if (value[c] > hi[c])
            scale = min(scale, (hi[c] - source[c]) / incoming[c]);
    }
    precise vec3 result = source + scale * incoming;
    return result;
}

#ifdef COST_FRAME
uint costLookup(vec3 q)
{
    if (policy == edt && edtInside(q)) return edtQuery(q);
    float best = infinity;
    uint choice = colors;
    uint mask[8];
    candidates(unitPoint(q), mask);
    for (uint w = 0u; w*32u < colors; ++w) {
        uint bits = mask[w];
        while (bits != 0u) {
            uint j = 32u*w + uint(findLSB(bits));
            bits &= bits-1u;
            if (j >= colors) continue;
            float d = norm2((q-colorAt(j))*metric());
            if (d < best) {
                best = d;
                choice = j;
            }
        }
    }
    return choice;
}

void spread(vec3 error, int x, uint y, int row, int rows, int direction)
{
    for (uint k = 0; k < taps; ++k) {
        /* The band scan uses compact two-column LSO2 displacements. */
        int target = row + direction * (lso != 0u && k == 1u ? 2 : dx[k]);
        int col = lso != 0u && k == 5u ? 2 : dy[k];
        if (col == 0 && (target < 0 || target >= rows)) col = 1;
        target = clamp(target,0,rows-1);
        carry[(x+col)%3*6+target] += error * tapWeight(k,uint(x),y,error);
    }
}
#else
void diffuse()
{
    uint id = position();
    uint phase = (step - 1u) & 3u;
    bool second = step > 4u;
    precise vec3 incoming = vec3(0.0);
    if (step == 0u) {
        if (id >= count) return;
    } else {
        /* A phase contains exactly 1024 positions per 64 x 64 tile. */
        uint tileId = id / 1024u, across = (width + 63u) / 64u;
        uint local = positions[phase * 1024u + id % 1024u];
        uint x = (tileId % across) * 64u + local % 64u;
        uint y = (tileId / across) * 64u + local / 64u;
        if (x >= width || y >= count / width) return;
        id = y * width + x;
        for (uint t = 0u; t < taps; ++t) {
            uint sy = y - uint(dy[t]);
            int dir = serpentine != 0u && (sy & 1u) != 0u ? -1 : 1;
            uint sx = x - uint(dir * dx[t]);
            if (sy > y || sx >= width) continue;
            uint s = (sy * width + sx) * 3u;
            /* Earlier phases have switched banks. Same-phase neighbors
             * still read the old bank, independent of scheduling order. */
            bool earlier = phases[(sy & 63u) * 64u + (sx & 63u)] < phase;
            vec3 error = earlier != second
                ? vec3(b[s], b[s + 1u], b[s + 2u])
                : vec3(a[s], a[s + 1u], a[s + 2u]);
            incoming += error * tapWeight(t, sx, sy, error);
        }
    }
    uint p = 3u * id;
    if (omitted(id)) {
        /* An omitted pixel neither receives nor sends error. Initialize
         * both banks once so every later phase can gather unconditionally. */
        if (step == 0u) {
            indexes[id] = keyColor;
            for (uint c = 0u; c < 3u; ++c) {
                a[p + c] = 0.0;
                b[p + c] = 0.0;
            }
        }
        return;
    }
    vec3 source = vec3(pixels[p], pixels[p + 1u], pixels[p + 2u]);
    vec3 q = step == 0u ? source : corrected(source, incoming);
    float minimum = uintBitsToFloat(0x7f800000u);
    uint best = 0u;
    uint mask[8];
    if (policy == edt && edtInside(q)) {
        best = edtQuery(q);
        minimum = norm2((q - colorAt(best)) * metric());
    } else {
        candidates(unitPoint(q), mask);
        for (uint w = 0u; w * 32u < colors; ++w) {
            uint bits = mask[w];
            while (bits != 0u) {
                uint i = w * 32u + uint(findLSB(bits));
                bits &= bits - 1u;
                if (i >= colors) break;
                float d = norm2((q - colorAt(i)) * metric());
                if (policy == edt ? edtCloser(q, i, best, d, minimum) :
                        d < minimum) {
                    minimum = d;
                    best = i;
                }
            }
        }
    }
    /* An invalid intermediate selection affects later pixels. Reject the
     * whole frame instead of repairing one index after propagation. */
    if (isinf(minimum)) atomicOr(indexes[count], 1u);
    vec3 e = isinf(minimum) ? vec3(0.0) : q - colorAt(best);
    if (second) {
        indexes[id] = best;
        /* Only the final cycle owns the comparison plane. The preceding
         * status word is shared by every phase. */
        if (queries != 0u)
            for (uint c = 0; c < 3; ++c)
                indexes[count + 1u + p + c] = floatBitsToUint(q[c]);
    }
    for (uint c = 0u; c < 3u; ++c) {
        if (second || step == 0u) a[p + c] = e[c];
        else b[p + c] = e[c];
    }
}
#endif
