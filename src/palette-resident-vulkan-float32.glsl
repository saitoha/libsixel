/* SPDX-License-Identifier: MIT
 * vulkan-stages: resident_f32
 * Accel: KMEANS-RESIDENT-FLOAT32 vulkan-fp32
 * Accel: HECKBERT-RESIDENT-FLOAT32 vulkan-fp32
 */
#version 450
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require
layout(local_size_x = 128) in;
layout(push_constant) uniform Operation { uint op; };
/* Slots 0..9 share the staged Lloyd ABI. The compacted point count and
 * indirect dispatch dimensions never need to cross the host boundary. */
struct Triplet { float r, g, b; };
layout(std430,binding=0) buffer Points { Triplet point[]; };
layout(std430,binding=1) buffer Weights { float weight[]; };
layout(std430,binding=2) buffer Centers { Triplet center[]; };
layout(std430,binding=3) buffer Members { uint owner[]; };
layout(std430,binding=4) buffer Errors { float residual[]; };
/* The Lloyd tile and sum slots are dead after final center selection.
 * Reuse their storage for expanded RGB and the map's 32-bit results. */
layout(std430,binding=5) buffer Expanded { Triplet expanded[]; };
layout(std430,binding=6) buffer Mapped { uint mapped[]; };
layout(std430,binding=7) buffer State {
    uint done, iterations, invalid;
    float delta;
    uint repairs;
};
layout(std430,binding=9) buffer Params {
    uint count, activeCount, groups, minimum, rounded;
    float threshold;
};
layout(std430,binding=10) readonly buffer Source { uint8_t pixel[]; };
layout(std430,binding=11) readonly buffer Config {
    uint width, height, stride, samples, limit, target, bits, seed;
    uint minimumIter, bytes, representative, snap, cover, soft, grow, capacity;
    uint method, channels, restarts, ward;
    float tolerance, strength;
    double rate;
    uint tones[256], anchors[26];
    float noise[4096];
    uint nativeMode, halfChroma;
} g;
layout(std430,binding=12) writeonly buffer Image { uint8_t idx[]; };
layout(std430,binding=13) buffer Output {
    uint colors, failed;
    uint8_t rgb[];
};
struct Box { uint start, size; double score; };
layout(std430,binding=14) coherent buffer Work {
    uint args[6], bestRun, leaves;
    double objective;
    vec4 axis;
    uvec2 keys[131072];
    Triplet original[65536];
    uint prefix[65536], order[65536], saved[65536];
    Triplet winner[1024];
    Box boxes[1024];
    dvec4 total[1024], distinct[1024], low[1024], high[1024];
    double gap[1024];
    uint peer[1024];
    dvec4 cells[4096];
    dvec4 chosen[26];
};
layout(std430,binding=15) buffer Final { Triplet palette[]; };

vec3 unpackRGB(Triplet v) { return vec3(v.r, v.g, v.b); }
Triplet packRGB(vec3 v) { return Triplet(v.r, v.g, v.b); }
double norm(dvec3 a) { return dot(a, a); }

vec3 loadRGB(uint i)
{
    uint j = 3u * i;
    if (g.bytes != 0u)
        return vec3(pixel[j], pixel[j+1u], pixel[j+2u]) / 255.0;
    vec3 a;
    for (uint k = 0; k < 3; ++k) {
        uint offset = 4u * (j+k);
        uint word = 0u;
        for (uint b = 0; b < 4; ++b)
            word |= uint(pixel[offset+b]) << (8u*b);
        a[k] = uintBitsToFloat(word);
    }
    return a;
}

bool before(vec3 a, vec3 b)
{
    if (a.x != b.x) return a.x < b.x;
    return a.y != b.y ? a.y < b.y : a.z < b.z;
}

