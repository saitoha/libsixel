#version 450
/* SPDX-License-Identifier: MIT
 * vulkan-stages: convert_colors refresh_activity keep_frame cost_frame
 * vulkan-companion: dither-point-vulkan-float32.glsl
 */
#extension GL_EXT_shader_8bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require
layout(local_size_x = 128) in;
layout(push_constant) uniform Pass { uint step; };
layout(std430, binding = 0) readonly buffer Params {
    uint width, height, space, linear, columns, rows;
    double decode[256];
    float gray[768];
};
layout(std430, binding = 1) readonly buffer Bytes { uint8_t rgb[]; };
layout(std430, binding = 1) readonly buffer Native { float src[]; };
layout(std430, binding = 2) writeonly buffer Output { float dst[]; };
layout(std430, binding = 2) writeonly buffer Mask { uint bits[]; };
layout(std430, binding = 3) buffer Luma { uint8_t luma[]; };
layout(std430, binding = 4) buffer Grid { uint8_t coarse[]; };
layout(std430, binding = 5) buffer Scratch { uint8_t temp[]; };

uint index1d()
{
    return (gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x)
        * 128u + gl_LocalInvocationIndex;
}

/* GLSL has no binary64 log or exp. Reduce to a short interval before
 * evaluation to preserve rounding through the opponent-axis subtraction. */
const double ln2 = 0.69314718055994530942LF;
double logarithm(double x)
{
    int e;
    double m = frexp(x, e);
    if (m < 0.7071067811865475LF) { m *= 2.0LF; --e; }
    double t = (m - 1.0LF) / (m + 1.0LF);
    double a = 0.0LF;
    for (int k = 21; k >= 1; k -= 2) a = 1.0LF / double(k) + t*t*a;
    return double(e) * ln2 + 2.0LF * t * a;
}

double exponential(double x)
{
    int k = int(round(x / ln2));
    double d = x - double(k) * ln2;
    double a = 1.0LF;
    for (int i = 14; i > 0; --i) a = 1.0LF + d * a / double(i);
    return ldexp(a, k);
}

double encode(double v)
{
    double a = abs(v);
    if (a <= 0.0031308LF) return v * 12.92LF;
    return sign(v) * (1.055LF * exponential(logarithm(a) / 2.4LF) - 0.055LF);
}

double root(double x)
{
    if (x == 0.0LF) return x;
    double a = double(pow(float(x), 1.0 / 3.0));
    for (int i = 0; i < 2; ++i) a = (2.0LF*a + x/(a*a)) / 3.0LF;
    return a;
}

double lab_f(double x)
{
    return x > 216.0LF/24389.0LF ? root(x) :
        (24389.0LF/27.0LF*x + 16.0LF)/116.0LF;
}

const double c = 0.6427876096865394LF, s = 0.7660444431189780LF;
const double xn = 1.12LF * 0.95047LF - 0.12LF * 1.08883LF;

dvec3 forward_color(dvec3 v)
{
    if (space <= 1u) return v;
    if (space == 2u) {
        dvec3 t = dvec3(
            root(dot(v, dvec3(0.4122214708LF,0.5363325363LF,0.0514459929LF))),
            root(dot(v, dvec3(0.2119034982LF,0.6806995451LF,0.1073969566LF))),
            root(dot(v, dvec3(0.0883024619LF,0.2817188376LF,0.6299787005LF))));
        return dvec3(
            dot(t, dvec3(0.2104542553LF,0.7936177850LF,-0.0040720468LF)),
            dot(t, dvec3(1.9779984951LF,-2.4285922050LF,0.4505937099LF)),
            dot(t, dvec3(0.0259040371LF,0.7827717662LF,-0.8086757660LF)));
    }
    double x = dot(v,dvec3(0.4124564LF,0.3575761LF,0.1804375LF));
    double y = dot(v,dvec3(0.2126729LF,0.7151522LF,0.0721750LF));
    double z = dot(v,dvec3(0.0193339LF,0.1191920LF,0.9503041LF));
    double fx = lab_f(space == 5u ? (1.12LF*x-0.12LF*z)/xn : x/0.95047LF);
    double fy = lab_f(y), fz = lab_f(z/1.08883LF);
    double l = 116.0LF*fy - 16.0LF;
    double a = 500.0LF*(fx-fy), b = 200.0LF*(fy-fz);
    if (space == 4u) return dvec3(l/100.0LF, a/128.0LF, b/128.0LF);
    double e = a*c+b*s, f = 1.14LF*(b*c-a*s);
    double g = sqrt(e*e+f*f);
    double gain = g == 0.0LF ? 0.0LF :
        0.225LF * logarithm(1.0LF+0.06LF*g)/g;
    return dvec3(3.2522LF*logarithm(1.0LF+0.0036LF*l),
        gain*(c*e-s*f), gain*(s*e+c*f));
}

/* Accel: COLORSPACE-NAMED-FLOAT32 vulkan-fp32 */
/* Accel: COLORSPACE-OKLAB-FLOAT32 vulkan-fp32 */
/* Accel: COLORSPACE-SRGB-FLOAT32 vulkan-fp32 */
void convert_colors()
{
    uint i = index1d();
    if (i >= width*height) return;
    uint at = i*3u;
    if (linear != 0u) {
        for (uint k = 0; k < 3; ++k) dst[at+k] = float(encode(src[at+k]));
        return;
    }
    uint r = uint(rgb[at]), g = uint(rgb[at+1]), b = uint(rgb[at+2]);
    if (r == g && g == b) {
        for (uint k = 0; k < 3; ++k) dst[at+k] = gray[r*3u+k];
        return;
    }
    dvec3 value = forward_color(dvec3(decode[r], decode[g], decode[b]));
    for (uint k = 0; k < 3; ++k) dst[at+k] = float(value[k]);
}

double undo_lab(double f)
{
    return f > 6.0LF/29.0LF ? f*f*f :
        (116.0LF*f - 16.0LF) * (27.0LF/24389.0LF);
}

dvec3 to_linear(dvec3 q)
{
    if (space == 1u) return q;
    if (space == 2u) {
        dvec3 t = dvec3(q.x+0.3963377774LF*q.y+0.2158037573LF*q.z,
            q.x-0.1055613458LF*q.y-0.0638541728LF*q.z,
            q.x-0.0894841775LF*q.y-1.2914855480LF*q.z);
        t = t*t*t;
        return dvec3(
            dot(t,dvec3(4.0767416621LF,-3.3077115913LF,0.2309699292LF)),
            dot(t,dvec3(-1.2684380046LF,2.6097574011LF,-0.3413193965LF)),
            dot(t,dvec3(-0.0041960863LF,-0.7034186147LF,1.7076147010LF)));
    }
    double l = q.x*100.0LF, a = q.y*128.0LF, b = q.z*128.0LF;
    if (space == 5u) {
        double len = length(q.yz);
        double gain = len == 0.0LF ? 0.0LF :
            (exponential(len/0.225LF)-1.0LF)/(0.06LF*len);
        double e = gain*(q.y*c+q.z*s), f = gain*(q.z*c-q.y*s)/1.14LF;
        a = c*e-s*f;
        b = s*e+c*f;
        l = (exponential(q.x/3.2522LF)-1.0LF)/0.0036LF;
    }
    double fy = (l+16.0LF)/116.0LF;
    double x = undo_lab(fy+a/500.0LF)*(space == 5u ? xn : 0.95047LF);
    double z = undo_lab(fy-b/200.0LF)*1.08883LF;
    if (space == 5u) x = (x+0.12LF*z)/1.12LF;
    dvec3 xyz = dvec3(x,undo_lab(fy),z);
    return dvec3(dot(xyz,dvec3(3.2404542LF,-1.5371385LF,-0.4985314LF)),
        dot(xyz,dvec3(-0.9692660LF,1.8760108LF,0.0415560LF)),
        dot(xyz,dvec3(0.0556434LF,-0.2040259LF,1.0572252LF)));
}

/* Accel: REFRESH-ACTIVITY vulkan-fp32 */
/* One invocation per clipped 4x4 tile, followed by two blur passes. */
void reduce_tile(uint gid)
{
    if (gid >= columns * rows) return;
    uint x0 = (gid % columns) * 4u, y0 = (gid / columns) * 4u;
    uint x1 = min(x0 + 4u, width), y1 = min(y0 + 4u, height);
    uint sum = 0u;
    for (uint y = y0; y < y1; ++y) {
        uint a = (y - uint(y > 0u)) * width;
        uint b = min(y + 1u, height - 1u) * width;
        uint r = y * width;
        for (uint x = x0; x < x1; ++x) {
            uint left = x - uint(x > 0u), right = min(x + 1u, width - 1u);
            int dx = int(luma[a + right]) + 2 * int(luma[r + right]) +
                int(luma[b + right]) - int(luma[a + left]) -
                2 * int(luma[r + left]) - int(luma[b + left]);
            int dy = int(luma[a + left]) + 2 * int(luma[a + x]) +
                int(luma[a + right]) - int(luma[b + left]) -
                2 * int(luma[b + x]) - int(luma[b + right]);
            sum += uint(abs(dx) + abs(dy) + 4) / 8u;
        }
    }
    uint count = (x1 - x0) * (y1 - y0);
    coarse[gid] = uint8_t((sum + count / 2u) / count);
}