void sampleGrid(uint i)
{
    if (i >= g.samples) return;
    uint cols = (g.width + g.stride - 1u) / g.stride;
    vec3 a = loadRGB(((i / cols) * g.width + i % cols) * g.stride);
    if (any(isnan(a)) || any(isinf(a)) ||
            (g.nativeMode == 0u && (any(lessThan(a, vec3(0))) ||
             any(greaterThan(a, vec3(1)))))) {
        atomicOr(failed, 1u);
        a = vec3(0);
    }
    original[i] = packRGB(a);
    uint side = 1u << g.bits;
    uvec3 v = min(uvec3(clamp(a,0.0,1.0)*float(side)),uvec3(side-1u));
    keys[i] = uvec2((v.x * side + v.y) * side + v.z, i);
}

/* A stable merge makes coincident colors and PCA projections deterministic.
 * Heckbert compares the original triplet rather than a quantized key. */
bool lessKey(uvec2 a, uvec2 b, bool projection)
{
    if (projection) {
        if (a.x != b.x && uintBitsToFloat(a.x) != uintBitsToFloat(b.x))
            return uintBitsToFloat(a.x) < uintBitsToFloat(b.x);
    } else if (g.bits == 0u) {
        vec3 x = unpackRGB(original[a.y]), y = unpackRGB(original[b.y]);
        if (x != y) return before(x,y);
    } else if (a.x != b.x) return a.x < b.x;
    return a.y < b.y;
}

void mergeKeys(uint i, uint pass, bool projection)
{
    uint n = projection ? count : g.samples;
    if (i >= n) return;
    uint run = 1u << pass, src = (pass & 1u) * 65536u;
    uint base = i & ~(run-1u), other = base ^ run;
    uint lo = other, hi = min(n, other+run);
    uvec2 k = keys[src+i];
    while (lo < hi) {
        uint mid = (lo+hi)/2u;
        if (lessKey(keys[src+mid], k, projection)) lo = mid+1u;
        else hi = mid;
    }
    keys[65536u-src+min(base,other)+i-base+lo-other] = k;
}

bool starts(uint i, uint src)
{
    if (i == 0u) return true;
    uvec2 a = keys[src+i-1u], b = keys[src+i];
    if (g.bits != 0u) return a.x != b.x;
    return unpackRGB(original[a.y]) != unpackRGB(original[b.y]);
}

void offsets(uint i, uint src)
{
    uint n = 0u;
    for (uint j = i*128u; j < min(g.samples, i*128u+128u); ++j)
        n += uint(starts(j,src));
    prefix[i] = n;
}

void prepare()
{
    uint n = 0u;
    for (uint j = 0; j*128u < g.samples; ++j) {
        uint size = prefix[j];
        prefix[j] = n;
        n += size;
    }
    count = n;
    activeCount = min(n,g.limit);
    groups = (n+511u)/512u;
    minimum = g.minimumIter;
    rounded = 0u;
    threshold = g.tolerance;
    args[0] = (n+255u)/256u;
    args[3] = groups;
    args[1] = args[2] = args[4] = args[5] = 1u;
    objective = 1e100LF;
    if (g.bits == 0u && g.nativeMode == 0u && n > 256u) {
        failed = 1u;
        activeCount = 0u;
    }
    colors = min(n,g.target);
}

void compactGrid(uint i, uint src)
{
    if (i*128u >= g.samples) return;
    uint dest = prefix[i];
    for (uint j = i*128u; j < min(g.samples, i*128u+128u); ++j) {
        if (!starts(j,src)) continue;
        dvec3 sum = dvec3(0);
        uint end = j;
        do {
            sum += dvec3(unpackRGB(original[keys[src+end].y]));
            ++end;
        } while (end < g.samples && !starts(end,src));
        weight[dest] = float(end-j);
        point[dest] = g.bits == 0u ? original[keys[src+j].y] :
            packRGB(vec3(sum)/weight[dest]);
        order[dest] = dest;
        ++dest;
    }
}

/* Mirror the resident 64-point PCA reduction and the bucket jitter stream.
 * The ordered points and moments stay intact across all restarts. */
void principalAxis()
{
    vec4 mass = vec4(0);
    vec3 diag = vec3(0), off = vec3(0);
    for (uint i = 0; i < count; i += 64u) {
        vec4 m = vec4(0);
        vec3 d = vec3(0), c = vec3(0);
        for (uint j = i; j < min(i+64u,count); ++j) {
            vec3 x = unpackRGB(point[j]) - 0.5;
            m += vec4(x,1)*weight[j];
            d += x*x*weight[j];
            c += x*x.yzx*weight[j];
        }
        mass += m;
        diag += d;
        off += c;
    }
    diag -= mass.xyz * mass.xyz / mass.w;
    off -= mass.xyz * mass.yzx / mass.w;
    vec3 a = vec3(1);
    for (uint k = 0; k < 16u; ++k) {
        vec3 q = diag*a + off*a.yzx + off.zxy*a.zxy;
        if (dot(q,q) == 0.0) break;
        a = normalize(q);
    }
    axis = vec4(a,mass.w);
}

void seedCenters(uint run, uint src)
{
    done = iterations = repairs = 0u;
    delta = 0;
    uint cursor = 0u, rng = g.seed + run * 0x9e3779b9u;
    if (rng == 0u) rng = 1u;
    float cumulative = 0;
    for (uint c = 0; c < activeCount; ++c) {
        float end = axis.w * float(c+1u) / float(activeCount);
        if (run != 0u && c+1u < activeCount) {
            rng ^= rng << 13u;
            rng ^= rng >> 17u;
            rng ^= rng << 5u;
            float jitter = float(rng >> 8u) / 16777216.0 - 0.5;
            end += (0.75*jitter) * (axis.w/float(activeCount));
        }
        vec4 sum = vec4(0);
        while (cursor < count && cumulative < end) {
            uint j = keys[src+cursor++].y;
            sum += vec4(unpackRGB(point[j]),1)*weight[j];
            cumulative += weight[j];
        }
        center[c] = sum.w > 0 ? packRGB(sum.xyz/sum.w) :
            point[keys[src+cursor-1u].y];
    }
}

/* Accel: KMEANS-RESIDENT-OBJECTIVE vulkan-fp32 */
void score(uint run)
{
    double value = 0.0;
    for (uint j = 0u; j < count; ++j) value += double(residual[j]);
    if (value < objective) {
        bestRun = run;
        objective = value;
    }
}

double cost(dvec4 sum, double square)
{
    return max(0.0LF, square - dot(sum.xyz,sum.xyz)/sum.w);
}

/* A single workgroup owns a split. The working set is a permutation of
 * distinct colors. Padding lives in the unused restart snapshot, so no
 * sort can overwrite a neighboring box. Break ties by original RGB order. */
shared uint selectedBox, splitAxis, sortSize;
shared dvec4 moments[128];
shared double squares[128];
shared vec3 minima[128], maxima[128];

bool axisBefore(uint i, uint j)
{
    if (i == 0xffffffffu || j == 0xffffffffu) return i < j;
    vec3 a = unpackRGB(point[i]), b = unpackRGB(point[j]);
    if (a[splitAxis] != b[splitAxis]) return a[splitAxis] < b[splitAxis];
    return before(a,b);
}