void blur_tile(uint gid, bool vertical)
{
    if (gid >= columns * rows) return;
    int x = int(gid % columns), y = int(gid / columns);
    int position = vertical ? y : x;
    int maximum = int(vertical ? rows : columns) - 1;
    uint stride = vertical ? columns : 1u;
    uint base = vertical ? uint(x) : uint(y) * columns;
    uint sum = 0u;
    for (int tap = -4; tap <= 4; ++tap) {
        uint j = base + uint(clamp(position + tap, 0, maximum)) * stride;
        sum += vertical ? uint(temp[j]) : uint(coarse[j]);
    }
    if (vertical) coarse[gid] = uint8_t((sum + 4u) / 9u);
    else temp[gid] = uint8_t((sum + 4u) / 9u);
}

bool active_tile(uint gid)
{
    uint x = gid & 63u, y = gid >> 6u;
    uint x0 = x * columns / 64u, y0 = y * rows / 64u;
    uint x1 = max(x0 + 1u, (x + 1u) * columns / 64u);
    uint y1 = max(y0 + 1u, (y + 1u) * rows / 64u);
    uint minimum = 255u;
    for (uint j = y0; j < y1; ++j)
        for (uint i = x0; i < x1; ++i)
            minimum = min(minimum, uint(coarse[j * columns + i]));
    return minimum >= 8u;
}

void refresh_activity()
{
    uint gid = index1d();
    if (step == 0u) {
        if (gid >= width * height) return;
        uint at = 3u * gid;
        dvec3 q = dvec3(src[at], src[at+1], src[at+2]);
        if (space != 0u) {
            q = to_linear(q);
            q = dvec3(encode(q.x), encode(q.y), encode(q.z));
        }
        uvec3 v = uvec3(clamp(q, 0.0LF, 1.0LF) * 255.0LF + 0.5LF);
        luma[gid] = uint8_t((54u*v.x+183u*v.y+19u*v.z+128u) >> 8u);
    } else if (step == 1u) reduce_tile(gid);
    else if (step <= 3u) blur_tile(gid, step == 3u);
    else if (gid < 128u) {
        uint mask = 0u;
        for (uint i = 0u; i < 32u; ++i)
            if (active_tile(32u * gid + i)) mask |= 1u << i;
        bits[gid] = mask;
    }
}

/* The retained history is in emitted gamma byte codes, independent of
 * the search space. Partial images use their canvas origin for history
 * and frame-local coordinates for the refresh schedule. */
layout(std430, binding = 2) readonly buffer Palette { float entry[]; };
layout(std430, binding = 3) readonly buffer Schedule {
    uint stride, origin, threshold, tiled;
    uint colors, lumaWeight, queryOffset, compareQuery;
    float chromaWeight;
    uint byteWeight, diffuseKept, segments;
    uint activity[128];
    uint8_t levels[4096];
    uint8_t wire[768];
};
layout(std430, binding = 4) readonly buffer History { uint8_t history[]; };
layout(std430, binding = 5) readonly buffer Validity { uint8_t valid[]; };
layout(std430, binding = 6) buffer Decisions { uint mapped[]; };
layout(std430, binding = 7) writeonly buffer Paint { uint8_t outputIndex[]; };
layout(std430, binding = 8) writeonly buffer Skip { uint8_t skip[]; };

uint limit_at(uint x, uint y, dvec3 gap)
{
    if (tiled == 0u) return threshold;
    uint code = uint(levels[(y & 63u)*64u+(x & 63u)]);
    if (tiled == 1u || code == 255u) return min(code, threshold);
    uint flags = code & 192u;
    code &= 63u;
    uint cell = (((y+1u)*64u-1u)/height)*64u+((x+1u)*64u-1u)/width;
    if ((activity[cell/32u] & (1u << (cell & 31u))) != 0u) {
        if ((flags & 128u) != 0u) code = 8u;
        if ((flags & 64u) != 0u && (tiled == 2u ||
                abs(dot(gap,dvec3(54,183,19))) <= 1024.0LF/255.0LF))
            code = 16u;
    }
    return min(code,threshold);
}