void splitBox(uint n)
{
    uint lane = gl_LocalInvocationIndex;
    if (failed != 0u || n >= activeCount || count <= g.target) return;
    if (lane == 0u) {
        uint pick = 0u;
        if (n == 1u) boxes[0] = Box(0u,count,0.0LF);
        for (uint i = 1u; i < n; ++i) {
            Box a = boxes[i], b = boxes[pick];
            if (a.size > 1u && (b.size == 1u || a.score > b.score ||
                (a.score == b.score && a.start < b.start))) pick = i;
        }
        selectedBox = pick;
        sortSize = 1u << uint(findMSB(boxes[pick].size-1u)+1);
    }
    memoryBarrierBuffer();
    barrier();
    Box b = boxes[selectedBox];
    vec3 scale = g.halfChroma != 0u ? vec3(1,0.5,0.5) : vec3(1);
    vec3 lo = vec3(1e30), hi = -lo;
    dvec4 sum = dvec4(0);
    double sq = 0;
    for (uint j = lane; j < sortSize; j += 128u) {
        if (j >= b.size) {
            saved[j] = 0xffffffffu;
            continue;
        }
        uint k = order[b.start+j];
        saved[j] = k;
        vec3 x = unpackRGB(point[k])*scale;
        lo = min(lo,x);
        hi = max(hi,x);
        sum += dvec4(x,1)*weight[k];
        sq += norm(x)*weight[k];
    }
    minima[lane] = lo;
    maxima[lane] = hi;
    moments[lane] = sum;
    squares[lane] = sq;
    memoryBarrierBuffer();
    barrier();
    if (lane == 0u) {
        for (uint j = 1; j < min(b.size,128u); ++j) {
            lo = min(lo,minima[j]);
            hi = max(hi,maxima[j]);
            sum += moments[j];
            sq += squares[j];
        }
        vec3 span = hi-lo;
        splitAxis = span.y > span.x ? 1u : 0u;
        if (span.z > span[splitAxis]) splitAxis = 2u;
    }
    barrier();
    for (uint width = 2u; width <= sortSize; width *= 2u) {
        for (uint step = width/2u; step > 0u; step /= 2u) {
            for (uint i = lane; i < sortSize/2u; i += 128u) {
                uint j = 2u*i-(i & (step-1u));
                uint a = saved[j], z = saved[j+step];
                if (axisBefore(z,a) != ((j & width) != 0u)) {
                    saved[j] = z;
                    saved[j+step] = a;
                }
            }
            memoryBarrierBuffer();
            barrier();
        }
    }
    for (uint j = lane; j < b.size; j += 128u) order[b.start+j] = saved[j];
    if (lane != 0u) return;
    dvec4 left = dvec4(0);
    double leftSq = 0;
    double best = 1e100LF, second = best;
    for (uint i = 1u; i < b.size; ++i) {
        uint k = saved[i-1u];
        vec3 a = unpackRGB(point[k])*scale;
        left += dvec4(a,1)*weight[k];
        leftSq += norm(a)*weight[k];
        double l = i == 1u ? 0.0LF : cost(left,leftSq);
        double r = i+1u == b.size ? 0.0LF : cost(sum-left,sq-leftSq);
        if (l+r < best) {
            second = best;
            best = l+r;
            boxes[selectedBox] = Box(b.start,i,l);
            boxes[n] = Box(b.start+i,b.size-i,r);
        } else second = min(second,l+r);
    }
    if (second-best <= 1e-12LF*sum.w && count != activeCount &&
            g.nativeMode == 0u) failed = 1u;
}

void clearStats(uint k)
{
    total[k] = distinct[k] = dvec4(0);
    low[k] = dvec4(1e30);
    high[k] = -low[k];
}

void addPoint(uint k, uint j)
{
    dvec4 x = dvec4(unpackRGB(point[j]),1);
    total[k] += x*weight[j];
    distinct[k] += x;
    low[k] = min(low[k],x);
    high[k] = max(high[k],x);
}

void emitBoxes(uint i)
{
    if (i >= activeCount || failed != 0u) return;
    if (count <= g.target) {
        clearStats(i);
        addPoint(i,i);
        return;
    }
    if (activeCount == 1u) {
        clearStats(0u);
        for (uint j = 0; j < count; ++j) addPoint(0u,j);
        return;
    }
    Box b = boxes[i];
    uint rank = 0u;
    for (uint j = 0; j < activeCount; ++j) {
        Box other = boxes[j];
        if (other.score > b.score || (other.score == b.score &&
                other.start < b.start)) ++rank;
    }
    clearStats(rank);
    for (uint j = b.start; j < b.start+b.size; ++j)
        addPoint(rank,order[j]);
}

/* Accel: PALETTE-WARD-RESIDENT vulkan-fp32
 * Merge weighted moments in stable slot order. The distinct population
 * and extrema remain available for all three representative policies. */
void collect(uint i)
{
    if (i >= activeCount || failed != 0u) return;
    clearStats(i);
    for (uint j = 0; j < count; ++j)
        if (owner[j] == i) addPoint(i,j);
}

void wardRow(uint i)
{
    if (i >= activeCount || failed != 0u) return;
    double best = 1e100LF;
    uint index = i;
    dvec4 a = total[i];
    if (a.w > 0) {
        for (uint j = i+1u; j < activeCount; ++j) {
            dvec4 b = total[j];
            if (b.w == 0) continue;
            double d = norm(a.xyz/a.w-b.xyz/b.w) * (a.w*b.w/(a.w+b.w));
            if (d < best) {
                best = d;
                index = j;
            }
        }
    }
    gap[i] = best;
    peer[i] = index;
}

void wardMerge(uint pass)
{
    if (failed != 0u || pass+g.target >= activeCount) return;
    uint i = 0u;
    for (uint j = 1u; j < activeCount; ++j)
        if (gap[j] < gap[i]) i = j;
    uint k = peer[i];
    if (k == i) {
        failed = 1u;
        return;
    }
    total[i] += total[k];
    distinct[i] += distinct[k];
    low[i] = min(low[i],low[k]);
    high[i] = max(high[i],high[k]);
    total[k] = dvec4(0);
}

void compress()
{
    if (failed != 0u) return;
    uint n = 0u;
    for (uint k = 0; k < activeCount; ++k) {
        if (total[k].w == 0) continue;
        total[n] = total[k];
        distinct[n] = distinct[k];
        low[n] = low[k];
        high[n] = high[k];
        ++n;
    }
    activeCount = n;
    if (n != colors) failed = 1u;
}

void refine(uint i)
{
    if (i >= count || failed != 0u) return;
    double best = 1e100LF;
    uint pick = 0u;
    for (uint k = 0; k < activeCount; ++k) {
        dvec4 t = total[k];
        if (t.w == 0) continue;
        double d = norm(dvec3(unpackRGB(point[i]))-t.xyz/t.w);
        if (d < best) {
            best = d;
            pick = k;
        }
    }
    owner[i] = pick;
}

/* Accel: KMEANS-RESIDENT-SNAP vulkan-fp32 */
float snapTone(float value)
{
    double x = double(value)*255.0LF;
    uint t = g.tones[0];
    if (g.snap == 1u) {
        for (uint j = 1; j < 256u; ++j) {
            uint u = g.tones[j];
            if (u == t) continue;
            if (2.0LF*x <= double(t+u)) break;
            t = u;
        }
    } else t = g.tones[uint(clamp(x+0.5LF,0.0LF,255.0LF))];
    return float((1.0LF-g.rate)*double(value)+g.rate*(double(t)/255.0LF));
}

void publish(uint i)
{
    if (i >= colors || failed != 0u) return;
    vec3 v;
    if (g.bits != 0u && g.ward == 0u) v = unpackRGB(center[i]);
    else {
        dvec4 t = total[i];
        if (g.representative == 1u) t = low[i]+high[i];
        if (g.representative == 2u) t = distinct[i];
        v = vec3(t.xyz/t.w);
    }
    if (g.snap != 0u)
        for (uint k = 0; k < 3; ++k) v[k] = snapTone(v[k]);
    palette[i] = packRGB(v);
}

/* Accel: KMEANS-RESIDENT-COVER vulkan-fp32 */
double distanceToPalette(dvec3 a)
{
    double best = 1e100LF;
    for (uint i = 0u; i < colors; ++i)
        best = min(best,norm(a-unpackRGB(palette[i])));
    return best;
}