dvec3 work_code(uvec3 code)
{
    return forward_color(dvec3(decode[code.x],decode[code.y],decode[code.z]));
}

/* A binary32 reciprocal multiply can round 107/255 one ULP above
 * the CPU quotient. That is enough to cross the four-code refresh
 * threshold. Divide in binary64 before rounding once to binary32. */
vec3 unitBytes(uvec3 code)
{
    return vec3(dvec3(code)/255.0LF);
}

void keep_frame()
{
    uint i = index1d();
    if (i >= width*height) return;
    /* Read the exact final query before testing history. A point lookup
     * may have marked an ambiguous rank with 256. Resolve it in the same
     * metric as the host recheck, even on newly exposed canvas pixels. */
    uint offset = queryOffset + 3u*i;
    dvec3 query = dvec3(uintBitsToFloat(mapped[offset]),
                        uintBitsToFloat(mapped[offset+1u]),
                        uintBitsToFloat(mapped[offset+2u]));
    uint index = mapped[i];
    if (index >= colors) {
        double best = 1e100LF;
        for (uint c = 0; c < colors; ++c) {
            uint p = 3u*c;
            dvec3 color = dvec3(entry[p],entry[p+1u],entry[p+2u]);
            precise dvec3 delta = (query-color) *
                dvec3(lumaWeight,chromaWeight,chromaWeight);
            precise double d = delta.x*delta.x + delta.y*delta.y +
                delta.z*delta.z;
            if (d < best) {
                best = d;
                index = c;
            }
        }
        if (index >= colors) {
            atomicOr(mapped[width*height], 1u);
            return;
        }
    }
    outputIndex[i] = uint8_t(index);
    skip[i] = uint8_t(0);
    uint x = i % width, y = i / width;
    uint pos = origin + y*stride + x;
    if (uint(valid[pos]) == 0u) return;
    uint a = 3u*i, b = 3u*pos, j = 3u*index;
    uvec3 old = uvec3(history[b],history[b+1],history[b+2]);
    uvec3 paint = uvec3(wire[j],wire[j+1],wire[j+2]);
    dvec3 q = compareQuery != 0u ? query :
        dvec3(src[a],src[a+1],src[a+2]);
    dvec3 gamma = q;
    if (space != 0u) {
        dvec3 v = to_linear(q);
        gamma = dvec3(encode(v.x),encode(v.y),encode(v.z));
    }
    dvec3 gap = gamma - dvec3(unitBytes(old));
    uint limit = limit_at(x,y,gap);
    if (all(lessThanEqual(abs(gap), dvec3(double(limit)/255.0LF)))) {
        skip[i] = uint8_t(any(notEqual(gap,dvec3(0))) ? 3 : 1);
        return;
    }
    /* Keep on a distance tie. A named workspace requires agreement
     * in both the emitted colors and the original working geometry. */
    dvec3 diff = gamma - dvec3(unitBytes(paint));
    if (dot(gap,gap) > dot(diff,diff)) return;
    if (space != 0u) {
        gap = q - work_code(old);
        diff = q - work_code(paint);
        if (dot(gap,gap) > dot(diff,diff)) return;
    }
    skip[i] = uint8_t(1);
}

/* One lane owns a staggered segment of a SIXEL band. Walk its columns
 * alternately down and up so a painted register can be reused locally.
 * Warm-up columns establish carry without writing another lane's pixels. */
#define COST_FRAME
#define luma mapLuma
/* Private to the invocation, shared by the scan and its tap loop. */
vec3 carry[18];
uint costLookup(vec3 q);
vec3 corrected(vec3 source, vec3 incoming);
void spread(vec3 error, int x, uint y, int row, int rows, int direction);

vec3 costGamma(vec3 q)
{
    if (space == 0u) return q;
    vec3 v = vec3(to_linear(dvec3(q)));
    vec3 a = abs(v);
    return sign(v)*mix(1.055*pow(a,vec3(1.0/2.4))-0.055,
                       12.92*a, lessThanEqual(a,vec3(0.0031308)));
}

vec3 targetAt(uint i)
{
    return vec3(src[i*3u],src[i*3u+1u],src[i*3u+2u]);
}

vec3 painted(uint index)
{
    uint j = 3u*index;
    return vec3(wire[j],wire[j+1u],wire[j+2u]);
}

/* Price in squared RGB byte units. Green variance lets textured 8x6
 * blocks tolerate more error while smooth areas keep the base weight. */