void coverage()
{
    if (failed != 0u) return;
    if (g.soft != 0u) {
        for (uint i = 0u; i < 4096u; ++i) cells[i] = dvec4(0);
        for (uint i = 0u; i < g.samples; ++i) {
            vec3 v = unpackRGB(original[i]);
            uvec3 b = min(uvec3(v*16.0),uvec3(15u));
            cells[b.x*256u+b.y*16u+b.z] += dvec4(v,1);
        }
    }
}

void coverageCell(uint i)
{
    /* Require the same support as the native CPU/Metal candidate cells. */
    if (failed != 0u || cells[i].w < double(max(2u,g.samples/1024u))) {
        cells[i] = dvec4(0);
        return;
    }
    dvec3 mean = cells[i].xyz/cells[i].w;
    cells[i] = dvec4(mean,distanceToPalette(mean));
}

void selectAnchor(uint k)
{
    if (failed != 0u) return;
    const double nearSq = 1728.0LF/65025.0LF;
    if (g.soft != 0u) {
        uint best = 0u;
        for (uint i = 1u; i < 4096u; ++i)
            if (cells[i].w > cells[best].w) best = i;
        chosen[k] = cells[best];
        if (chosen[k].w > nearSq) {
            for (uint i = 0u; i < 4096u; ++i)
                cells[i].w = min(cells[i].w,norm(chosen[k].xyz-cells[i].xyz));
        }
    } else {
        uint v = g.anchors[k];
        dvec3 a = dvec3(v>>16u,(v>>8u)&255u,v&255u)/255.0LF;
        chosen[k] = dvec4(a,distanceToPalette(a));
    }
}

void repair(uint k, bool grow)
{
    const double nearSq = 1728.0LF/65025.0LF;
    if (failed != 0u || chosen[k].w <= nearSq) return;
    dvec3 a = chosen[k].xyz;
    if (grow) {
        if (colors < g.capacity) palette[colors++] = packRGB(vec3(a));
        return;
    }
    double limit = distanceToPalette(a);
    if (limit <= nearSq) return;
    uint left = 0u, right = 0u;
    double best = 0.5LF*limit;
    for (uint i = 0u; i < colors; ++i)
        for (uint j = i+1u; j < colors; ++j) {
            double d = norm(dvec3(unpackRGB(palette[i]))-unpackRGB(palette[j]));
            if (d < best) {
                best = d;
                left = i;
                right = j;
            }
        }
    if (left != right) {
        palette[left] = packRGB(0.5*(unpackRGB(palette[left])+
            unpackRGB(palette[right])));
        palette[right] = packRGB(vec3(a));
    }
}

void applyColor(uint i)
{
    if (i >= g.width*g.height) return;
    if (failed != 0u || colors == 0u) {
        idx[i] = uint8_t(0);
        return;
    }
    if (mapped[i] < colors) {
        idx[i] = uint8_t(mapped[i]);
        return;
    }
    /* The point map flags inconclusive distances with 256. Repeat only
     * these nearest-neighbor queries in binary64 before publication. */
    uint x = i%g.width, y = i/g.width;
    vec3 shift = vec3(0);
    if (g.method == 1u) {
        uvec3 phase = (x+uvec3(0u,67u,134u)+y*236u)*119u;
        shift = vec3(phase&255u)/128.0-1.0;
    } else if (g.method == 2u) {
        uvec3 phase = ((x+uvec3(0u,29u,58u))^(y*149u))*1234u;
        shift = vec3(phase&511u)/256.0-1.0;
    } else if (g.method == 3u) {
        uvec3 c = g.channels*uvec3(1u,2u,3u);
        uvec3 pos = 64u*((y+c*31u)&63u)+((x+c*17u)&63u);
        shift = vec3(g.noise[pos.x],g.noise[pos.y],g.noise[pos.z]);
    }
    precise vec3 query = loadRGB(i)+(shift*g.strength)*(32.0/255.0);
    double best = 1e100LF;
    uint winnerIndex = 0u;
    for (uint j = 0u; j < colors; ++j) {
        double d = norm(dvec3(query)-unpackRGB(palette[j]));
        if (d < best) {
            best = d;
            winnerIndex = j;
        }
    }
    idx[i] = uint8_t(winnerIndex);
}

/* Accel: BODY-RESIDENT vulkan-fp32
 * Pre-encode the native RGB101 register as its reversible byte so that the
 * shared byte writer emits precisely the half-up FP32 definition. */
void bodyColor(uint i)
{
    if (i >= colors || failed != 0u) return;
    vec3 v = unpackRGB(palette[i]);
    for (uint c = 0u; c < 3u; ++c) {
        uint tone = uint(clamp(double(v[c])*100.0LF+0.5LF,0.0LF,100.0LF));
        rgb[3u*i+c] = uint8_t((tone*255u+50u)/100u);
    }
}

void resident_f32()
{
    uint i = (gl_WorkGroupID.y*gl_NumWorkGroups.x+gl_WorkGroupID.x) *
        128u+gl_LocalInvocationIndex;
    uint pass = op>>8u;
    switch (op&255u) {
    case 0u:
        if (i == 0u) {
            failed = invalid = 0u;
            colors = 0u;
        }
        break;
    case 1u: sampleGrid(i); break;
    case 2u: mergeKeys(i,pass,false); break;
    case 3u: offsets(i,pass); break;
    case 4u: if (i == 0u) prepare(); break;
    case 5u: compactGrid(i,pass); break;
    case 6u: if (i == 0u) principalAxis(); break;
    case 7u:
        if (i < count)
            keys[i] = uvec2(floatBitsToUint(dot(unpackRGB(point[i]),axis.xyz)),i);
        break;
    case 8u: mergeKeys(i,pass,true); break;
    case 9u: if (i == 0u) seedCenters(pass>>1u,(pass&1u)*65536u); break;
    case 10u: if (i == 0u) done = 0u; break;
    case 11u: if (i == 0u) score(pass); break;
    case 12u:
        if (bestRun == pass) {
            if (i < activeCount) winner[i] = center[i];
            if (i < count) saved[i] = owner[i];
        }
        break;
    case 13u:
        if (i < activeCount) center[i] = winner[i];
        if (i < count) owner[i] = saved[i];
        break;
    case 14u: splitBox(pass); break;
    case 15u: emitBoxes(i); break;
    case 16u: collect(i); break;
    case 17u: wardRow(i); break;
    case 18u: if (i == 0u) wardMerge(pass); break;
    case 19u: if (i == 0u) compress(); break;
    case 20u: refine(i); break;
    case 21u:
        if (i == 0u) {
            failed |= invalid;
            /* All later dispatches are already recorded. Supply a valid
             * dummy register on decline, even for the shared body writer.
             * Validate empty Lloyd slots before parallel publication. */
            if (failed == 0u && g.ward != 0u)
                for (uint j = 0; j < colors; ++j)
                    if (total[j].w == 0.0LF) failed = 1u;
            if (failed != 0u) {
                colors = 1u;
                palette[0] = packRGB(vec3(0));
                rgb[0] = rgb[1] = rgb[2] = uint8_t(0);
            }
        }
        break;
    case 22u: publish(i); break;
    case 23u: if (i == 0u) coverage(); break;
    case 24u: coverageCell(i); break;
    case 25u: if (i == 0u) selectAnchor(pass); break;
    case 26u: if (i == 0u) repair(pass,true); break;
    case 27u: if (i == 0u) repair(pass,false); break;
    case 28u: applyColor(i); break;
    case 29u: bodyColor(i); break;
    case 32u:
        if (i == 0u)
            for (uint k = 0; k < 4; ++k)
                rgb[k] = uint8_t(count >> (8u*k));
        break;
    case 30u:
        if (i < g.width*g.height) expanded[i] = packRGB(loadRGB(i));
        break;
    case 31u:
        if (i == 0u && mapped[g.width*g.height] != 0u) failed = 1u;
        break;
    }
}