float price(int x, uint top, int rows)
{
    int end = min(x+8,int(width));
    float sum = 0.0, squares = 0.0;
    for (int r = 0; r < rows; ++r)
        for (int j = x; j < end; ++j) {
            float v = 255.0*costGamma(targetAt((top+uint(r))*width+uint(j))).y;
            sum += v;
            squares += v*v;
        }
    float n = float(rows*(end-x)), mean = sum/n;
    return float(byteWeight)*clamp(1.0+(squares/n-mean*mean)/25.0,1.0,24.0);
}

void cost_frame()
{
    uint lane = index1d(), band = lane/segments, top = band*6u;
    if (top >= height) return;
    int rows = min(6,int(height-top));
    int start = int(lane%segments)*128 - int((band*5u)%16u)*8;
    int end = min(start+128,int(width));
    start = max(0,start);
    if (start >= end) return;

    uint recent[8];
    int last[8];
    for (int k = 0; k < 18; ++k) carry[k] = vec3(0);
    for (int k = 0; k < 8; ++k) {
        recent[k] = 0u;
        last[k] = -1024;
    }
    float unit = 0.0;
    for (int x = max(0,start-16); x < end; ++x) {
        int base = (x%3)*6, direction = (x&1) != 0 ? -1 : 1;
        if (x%8 == 0) unit = price(x,top,rows);
        for (int r = 0; r < rows; ++r) {
            int row = direction > 0 ? r : rows-1-r;
            uint y = top+uint(row), i = y*width+uint(x);
            vec3 q = corrected(targetAt(i),carry[base+row]);
            vec3 rgb8 = 255.0*costGamma(q);
            if (any(isinf(rgb8)) || any(isnan(rgb8))) {
                atomicOr(mapped[width*height],1u);
                return;
            }
            uint pos = origin + y*stride + uint(x);
            bool keep = stride != 0u && uint(valid[pos]) != 0u;
            bool held = false, exact = false;
            uvec3 old = uvec3(0);
            float best = uintBitsToFloat(0x7f800000u);
            if (keep) {
                uint j = pos*3u;
                old = uvec3(history[j],history[j+1u],history[j+2u]);
                vec3 gap = abs(rgb8-vec3(old));
                best = dot(gap,gap);
                exact = all(lessThan(gap,vec3(0.5)));
                uint limit = limit_at(uint(x),y,dvec3(rgb8-vec3(old))/255.0LF);
                held = all(lessThanEqual(gap,vec3(limit)));
            }
            /* Compare keep, recent colors and a fresh lookup in that
             * order. Strict comparisons preserve the cheaper tie. */
            uint index = 0u;
            int slot = 0;
            if (!held && best > 0.3*unit) {
                for (int k = 0; k < 8; ++k) {
                    int age = x-last[k];
                    if (age > 6) continue;
                    vec3 gap = rgb8-painted(recent[k]);
                    float d = dot(gap,gap) + unit *
                        (age == 0 ? 0.3 : age == 1 ? 1.0 : 3.0);
                    if (d < best) {
                        best = d;
                        index = recent[k];
                        slot = k;
                        keep = false;
                    }
                }
                if (best > 5.0*unit) {
                    uint fresh = costLookup(q);
                    if (fresh >= colors) {
                        atomicOr(mapped[width*height],1u);
                        return;
                    }
                    vec3 gap = rgb8-painted(fresh);
                    if (dot(gap,gap)+5.0*unit < best) {
                        keep = false;
                        index = fresh;
                        slot = 0;
                        for (int k = 0; k < 8; ++k) {
                            if (recent[k] == fresh && last[k] >= 0) {
                                slot = k;
                                break;
                            }
                            if (last[k] < last[slot]) slot = k;
                        }
                    }
                }
            }
            if (!keep) {
                recent[slot] = index;
                last[slot] = x;
            }
            if (x >= start) {
                outputIndex[i] = uint8_t(index);
                skip[i] = uint8_t(!keep ? 0 : exact ? 1 : 3);
            }
            if (keep && diffuseKept == 0u) continue;
            uint j = 3u*index;
            vec3 chosen = !keep ? vec3(entry[j],entry[j+1u],entry[j+2u]) :
                space == 0u ? unitBytes(old) : vec3(work_code(old));
            spread(q-chosen,x,y,row,rows,direction);
        }
        for (int r = 0; r < 6; ++r) carry[base+r] = vec3(0);
    }
}
