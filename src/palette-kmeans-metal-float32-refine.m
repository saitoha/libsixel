/* SPDX-License-Identifier: MIT */
#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#if defined(HAVE_METAL)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <dispatch/dispatch.h>

#include <fenv.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "palette-kmeans-refine.h"
#include "palette-kmeans-metal-float32-refine.h"
#include "allocator.h"
#include "sixel_atomic.h"
#include "sample-statistics.h"
#include "filter-binning.h"
#include "filter-factory.h"
#include "filter-sample.h"
#include "compat_stub.h"
#include "palette-kmeans-metal-float32.h"
#include "loader-common.h"
#include "options.h"
#include "timer.h"
#include "threading.h"
#include "gpu-runtime-metal.h"
#include "encoder-body-metal-8bit.h"
#include "lookup-policy-6bit-metal-8bit-resident.h"
#include "palette-common-cover.h"
#include "palette-common-merge.h"
#include "palette-common-snap.h"
#include "pixelformat.h"
#include "palette.h"

/* Only immutable pipelines and a thread-safe command queue are shared. Each
 * palette attempt owns all buffers, including its convergence state. */
static pthread_mutex_t sixel_km_metal_lock = PTHREAD_MUTEX_INITIALIZER;
static id<MTLDevice> sixel_km_metal_device = nil;
static id<MTLCommandQueue> sixel_km_metal_queue = nil;
static id<MTLComputePipelineState> sixel_km_metal_pipelines[4];
static id<MTLComputePipelineState> sixel_km_metal_score;
static id<MTLComputePipelineState> sixel_km_metal_bin, sixel_km_metal_bin_order;
static id<MTLComputePipelineState> sixel_km_metal_soft_bin;
static id<MTLComputePipelineState> sixel_km_metal_soft_order;
typedef struct sixel_km_metal_sparse_pipelines {
    id<MTLComputePipelineState> tiles, merge, reduce, finish, resume, repeats;
} sixel_km_metal_sparse_pipelines_t;

static sixel_km_metal_sparse_pipelines_t sixel_km_metal_sparse;
static sixel_km_metal_sparse_pipelines_t sixel_km_metal_soft_pipelines;
static sixel_km_metal_sparse_pipelines_t sixel_km_metal_q31_pipelines;
static sixel_km_metal_sparse_pipelines_t sixel_km_metal_icc_pipelines;
static id<MTLComputePipelineState> sixel_km_metal_icc_hash_insert;
static id<MTLComputePipelineState> sixel_km_metal_icc_hash_order;
static id<MTLComputePipelineState> sixel_km_metal_icc_hash_finish;
static id<MTLComputePipelineState> sixel_km_metal_icc_hot_clear;
static id<MTLComputePipelineState> sixel_km_metal_icc_hot_mark;
static id<MTLComputePipelineState> sixel_km_metal_icc_hot_order;
static id<MTLComputePipelineState> sixel_km_metal_icc_compact_order;
static id<MTLComputePipelineState> sixel_km_metal_icc_compact_finish;
static id<MTLComputePipelineState> sixel_km_metal_icc_hot_finish;
static id<MTLComputePipelineState> sixel_km_metal_tiles, sixel_km_metal_merge;
static int sixel_km_metal_initialized = 0;
static int sixel_km_metal_staged_checked = 0;
static int sixel_km_metal_soft_checked = 0;
static int sixel_km_metal_soft_sparse_checked = 0;
static int sixel_km_metal_soft_q31_checked = 0;
static int sixel_km_metal_icc_checked = 0;
static SIXELSTATUS sixel_km_metal_status = SIXEL_FALSE;

/* An integer atomic failure flag detects collapsed nonzero distances and
 * residuals without racing assignment threads. Rejection is request-wide;
 * no partial result is published and AUTO retries the unchanged CPU seeds.
 * Separate literals stay below C99's 4095-byte translation limit. The first
 * pass uses a full center scan. A cooperative 512-point tile then builds
 * ordered membership lists in 14 KiB of threadgroup storage: every weighted
 * point is added once, in exactly the original ascending index order. This
 * avoids the per-center full tile scan without introducing FP32 atomics or
 * reordering sums. The second sum pass retains tile order.
 * Each tile stores its maximum and a maximum for each 32-point block.
 * Consuming a donor changes one residual. Refresh that block and scan
 * the block maxima in ascending order to retain the lowest index on
 * ties, including when every residual is zero.
 * All iterations are submitted together: no CPU readback occurs between
 * assignment, reduction, empty-cluster repair and convergence decisions. */
/* Accel: KMEANS-LLOYD metal metal-fp32 */
static char const *const sixel_km_metal_source[] = {
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "struct Params { uint points, centers, groups, min_iterations;\n"
    " uint round_centers; float threshold; };\n"
    "struct State { uint done, iterations; atomic_uint failed; float delta;\n"
    " uint repairs; };\n"
    "kernel void km_assign(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const float *weights [[buffer(1)]],\n"
    " device const packed_float3 *centers [[buffer(2)]],\n"
    " device uint *membership [[buffer(3)]],\n"
    " device float *distances [[buffer(4)]],\n"
    " device State &s [[buffer(7)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint gid [[thread_position_in_grid]]) {\n"
    " if (s.done || gid >= p.points) return;\n"
    " float weight = weights[gid];\n"
    " if (weight <= 0) { membership[gid] = 0; distances[gid] = 0; return; }\n"
    " float3 point = float3(points[gid]);\n"
    " uint owner = s.iterations == 0 ? 0 : membership[gid];\n"
    " float3 d = point - float3(centers[owner]);\n"
    " float best = d.x*d.x + d.y*d.y + d.z*d.z;\n"
    " if (best == 0 && any(d != 0))\n"
    "  atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    " for (uint c = 0; c < p.centers; ++c) {\n"
    "  d = point - float3(centers[c]);\n"
    "  float distance = d.x*d.x + d.y*d.y + d.z*d.z;\n"
    "  if (distance == 0 && any(d != 0))\n"
    "   atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    "  if (distance < best) { best = distance; owner = c; }\n"
    " }\n"
    " float residual = best * weight;\n"
    " if (!isfinite(residual) || (residual == 0 && best > 0))\n"
    "  atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    " membership[gid] = owner; distances[gid] = residual;\n"
    "}\n",
    "kernel void km_partial(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const float *weights [[buffer(1)]],\n"
    " device const uint *membership [[buffer(3)]],\n"
    " device const float *distances [[buffer(4)]],\n"
    " device float4 *partials [[buffer(5)]],\n"
    " device const State &s [[buffer(7)]],\n"
    " device uint *maxima [[buffer(8)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint group [[threadgroup_position_in_grid]],\n"
    " uint lane [[thread_index_in_threadgroup]],\n"
    " uint lanes [[threads_per_threadgroup]]) {\n"
    " threadgroup float4 moments[512];\n"
    " threadgroup uint heads[1024], links[512];\n"
    " uint begin, count, i, c, owner, selected;\n"
    " float weight, farthest;\n"
    " float4 sum;\n"
    " if (s.done) return;\n"
    " begin = group * 512u; count = min(512u, p.points - begin);\n"
    " for (c = lane; c < p.centers; c += lanes) heads[c] = 512u;\n"
    " for (i = lane; i < count; i += lanes) {\n"
    "  weight = weights[begin+i];\n"
    "  moments[i] = float4(float3(points[begin+i]) * weight, weight);\n"
    "  links[i] = membership[begin+i];\n"
    " }\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " if (lane == 0) {\n"
    "  farthest = -1; selected = begin;\n"
    "  // Prepend in reverse order to preserve ascending sample summation.\n"
    "  for (i = count; i > 0;) {\n"
    "   --i; owner = links[i]; links[i] = heads[owner]; heads[owner] = i;\n"
    "   // Reverse traversal uses >= so equal residuals keep the lowest "
    "index.\n"
    "   if (distances[begin+i] >= farthest) {\n"
    "    farthest = distances[begin+i]; selected = begin+i;\n"
    "   }\n"
    "  }\n"
    "  maxima[group * 17u] = selected;\n"
    " }\n"
    " for (uint block = lane; block < 16u; block += lanes) {\n"
    "  uint first = begin + block * 32u;\n"
    "  uint end = min(first + 32u, begin + count);\n"
    "  if (first >= end) continue;\n"
    "  uint pick = first;\n"
    "  float score = distances[first];\n"
    "  for (uint j = first + 1u; j < end; ++j) {\n"
    "   float candidate = distances[j];\n"
    "   if (candidate > score) { score = candidate; pick = j; }\n"
    "  }\n"
    "  maxima[group * 17u + 1u + block] = pick;\n"
    " }\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " for (c = lane; c < p.centers; c += lanes) {\n"
    "  sum = 0;\n"
    "  for (i = heads[c]; i != 512u; i = links[i]) {\n"
    "   if (moments[i].w > 0) sum += moments[i];\n"
    "  }\n"
    "  partials[group*p.centers+c] = sum;\n"
    " }\n"
    "}\n"
    "kernel void km_reduce(\n"
    " device const float4 *partials [[buffer(5)]],\n"
    " device float4 *sums [[buffer(6)]],\n"
    " device const State &s [[buffer(7)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint gid [[thread_position_in_grid]]) {\n"
    " if (s.done || gid >= p.centers) return;\n"
    " float4 sum = 0;\n"
    " for (uint g = 0; g < p.groups; ++g) sum += partials[g*p.centers+gid];\n"
    " sums[gid] = sum;\n"
    "}\n",
    "kernel void km_update(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const float *weights [[buffer(1)]],\n"
    " device packed_float3 *centers [[buffer(2)]],\n"
    " device uint *membership [[buffer(3)]],\n"
    " device float *distances [[buffer(4)]],\n"
    " device float4 *sums [[buffer(6)]],\n"
    " device State &s [[buffer(7)]],\n"
    " device uint *maxima [[buffer(8)]],\n"
    " constant Params &p [[buffer(9)]],\n"
    " uint gid [[thread_position_in_grid]]) {\n"
    " if (gid != 0 || s.done) return;\n"
    " if (atomic_load_explicit(&s.failed, memory_order_relaxed)) {\n"
    "  s.done = 1; return;\n"
    " }\n"
    " for (uint c = 0; c < p.centers; ++c) {\n"
    "  if (sums[c].w > 0) continue;\n"
    "  ++s.repairs;\n"
    "  float farthest = -1; uint selected = 0;\n"
    "  for (uint g = 0; g < p.groups; ++g) {\n"
    "   uint i = maxima[g * 17u];\n"
    "   if (distances[i] > farthest) { farthest = distances[i]; selected = i; "
    "}\n"
    "  }\n"
    "  uint old = membership[selected]; float weight = weights[selected];\n"
    "  float4 moved = float4(float3(points[selected]) * weight, weight);\n"
    "  if (sums[old].w > 0) {\n"
    "   float4 remaining = sums[old] - moved;\n"
    "   if (p.round_centers) remaining.xyz = max(remaining.xyz, float3(0));\n"
    "   remaining.w = max(remaining.w, 0.0f); sums[old] = remaining;\n"
    "  }\n"
    "  sums[c] = moved; membership[selected] = c; distances[selected] = 0;\n"
    "  uint group = selected / 512u, begin = group * 512u;\n"
    "  uint end = min(begin + 512u, p.points);\n"
    "  uint block = (selected - begin) / 32u;\n"
    "  uint first = begin + block * 32u;\n"
    "  uint last = min(first + 32u, end);\n"
    "  uint base = group * 17u;\n"
    "  farthest = -1; selected = first;\n"
    "  for (uint i = first; i < last; ++i) {\n"
    "   float candidate = distances[i];\n"
    "   if (candidate > farthest) { farthest = candidate; selected = i; }\n"
    "  }\n"
    "  maxima[base + 1u + block] = selected;\n"
    "  farthest = -1;\n"
    "  for (uint b = 0; begin + b * 32u < end; ++b) {\n"
    "   uint i = maxima[base + 1u + b];\n"
    "   float candidate = distances[i];\n"
    "   if (candidate > farthest) { farthest = candidate; selected = i; }\n"
    "  }\n"
    "  maxima[base] = selected;\n"
    " }\n"
    " float delta = 0;\n"
    " for (uint c = 0; c < p.centers; ++c) {\n"
    "  if (!all(isfinite(sums[c]))) {\n"
    "   atomic_store_explicit(&s.failed, 1u, memory_order_relaxed);\n"
    "   s.done = 1; return;\n"
    "  }\n"
    "  if (sums[c].w <= 0) continue;\n"
    "  float3 next = sums[c].xyz / sums[c].w;\n"
    "  if (p.round_centers) next = floor(clamp(next, 0.0f, 255.0f) + 0.5f);\n"
    "  float3 d = next - float3(centers[c]);\n"
    "  delta += d.x*d.x + d.y*d.y + d.z*d.z; centers[c] = "
    "packed_float3(next);\n"
    " }\n"
    " ++s.iterations; s.delta = delta;\n"
    " if (!isfinite(delta)) {\n"
    "  atomic_store_explicit(&s.failed, 1u, memory_order_relaxed); s.done = "
    "1;\n"
    " }\n"
    " else if (delta <= p.threshold && s.iterations >= p.min_iterations)\n"
    "  s.done = 1;\n"
    "}\n"};

/* Bound the FP64 distance to the uploaded point and exact FP32 center.
 * A component subtraction (including input rounding), three products
 * and two additions fit inside 2^-20 times the squared input magnitudes.
 * The absolute floor also covers subnormal intermediates. Overlapping
 * intervals, including ties, must use the original CPU comparison. */
/* Accel: KMEANS-STAGED-ASSIGN metal-fp32 */
static char const sixel_km_metal_score_source[] =
    "kernel void km_score_owner(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device const packed_float3 *centers [[buffer(2)]],\n"
    " device uint *hints [[buffer(4)]], constant uint2 &p [[buffer(9)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x) return;\n"
    " float3 point = float3(points[i]), magnitude = abs(point);\n"
    " float best = INFINITY, upper = INFINITY, lower = INFINITY;\n"
    " float other = INFINITY; uint owner = 0u;\n"
    " for (uint c = 0; c < p.y; ++c) {\n"
    "  float3 center = float3(centers[c]);\n"
    "  float3 delta = point - center, scale = magnitude + abs(center);\n"
    "  float d = dot(delta, delta);\n"
    "  float error = 0x1p-20f * dot(scale, scale) + 0x1p-100f;\n"
    "  if (d < best) {\n"
    "   other = min(other, lower); best = d; owner = c;\n"
    "   lower = d - error; upper = d + error;\n"
    "  } else { other = min(other, d - error); }\n"
    " }\n"
    " hints[i] = upper < other ? owner : UINT_MAX;\n"
    "}\n";

/* Accel: KMEANS-STAGED-BINS metal-fp32 */
static char const sixel_km_metal_sparse_common[] =
    "// Up to 24 bin-key bits fit exactly in a float. Ties use the\n"
    "// original sample index, preserving the first occurrence.\n"
    "static uint km_bin_key(float3 c, uint bits)\n"
    "{\n"
    "    uint side = 1u << bits;\n"
    "    uint3 b = min(uint3(c * float(side)), uint3(side - 1u));\n"
    "    return (b.x << (2u * bits)) | (b.y << bits) | b.z;\n"
    "}\n"
    "\n"
    "struct KMKey {\n"
    "    float proj;\n"
    "    uint idx;\n"
    "};\n"
    "bool km_less_key(KMKey a, KMKey b)\n"
    "{\n"
    "    return a.proj < b.proj || (a.proj == b.proj && a.idx < b.idx);\n"
    "}\n"
    "static void km_sort_tile(threadgroup KMKey *a, KMKey k, uint t)\n"
    "{\n"
    "    a[t] = k;\n"
    "    threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    "    for (uint n = 2; n <= 128; n *= 2)\n"
    "        for (uint h = n / 2; h; h /= 2) {\n"
    "            uint u = t ^ h;\n"
    "            if (t < u && km_less_key(a[u], a[t]) != bool(t & n)) {\n"
    "                KMKey tmp = a[t];\n"
    "                a[t] = a[u];\n"
    "                a[u] = tmp;\n"
    "            }\n"
    "            threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    "        }\n"
    "}\n"
    "\n"
    "static void km_merge_key(device KMKey *out, device const KMKey *in,\n"
    "                         uint count, uint n, uint i)\n"
    "{\n"
    "    uint base = (i / n) * n, other = base ^ n, lo = other;\n"
    "    uint hi = min(other + n, count);\n"
    "    KMKey key = in[i];\n"
    "    while (lo < hi) {\n"
    "        uint mid = (lo + hi) / 2;\n"
    "        if (km_less_key(in[mid], key))\n"
    "            lo = mid + 1;\n"
    "        else\n"
    "            hi = mid;\n"
    "    }\n"
    "    out[min(base, other) + (i - base) + (lo - other)] = key;\n"
    "}\n"
    "\n"
    "kernel void km_stage_sparse_merge(device KMKey *out [[buffer(0)]],\n"
    "    device const KMKey *in [[buffer(1)]],\n"
    "    constant uint &n [[buffer(4)]],\n"
    "    constant uint4 &p [[buffer(3)]], uint i [[thread_position_in_grid]])\n"
    "{\n"
    "    if (i < p.x)\n"
    "        km_merge_key(out, in, p.x, n, i);\n"
    "}\n"
    "\n"
    "static bool km_bin_start(device const KMKey *keys, uint i)\n"
    "{\n"
    "    return i == 0 || keys[i - 1].proj != keys[i].proj;\n"
    "}\n"
    "\n"
    "static ulong3 km_bin_moments(device const KMKey *keys,\n"
    "    device const packed_float3 *samples, uint count, uint first,\n"
    "    float quantum, thread uint &next)\n"
    "{\n"
    "    ulong3 sums = 0;\n"
    "    next = first;\n"
    "    do {\n"
    "        float3 c = float3(samples[keys[next].idx]);\n"
    "        sums += ulong3(c * quantum);\n"
    "        ++next;\n"
    "    } while (next < count && !km_bin_start(keys, next));\n"
    "    return sums;\n"
    "}\n";

static char const sixel_km_metal_adaptive[] =
    "struct StageRangeCell { uint first, offset, splits; };\n"
    "struct StageRange {\n"
    "    StageRangeCell cells[768];\n"
    "    uint thresholds[768];\n"
    "};\n"
    "\n"
    "static uint km_stage_bin_key(float3 c, uint bits,\n"
    "    device atomic_uint *order, device const packed_float3 *safe,\n"
    "    device const StageRange &range, uint i, uint adaptive)\n"
    "{\n"
    "    if (!adaptive)\n"
    "        return km_bin_key(c, bits);\n"
    "    float3 projected = float3(safe[i]);\n"
    "    if (!all(isfinite(projected))) {\n"
    "        atomic_store_explicit(order, 1u, memory_order_relaxed);\n"
    "        return 0;\n"
    "    }\n"
    "    uint side = 1u << bits;\n"
    "    uint3 bins = min(uint3(c * float(side)), uint3(side - 1u));\n"
    "    for (uint axis = 0; axis < 3; ++axis) {\n"
    "        StageRangeCell cell = range.cells[axis * 256u + bins[axis]];\n"
    "        // Canonicalize zero and clamp just as the nominal CPU map does.\n"
    "        uint key = projected[axis] > 0.0f\n"
    "            ? as_type<uint>(min(projected[axis], 1.0f)) : 0u;\n"
    "        uint lo = 0, hi = cell.splits;\n"
    "        while (lo < hi) {\n"
    "            uint mid = (lo + hi) / 2u;\n"
    "            if (key >= range.thresholds[cell.offset + mid])\n"
    "                lo = mid + 1u;\n"
    "            else\n"
    "                hi = mid;\n"
    "        }\n"
    "        bins[axis] = cell.first + lo;\n"
    "    }\n"
    "    return (bins.x << (2u * bits)) | (bins.y << bits) | bins.z;\n"
    "}\n";

/* Accel: KMEANS-STAGED-BINS metal-fp32 */
static char const sixel_km_metal_bin_source[] =
    "struct StageBin { atomic_uint sums[6], count, first; };\n"
    "kernel void km_stage_bin(\n"
    " device const packed_float3 *points [[buffer(0)]],\n"
    " device StageBin *bins [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device const packed_float3 *safe [[buffer(5)]],\n"
    " device const StageRange &range [[buffer(6)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x) return;\n"
    " float3 c = float3(points[i]);\n"
    " if (!all(isfinite(c)) || any(c < 0) || any(c > 1)) {\n"
    "  atomic_store_explicit(order, 1u, memory_order_relaxed); return; }\n"
    " ulong3 q = ulong3(c * 0x1p32f);\n"
    " if (any(float3(q) * 0x1p-32f != c)) {\n"
    "  atomic_store_explicit(order, 1u, memory_order_relaxed); return; }\n"
    " uint key = km_stage_bin_key(c, p.y, order, safe, range, i, p.z);\n"
    " device StageBin &bin = bins[key];\n"
    " for (uint c = 0; c < 3; ++c) {\n"
    "  uint low = uint(q[c]);\n"
    "  uint old = atomic_fetch_add_explicit(&bin.sums[c*2], low,\n"
    "                                       memory_order_relaxed);\n"
    "  atomic_fetch_add_explicit(&bin.sums[c*2+1],\n"
    "   uint(q[c] >> 32u) + uint(old > UINT_MAX - low),\n"
    "   memory_order_relaxed);\n"
    " }\n"
    " atomic_fetch_add_explicit(&bin.count, 1u, memory_order_relaxed);\n"
    " atomic_fetch_max_explicit(&bin.first, p.x-i, memory_order_relaxed);\n"
    "}\n"
    "kernel void km_stage_bin_order(device const uint *bins [[buffer(1)]],\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= (1u << (3u * p.y))) return;\n"
    " uint first = bins[i*8u+7u];\n"
    " if (first) order[p.x-first+1u] = i+1u;\n"
    "}\n";

/* Both layouts use the same integer trilinear interpolation. The upper
 * corner of the last cell has zero weight and never becomes a key. */
static char const sixel_km_metal_soft_common[] =
    "static uint km_soft_weight(uint3 frac, uint quantum, uint3 upper) {\n"
    " uint3 axis = select(quantum-frac, frac, upper != 0);\n"
    " return axis.x * axis.y * axis.z;\n"
    "}\n"
    "static uint3 km_soft_corner(uint corner) {\n"
    " return (uint3(corner) >> uint3(2u, 1u, 0u)) & 1u;\n"
    "}\n"
    "static uint km_soft_key(uint3 cell, uint bits) {\n"
    " return (cell.x << (2u*bits)) | (cell.y << bits) | cell.z;\n"
    "}\n";

/* The four unsigned moments are kept in pairs of 32-bit words. Each
 * carry comes from the atomic low-word sum, and readers wait for the
 * entire dispatch before combining the words. */
/* Accel: KMEANS-STAGED-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_soft_source[] =
    "struct SoftBin { atomic_uint sums[8], first; };\n"
    "static void km_soft_add(device atomic_uint *sum, ulong add) {\n"
    " uint low = uint(add);\n"
    " uint old = atomic_fetch_add_explicit(sum, low, memory_order_relaxed);\n"
    " atomic_fetch_add_explicit(sum+1, uint(add >> 32u) +\n"
    "   uint(old > UINT_MAX - low), memory_order_relaxed);\n"
    "}\n"
    "kernel void km_stage_soft_bin(\n"
    " device const packed_ushort3 *points [[buffer(0)]],\n"
    " device SoftBin *bins [[buffer(1)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x) return;\n"
    " uint3 sample = uint3(points[i]) >> (10u - p.z);\n"
    " uint quantum = 1u << p.z, last = (1u << p.y) - 1u;\n"
    " uint3 position = sample * last;\n"
    " uint3 low = position >> p.z, frac = position & (quantum-1u);\n"
    " // Traverse corners in reference order, with blue varying fastest.\n"
    " for (uint corner = 0; corner < 8u; ++corner) {\n"
    "  uint3 upper = km_soft_corner(corner);\n"
    "  uint weight = km_soft_weight(frac, quantum, upper);\n"
    "  if (!weight) continue;\n"
    "  uint key = km_soft_key(low + upper, p.y);\n"
    "  device SoftBin &bin = bins[key];\n"
    "  km_soft_add(bin.sums, weight);\n"
    "  for (uint c = 0; c < 3u; ++c)\n"
    "   km_soft_add(bin.sums + 2u*(c+1u), ulong(sample[c]) * weight);\n"
    "  atomic_fetch_max_explicit(&bin.first, 8u*(p.x-i)-corner,\n"
    "                            memory_order_relaxed);\n"
    " }\n"
    "}\n"
    "kernel void km_stage_soft_order(device const uint *bins [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= (1u << (3u*p.y))) return;\n"
    " device const uint *bin = bins + 9u*i;\n"
    " if (!bin[8]) return;\n"
    " // Certify every FP64 prefix sum by bounding its final numerator.\n"
    " for (uint m = 0; m < 8u; m += 2u) {\n"
    "  if (((ulong(bin[m+1u]) << 32u) | bin[m]) > (1ul << 53u)) {\n"
    "   atomic_store_explicit(order, 1u, memory_order_relaxed);\n"
    "   return;\n"
    "  }\n"
    " }\n"
    " atomic_store_explicit(order + 8u*p.x-bin[8]+1u, i+1u,\n"
    "                       memory_order_relaxed);\n"
    "}\n";

/* Sort a key per potential contribution. The secondary key is the
 * flattened sample/corner index, so reduction finds the first CPU insert.
 * Zero-weight corners and tile padding sort after every 24-bit bin key. */
/* Accel: KMEANS-STAGED-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_soft_sparse[] =
    "kernel void km_stage_soft_tiles(\n"
    " device const packed_ushort3 *points [[buffer(0)]],\n"
    " device KMKey *keys [[buffer(1)]], constant uint4 &p [[buffer(3)]],\n"
    " uint i [[thread_position_in_grid]],\n"
    " uint lane [[thread_index_in_threadgroup]]) {\n"
    " threadgroup KMKey tile[128];\n"
    " KMKey key = {0x1p24f, i};\n"
    " if (i < p.x) {\n"
    "  uint quantum = 1u << p.z;\n"
    "  uint3 sample = uint3(points[i/8u]) >> (10u-p.z);\n"
    "  uint3 position = sample * ((1u << p.y)-1u);\n"
    "  uint3 upper = km_soft_corner(i%8u);\n"
    "  if (km_soft_weight(position & (quantum-1u), quantum, upper))\n"
    "   key.proj = float(km_soft_key((position >> p.z)+upper, p.y));\n"
    " }\n"
    " km_sort_tile(tile, key, lane);\n"
    " keys[i] = tile[lane];\n"
    "}\n"
    "kernel void km_stage_soft_reduce(\n"
    " device const packed_ushort3 *points [[buffer(0)]],\n"
    " device const KMKey *keys [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device uint *bins [[buffer(4)]], uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x || keys[i].proj == 0x1p24f || !km_bin_start(keys, i))\n"
    "  return;\n"
    " uint quantum = 1u << p.z, last = (1u << p.y)-1u;\n"
    " ulong4 sums = 0;\n"
    " uint next = i;\n"
    " do {\n"
    "  uint contribution = keys[next].idx;\n"
    "  uint3 sample = uint3(points[contribution/8u]) >> (10u-p.z);\n"
    "  uint3 frac = (sample * last) & (quantum-1u);\n"
    "  uint weight = km_soft_weight(frac, quantum,\n"
    "                               km_soft_corner(contribution%8u));\n"
    "  sums += ulong4(weight, ulong3(sample) * weight);\n"
    "  ++next;\n"
    " } while (next < p.x && !km_bin_start(keys, next));\n"
    " if (any(sums > (1ul << 53u))) {\n"
    "  atomic_store_explicit(order, 1u, memory_order_relaxed);\n"
    "  return;\n"
    " }\n"
    " // Scatter at first occurrence so the host reads moments in order.\n"
    " uint first = keys[i].idx;\n"
    " device uint *cell = bins + 8u*first;\n"
    " for (uint c = 0; c < 4u; ++c) {\n"
    "  cell[2u*c] = uint(sums[c]);\n"
    "  cell[2u*c+1u] = uint(sums[c] >> 32u);\n"
    " }\n"
    " atomic_store_explicit(order + first + 1u, uint(keys[i].proj)+1u,\n"
    "                       memory_order_relaxed);\n"
    "}\n";

/* A Q31 axis product fits in 63 bits. Round it as binary64 before
 * multiplying by the third axis, as the CPU's trilinear expression does.
 * The second product and the singleton color products need two limbs.
 * All nonzero results are normal binary64 numbers in this domain. */
static char const sixel_km_metal_soft_q31_math[] =
    "static ulong km_q31_rne(ulong value, ulong tail, ulong midpoint) {\n"
    " return value + ulong(tail > midpoint ||\n"
    "                      (tail == midpoint && (value & 1u)));\n"
    "}\n"
    "static ulong km_q31_pair(uint x, uint y) {\n"
    " ulong product = ulong(x)*y;\n"
    " if (product <= (1ul << 53u)) return product;\n"
    " uint shift = 11u-clz(product);\n"
    " ulong unit = 1ul << shift;\n"
    " return km_q31_rne(product >> shift, product & (unit-1u), unit >> 1u)\n"
    "        << shift;\n"
    "}\n"
    "static ulong2 km_q31_multiply(ulong a, uint b) {\n"
    " ulong low = ulong(uint(a))*b, high = (a >> 32u)*b;\n"
    " ulong lo = low + (high << 32u);\n"
    " return ulong2(lo, (high >> 32u) + ulong(lo < low));\n"
    "}\n"
    "static int km_q31_top(ulong2 product) {\n"
    " return product.y ? 127-int(clz(product.y)) : 63-int(clz(product.x));\n"
    "}\n"
    "static ulong km_q31_round_product(ulong2 product, int top,\n"
    "                                  int fraction) {\n"
    " ulong lo = product.x, hi = product.y;\n"
    " int shift = top-52;\n"
    " ulong mantissa;\n"
    " if (shift > 0) {\n"
    "  ulong unit = 1ul << shift;\n"
    "  mantissa = km_q31_rne((lo >> shift) | (hi << (64-shift)),\n"
    "                        lo & (unit-1u), unit >> 1u);\n"
    " } else {\n"
    "  mantissa = lo << -shift;\n"
    " }\n"
    " // The implicit leading bit in mantissa increments the exponent.\n"
    " return (ulong(top+1022-fraction) << 52u) + mantissa;\n"
    "}\n"
    "static ulong km_q31_product(ulong a, uint b, int fraction) {\n"
    " if (!a || !b) return 0;\n"
    " ulong2 product = km_q31_multiply(a, b);\n"
    " return km_q31_round_product(product, km_q31_top(product), fraction);\n"
    "}\n"
    "static ulong3 km_q31_position(uint3 color, uint bits) {\n"
    " return ulong3(color)*((1u << bits)-1u);\n"
    "}\n"
    "static uint3 km_q31_axes(ulong3 position, uint corner) {\n"
    " uint3 frac = uint3(position & 0x7ffffffful);\n"
    " return select(0x80000000u-frac, frac, km_soft_corner(corner) != 0);\n"
    "}\n";

/* Positive normal binary64 values suffice: Q31 weights are at least
 * 2^-93, their nonzero color products are at least 2^-124, and a sum
 * is at most the sample count. Zero is represented by all zero bits. */
static char const sixel_km_metal_q31_ordered_math[] =
    "static ulong km_q31_mantissa(ulong bits) {\n"
    " return (bits & 0xffffffffffffful) | (1ul << 52u);\n"
    "}\n"
    "static ulong km_q31_add(ulong a, ulong b) {\n"
    " if (!a || !b) return a | b;\n"
    " ulong large = max(a,b), small = min(a,b);\n"
    " uint exp = uint(large >> 52u);\n"
    " uint gap = exp-uint(small >> 52u);\n"
    " if (gap > 54u) return large;\n"
    " ulong tail = km_q31_mantissa(small) << 3u;\n"
    " ulong aligned = tail >> gap;\n"
    " aligned |= ulong((aligned << gap) != tail);\n"
    " ulong sum = (km_q31_mantissa(large) << 3u) + aligned;\n"
    " uint shift = sum >= (1ul << 56u) ? 4u : 3u;\n"
    " ulong unit = 1ul << shift;\n"
    " return (ulong(exp+shift-4u) << 52u) +\n"
    "  km_q31_rne(sum >> shift, sum & (unit-1u), unit >> 1u);\n"
    "}\n"
    "static ulong2 km_q31_align(ulong2 a, int shift) {\n"
    " if (shift >= 64) return ulong2(0, a.x << (shift-64));\n"
    " if (shift > 0) return ulong2(a.x << shift,\n"
    "                             (a.y << shift) | (a.x >> (64-shift)));\n"
    " if (!shift) return a;\n"
    " uint gap = uint(-shift);\n"
    " if (gap >= 128u) return ulong2(any(a != 0), 0);\n"
    " if (gap >= 64u) {\n"
    "  gap -= 64u;\n"
    "  ulong hi = a.y >> gap;\n"
    "  return ulong2(hi | ulong(a.x || (hi << gap) != a.y), 0);\n"
    " }\n"
    " ulong lo = a.x >> gap;\n"
    " return ulong2(lo | (a.y << (64u-gap)) | ulong((lo << gap) != a.x),\n"
    "               a.y >> gap);\n"
    "}\n"
    "static ulong km_q31_update(ulong sum, ulong mantissa, uint color,\n"
    "                           int fraction, bool fused) {\n"
    " if (!color) return sum;\n"
    " ulong2 product = km_q31_multiply(mantissa, color);\n"
    " int top = km_q31_top(product);\n"
    " int discarded = top-52;\n"
    " // The first or an exact product needs only an ordinary FP64 add.\n"
    " if (!fused || !sum || discarded <= 0 ||\n"
    "     !(product.x & ((1ul << discarded)-1)))\n"
    "  return km_q31_add(sum, km_q31_round_product(product, top, fraction));\n"
    " int sum_exp = int(sum >> 52u)-1023;\n"
    " int exp = max(sum_exp, top-fraction);\n"
    " int base = exp-126;\n"
    " ulong2 a = km_q31_align(ulong2(km_q31_mantissa(sum), 0),\n"
    "                         sum_exp-52-base);\n"
    " ulong2 b = km_q31_align(product, -fraction-base);\n"
    " ulong lo = a.x+b.x, hi = a.y+b.y+ulong(lo < a.x);\n"
    " uint shift = 10u+uint(hi >> 63u);\n"
    " ulong unit = 1ul << shift;\n"
    " ulong remainder = ((hi & (unit-1u)) << 1u) | ulong(lo != 0);\n"
    " return (ulong(exp+1012+int(shift)) << 52u) +\n"
    "  km_q31_rne(hi >> shift, remainder, unit);\n"
    "}\n";

/* The sort groups the exact weights in CPU sample/corner order. A
 * singleton needs only a correctly rounded product. Repeated keys return
 * each weight so the host can use the original ordered FP64 update,
 * including the CPU compiler's multiply-add contraction. */
/* Accel: KMEANS-STAGED-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_soft_q31[] =
    "kernel void km_stage_q31_tiles(\n"
    " device const packed_uint3 *points [[buffer(0)]],\n"
    " device KMKey *keys [[buffer(1)]], constant uint4 &p [[buffer(3)]],\n"
    " uint i [[thread_position_in_grid]],\n"
    " uint lane [[thread_index_in_threadgroup]]) {\n"
    " threadgroup KMKey tile[128];\n"
    " KMKey key = {0x1p24f, i};\n"
    " if (i < p.x) {\n"
    "  ulong3 position = km_q31_position(uint3(points[i/8u]), p.y);\n"
    "  if (all(km_q31_axes(position, i%8u) != 0))\n"
    "   key.proj = float(km_soft_key(uint3(position >> 31u) +\n"
    "                                km_soft_corner(i%8u), p.y));\n"
    " }\n"
    " km_sort_tile(tile, key, lane);\n"
    " keys[i] = tile[lane];\n"
    "}\n"
    "kernel void km_stage_q31_weights(\n"
    " device const packed_uint3 *points [[buffer(0)]],\n"
    " device const KMKey *keys [[buffer(1)]],\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " device ulong4 *values [[buffer(4)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x || keys[i].proj == 0x1p24f) return;\n"
    " KMKey key = keys[i];\n"
    " uint3 color = uint3(points[key.idx/8u]);\n"
    " uint3 axis = km_q31_axes(km_q31_position(color, p.y), key.idx%8u);\n"
    " ulong weight = km_q31_product(km_q31_pair(axis.x, axis.y), axis.z, 93);\n"
    " bool first = km_bin_start(keys, i);\n"
    " bool last = i+1u == p.x || km_bin_start(keys, i+1u);\n"
    " bool single = first && last && !p.z;\n"
    " ulong4 record = ulong4(weight, key.idx/8u, last, 0);\n"
    " if (single) {\n"
    "  ulong mantissa = (weight & 0xffffffffffffful) | (1ul << 52u);\n"
    "  int fraction = 1106-int(weight >> 52u);\n"
    "  for (uint c = 0; c < 3u; ++c)\n"
    "   record[c+1u] = km_q31_product(mantissa, color[c], fraction);\n"
    " }\n"
    " values[i] = record;\n"
    " if (first) {\n"
    "  uint at = 2u*(key.idx+1u);\n"
    "  order[at] = i+1u;\n"
    "  order[at+1u] = uint(key.proj) | (uint(single) << 31u);\n"
    " }\n"
    "}\n";

/* The higher operand is positioned at bit 126 for a fused update.
 * Its significand (at most 84 bits) always fits, so only the smaller
 * operand can lose bits. Jamming that tail cannot lose a carry and is
 * sufficient to distinguish a halfway case from an inexact one.
 * The host passes the contraction mode of each color update. A lane
 * uses that mode throughout its ordered run, with no tree reduction. */
/* Accel: KMEANS-STAGED-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_q31_ordered[] =
    "struct Q31Run { uint first, end, placement, padding; ulong sums[4]; };\n"
    "kernel void km_stage_q31_ordered(\n"
    " device const packed_uint3 *points [[buffer(0)]],\n"
    " device const KMKey *keys [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device ulong4 *values [[buffer(4)]], device Q31Run *runs [[buffer(5)]],\n"
    " device ulong4 *seeds [[buffer(6)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x || keys[i].proj == 0x1p24f || !km_bin_start(keys, i))\n"
    "  return;\n"
    " if (!p.z && (i+1u == p.x || km_bin_start(keys, i+1u))) return;\n"
    " uint end = min(i+1024u, p.x);\n"
    " uint at = 2u*(keys[i].idx+1u)+1u;\n"
    " if (end < p.x && keys[end].proj == keys[i].proj) {\n"
    "  uint lo = end+1u, hi = p.x;\n"
    "  while (lo < hi) {\n"
    "   uint mid = lo+(hi-lo)/2u;\n"
    "   if (keys[mid].proj == keys[i].proj) lo = mid+1u;\n"
    "   else hi = mid;\n"
    "  }\n"
    "  uint slot = atomic_fetch_add_explicit(order, 1u,\n"
    "                                        memory_order_relaxed);\n"
    "  runs[slot].first = i;\n"
    "  runs[slot].end = lo;\n"
    "  runs[slot].placement = at;\n"
    "  atomic_fetch_max_explicit(order+1u, lo-i, memory_order_relaxed);\n"
    "  return;\n"
    " }\n"
    " ulong4 seed = p.z ? seeds[i] : ulong4(0);\n"
    " ulong weight_sum = seed.x;\n"
    " ulong color_sums[3] = {seed.y, seed.z, seed.w};\n"
    " for (uint j = i; j < end; ++j) {\n"
    "  ulong4 record = values[j];\n"
    "  ulong weight = record.x;\n"
    "  uint3 color = uint3(points[record.y]);\n"
    "  int fraction = 1106-int(weight >> 52u);\n"
    "  ulong mantissa = km_q31_mantissa(weight);\n"
    "  for (uint c = 0; c < 3u; ++c)\n"
    "   color_sums[c] = km_q31_update(color_sums[c], mantissa, color[c],\n"
    "                                fraction, (p.w & (1u << c)) != 0);\n"
    "  weight_sum = km_q31_add(weight_sum, weight);\n"
    "  if (record.z) {\n"
    "   device ulong4 *out = p.z ? seeds : values;\n"
    "   out[i] = ulong4(weight_sum, color_sums[0], color_sums[1],\n"
    "                   color_sums[2]);\n"
    "   uint key = p.z ? atomic_load_explicit(order+at, memory_order_relaxed)\n"
    "                  : uint(keys[i].proj);\n"
    "   uint tag = key | 0xc0000000u |\n"
    "              (uint(j-i >= 64u) << 29u);\n"
    "   atomic_store_explicit(order+at, tag, memory_order_relaxed);\n"
    "   return;\n"
    "  }\n"
    " }\n"
    "}\n";

/* Extend identical inputs across a SIMD group before entering the serial
 * recurrence. Each extent counts equal transitions, not contributions. */
/* Accel: KMEANS-STAGED-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_q31_repeats[] =
    "kernel void km_stage_q31_repeats(\n"
    " device const packed_uint3 *points [[buffer(0)]],\n"
    " device ulong *values [[buffer(4)]],\n"
    " device const Q31Run *runs [[buffer(5)]],\n"
    " uint r [[threadgroup_position_in_grid]],\n"
    " uint t [[thread_index_in_threadgroup]],\n"
    " uint size [[threads_per_threadgroup]],\n"
    " uint lane [[thread_index_in_simdgroup]],\n"
    " uint lanes [[threads_per_simdgroup]]) {\n"
    " uint end = runs[r].end;\n"
    " for (uint base = runs[r].first; base < end; base += size) {\n"
    "  uint j = base+t;\n"
    "  bool same = j+1u < end && values[4u*j] == values[4u*j+4u] &&\n"
    "   all(uint3(points[values[4u*j+1u]]) ==\n"
    "       uint3(points[values[4u*j+5u]]));\n"
    "  bool uniform = simd_all(same);\n"
    "  if (j < end) values[4u*j+3u] = uniform ? lanes-lane : uint(same);\n"
    " }\n"
    "}\n";

/* In one binade the FP64 lattice has constant spacing. For a constant
 * addend, the increment is invariant except at a halfway tie. The first
 * result can arrive from another binade. Require three results in the
 * same binade so the second is even on ties and the third establishes
 * the stable increment. Stop before crossing another binade. */
static char const sixel_km_metal_q31_repeat_math[] =
    "static ulong km_q31_step(ulong sum, ulong weight, uint color,\n"
    "                         bool fused, bool mass) {\n"
    " if (mass) return km_q31_add(sum, weight);\n"
    " return km_q31_update(sum, km_q31_mantissa(weight), color,\n"
    "                       1106-int(weight >> 52u), fused);\n"
    "}\n"
    "static ulong km_q31_repeat(ulong sum, ulong weight, uint color,\n"
    "                           bool fused, bool mass, uint count) {\n"
    " while (count) {\n"
    "  ulong first = km_q31_step(sum, weight, color, fused, mass);\n"
    "  if (--count == 0u) return first;\n"
    "  ulong second = km_q31_step(first, weight, color, fused, mass);\n"
    "  if (--count == 0u) return second;\n"
    "  sum = km_q31_step(second, weight, color, fused, mass);\n"
    "  --count;\n"
    "  if ((first >> 52u) == (second >> 52u) &&\n"
    "      (second >> 52u) == (sum >> 52u)) {\n"
    "   ulong step = sum-second;\n"
    "   if (!step) return sum;\n"
    "   ulong room = 0xffffffffffffful-(sum & 0xffffffffffffful);\n"
    "   uint skip = uint(min(ulong(count), room/step));\n"
    "   sum += ulong(skip)*step;\n"
    "   count -= skip;\n"
    "  }\n"
    " }\n"
    " return sum;\n"
    "}\n";

/* In the current binade each contribution is an exact number of ULPs
 * plus a remainder. Only a halfway remainder depends on the incoming
 * mantissa parity. Store the integer increments for both parities.
 * An overflowing increment is only used to reject that prefix. */
static char const sixel_km_metal_q31_parity_math[] =
    "static ulong2 km_q31_increments(ulong2 term, int shift) {\n"
    " if (!any(term != 0)) return 0;\n"
    " int top = km_q31_top(term);\n"
    " if (shift > top+1) return 0;\n"
    " if (top-shift >= 53) return ulong2(1ul << 53u);\n"
    " if (shift <= 0) return ulong2(term.x << -shift);\n"
    " ulong integral, tail, half_point;\n"
    " if (shift > 64) {\n"
    "  int high_shift = shift-64;\n"
    "  integral = term.y >> high_shift;\n"
    "  tail = (term.y & ((1ul << high_shift)-1u)) << 1u;\n"
    "  tail |= ulong(term.x != 0);\n"
    "  half_point = 1ul << high_shift;\n"
    " } else if (shift == 64) {\n"
    "  integral = term.y;\n"
    "  tail = term.x;\n"
    "  half_point = 1ul << 63u;\n"
    " } else {\n"
    "  integral = (term.x >> shift) | (term.y << (64-shift));\n"
    "  tail = term.x & ((1ul << shift)-1u);\n"
    "  half_point = 1ul << (shift-1);\n"
    " }\n"
    " if (tail != half_point) return ulong2(integral+ulong(tail>half_point));\n"
    " return integral + ulong2(integral & 1u, (integral+1u) & 1u);\n"
    "}\n"
    "static ulong2 km_q31_transition(ulong sum, ulong weight, uint color,\n"
    "                               bool fused, bool mass) {\n"
    " int ulp = int(sum >> 52u)-1075;\n"
    " if (mass) return km_q31_increments(\n"
    "  ulong2(km_q31_mantissa(weight), 0), 1075-int(weight >> 52u)+ulp);\n"
    " if (!color) return 0;\n"
    " ulong mantissa = km_q31_mantissa(weight);\n"
    " int fraction = 1106-int(weight >> 52u);\n"
    " ulong2 product = km_q31_multiply(mantissa, color);\n"
    " if (fused) return km_q31_increments(product, fraction+ulp);\n"
    " ulong rounded = km_q31_round_product(product, km_q31_top(product),\n"
    "                                       fraction);\n"
    " return km_q31_increments(ulong2(km_q31_mantissa(rounded),0),\n"
    "                          1075-int(rounded >> 52u)+ulp);\n"
    "}\n"
    "static ulong2 km_q31_join(ulong2 before, ulong2 after) {\n"
    " return before + ulong2(after[before.x & 1u],\n"
    "                        after[(before.y+1u) & 1u]);\n"
    "}\n";

/* A SIMD group processes one FP64 accumulator. Compose ordered parity
 * transitions for the next contributions and commit only the prefix that
 * stays inside the binade. Cross its boundary with the scalar FP64 update.
 * Dispatch barriers carry the resulting bits into the next slice. */
/* Accel: KMEANS-STAGED-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_q31_continued[] =
    "kernel void km_stage_q31_continue(\n"
    " device const packed_uint3 *points [[buffer(0)]],\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " device const ulong *values [[buffer(4)]],\n"
    " device Q31Run *runs [[buffer(5)]], constant uint2 &pass [[buffer(6)]],\n"
    " device const ulong4 *seeds [[buffer(7)]],\n"
    " uint i [[threadgroup_position_in_grid]],\n"
    " ushort lane [[thread_index_in_simdgroup]],\n"
    " ushort lanes [[threads_per_simdgroup]]) {\n"
    " uint component = i%4u;\n"
    " device Q31Run &run = runs[i/4u];\n"
    " uint first = run.first+pass.x;\n"
    " if (first >= run.end) return;\n"
    " uint end = min(run.first+pass.y, run.end);\n"
    " ulong sum = pass.x ? run.sums[component] :\n"
    "             (p.z ? seeds[run.first][component] : 0);\n"
    " bool mass = component == 0u;\n"
    " uint color = mass ? 0u : component-1u;\n"
    " bool fused = (p.w & (1u << color)) != 0;\n"
    " uint j = first;\n"
    " while (j < end) {\n"
    "  // Color channels can stay zero for an entire mixed run.\n"
    "  if (!sum && !mass) {\n"
    "   uint at = j+lane;\n"
    "   bool positive = at < end && points[values[4u*at+1u]][color];\n"
    "   uint offset = simd_min(positive ? uint(lane) : uint(lanes));\n"
    "   j += min(offset, end-j);\n"
    "   if (offset == lanes) continue;\n"
    "  }\n"
    "  // Keep the cheap constant-input recurrence for identical runs.\n"
    "  uint last = j;\n"
    "  if (lane == 0u) {\n"
    "   while (last+1u < end) {\n"
    "    uint same = uint(values[4u*last+3u]);\n"
    "    if (!same) break;\n"
    "    last = min(last+same, end-1u);\n"
    "   }\n"
    "  }\n"
    "  last = simd_broadcast_first(last);\n"
    "  if (last > j || !sum) {\n"
    "   if (lane == 0u) {\n"
    "    ulong w = values[4u*j];\n"
    "    uint c = mass ? 0u : uint3(points[values[4u*j+1u]])[color];\n"
    "    sum = km_q31_repeat(sum, w, c, fused, mass, last-j+1u);\n"
    "   }\n"
    "   sum = as_type<ulong>(simd_broadcast_first(as_type<uint2>(sum)));\n"
    "   j = last+1u;\n"
    "   continue;\n"
    "  }\n"
    "  uint block = min(uint(lanes), end-j);\n"
    "  ulong2 delta = 0;\n"
    "  if (lane < block) {\n"
    "   uint at = j+lane;\n"
    "   ulong w = values[4u*at];\n"
    "   uint c = mass ? 0u : uint3(points[values[4u*at+1u]])[color];\n"
    "   delta = km_q31_transition(sum, w, c, fused, mass);\n"
    "  }\n"
    "  for (ushort n = 1; n < lanes; n *= 2) {\n"
    "   uint4 previous = simd_shuffle_up(as_type<uint4>(delta), n);\n"
    "   ulong2 before = as_type<ulong2>(previous);\n"
    "   if (lane >= n) delta = km_q31_join(before, delta);\n"
    "  }\n"
    "  ulong amount = delta[sum & 1u];\n"
    "  ulong room = 0xffffffffffffful-(sum & 0xffffffffffffful);\n"
    "  uint used = simd_max(lane < block && amount <= room ? lane+1u : 0u);\n"
    "  if (used) {\n"
    "   uint2 chosen = simd_shuffle(as_type<uint2>(amount), ushort(used-1u));\n"
    "   sum += as_type<ulong>(chosen);\n"
    "   j += used;\n"
    "  }\n"
    "  if (used < block) {\n"
    "   if (lane == 0u) {\n"
    "    ulong w = values[4u*j];\n"
    "    uint c = mass ? 0u : uint3(points[values[4u*j+1u]])[color];\n"
    "    sum = km_q31_step(sum, w, c, fused, mass);\n"
    "   }\n"
    "   sum = as_type<ulong>(simd_broadcast_first(as_type<uint2>(sum)));\n"
    "   ++j;\n"
    "  }\n"
    " }\n"
    " if (lane == 0u) {\n"
    "  run.sums[component] = sum;\n"
    "  if (end == run.end && component == 0u) {\n"
    "   order[run.placement-1u] = i/4u+1u;\n"
    "   order[run.placement] |= 0xf0000000u;\n"
    "  }\n"
    " }\n"
    "}\n";

/* Weight times binary32 uses at most 77 significand bits. Align the
 * larger operand at bit 126. Close operands remain exact through signed
 * cancellation. For distant operands the sticky tail preserves rounding. */
static char const sixel_km_metal_icc_math[] =
    "static ulong km_icc_round(ulong2 magnitude, int base, ulong sign) {\n"
    " if (!any(magnitude != 0)) return 0;\n"
    " int top = km_q31_top(magnitude);\n"
    " int shift = top-52;\n"
    " ulong rounded;\n"
    " if (shift > 0) {\n"
    "  ulong tail = km_q31_align(magnitude, 2-shift).x;\n"
    "  rounded = km_q31_rne(tail >> 2u, tail & 3u, 2u);\n"
    " } else {\n"
    "  rounded = magnitude.x << -shift;\n"
    " }\n"
    " return sign | ((ulong(top+base+1022) << 52u) + rounded);\n"
    "}\n"
    "static ulong km_icc_accumulate(ulong sum, ulong2 product, int power,\n"
    "                               ulong sign) {\n"
    " if (!sum) return km_icc_round(product, power, sign);\n"
    " ulong magnitude = sum & 0x7ffffffffffffffful;\n"
    " int sum_exp = int(magnitude >> 52u)-1023;\n"
    " int base = max(sum_exp, km_q31_top(product)+power)-126;\n"
    " ulong2 a = km_q31_align(ulong2(km_q31_mantissa(magnitude), 0),\n"
    "                         sum_exp-52-base);\n"
    " ulong2 b = km_q31_align(product, power-base);\n"
    " ulong sum_sign = sum & 0x8000000000000000ul;\n"
    " if (sum_sign == sign) {\n"
    "  ulong low = a.x+b.x;\n"
    "  return km_icc_round(ulong2(low, a.y+b.y+ulong(low<a.x)), base, sign);\n"
    " }\n"
    " if (a.y < b.y || (a.y == b.y && a.x < b.x)) {\n"
    "  return km_icc_round(ulong2(b.x-a.x, b.y-a.y-ulong(b.x<a.x)),\n"
    "                       base, sign);\n"
    " }\n"
    " return km_icc_round(ulong2(a.x-b.x, a.y-b.y-ulong(a.x<b.x)),\n"
    "                     base, sum_sign);\n"
    "}\n"
    "static ulong km_icc_step(ulong sum, ulong weight, uint color,\n"
    "                         bool fused, bool mass) {\n"
    " if (mass) return km_q31_add(sum, weight);\n"
    " uint magnitude = color & 0x7fffffffu;\n"
    " if (!magnitude) return sum;\n"
    " ulong sign = ulong(color & 0x80000000u) << 32u;\n"
    " int power = int(weight >> 52u)-1075+int(magnitude >> 23u)-150;\n"
    " ulong2 product = km_q31_multiply(km_q31_mantissa(weight),\n"
    "                                 (magnitude & 0x7fffffu) | 0x800000u);\n"
    " if (!fused && sum) {\n"
    "  ulong rounded = km_icc_round(product, power, 0);\n"
    "  product = ulong2(km_q31_mantissa(rounded), 0);\n"
    "  power = int(rounded >> 52u)-1075;\n"
    " }\n"
    " return km_icc_accumulate(sum, product, power, sign);\n"
    "}\n";

/* Identical consecutive visible samples can be encoded as a run. Walk
 * three steps before skipping stable increments inside one signed binade.
 * The skip stops before a sign or exponent transition. On downward
 * steps, round the lower endpoint separately across its half-sized ULP. */
static char const sixel_km_metal_icc_repeat[] =
    "static ulong km_icc_repeat(ulong sum, ulong w, uint c, bool fused,\n"
    "                           bool mass, uint count) {\n"
    " while (count) {\n"
    "  ulong first = km_icc_step(sum,w,c,fused,mass);\n"
    "  if (--count == 0u) return first;\n"
    "  ulong second = km_icc_step(first,w,c,fused,mass);\n"
    "  if (--count == 0u) return second;\n"
    "  sum = km_icc_step(second,w,c,fused,mass);\n"
    "  --count;\n"
    "  if ((first >> 52u) == (second >> 52u) &&\n"
    "      (second >> 52u) == (sum >> 52u)) {\n"
    "   if (second == sum) return sum;\n"
    "   bool up = sum > second;\n"
    "   ulong step = up ? sum-second : second-sum;\n"
    "   ulong mantissa = sum & 0xffffffffffffful;\n"
    "   ulong room = up ? 0xffffffffffffful-mantissa :\n"
    "                mantissa-ulong(mantissa != 0);\n"
    "   uint skip = uint(min(ulong(count),room/step));\n"
    "   if (up) sum += ulong(skip)*step;\n"
    "   else sum -= ulong(skip)*step;\n"
    "   count -= skip;\n"
    "  }\n"
    " }\n"
    " return sum;\n"
    "}\n";

/* The common sparse merge compares the 24-bit bin key and source ordinal.
 * A separate device lane follows each of the four ordered accumulators. */
/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_kernels[] =
    "struct ICCTaps { uint color[3], padding, keys[8]; ulong weights[8]; };\n"
    "struct ICCSource { uint tap, repeat; };\n"
    "kernel void km_stage_icc_tiles(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device KMKey *keys [[buffer(1)]], constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " uint i [[thread_position_in_grid]],\n"
    " uint lane [[thread_index_in_threadgroup]]) {\n"
    " threadgroup KMKey tile[128];\n"
    " KMKey key = {0x1p24f, i};\n"
    " if (i < p.x) {\n"
    "  device const ICCTaps &tap = input[source[i/8u].tap];\n"
    "  if (tap.weights[i%8u]) key.proj = float(tap.keys[i%8u]);\n"
    " }\n"
    " km_sort_tile(tile, key, lane);\n"
    " keys[i] = tile[lane];\n"
    "}\n"
    "kernel void km_stage_icc_order(\n"
    " device const KMKey *keys [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x || keys[i].proj == 0x1p24f || !km_bin_start(keys,i))\n"
    "  return;\n"
    " uint at = 2u*(keys[i].idx+1u);\n"
    " // The slot addresses scratch. The source ordinal still orders bins.\n"
    " uint slot = atomic_fetch_add_explicit(order, 1u, memory_order_relaxed);\n"
    " atomic_store_explicit(order+at, slot+1u, memory_order_relaxed);\n"
    " atomic_store_explicit(order+at+1u, uint(keys[i].proj),\n"
    "                       memory_order_relaxed);\n"
    "}\n"
    "kernel void km_stage_icc_moments(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device const KMKey *keys [[buffer(1)]],\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device ulong *seeds [[buffer(6)]],\n"
    " uint tid [[thread_position_in_grid]]) {\n"
    " uint i = tid/4u, channel = tid%4u;\n"
    " if (i >= p.x || keys[i].proj == 0x1p24f || !km_bin_start(keys,i))\n"
    "  return;\n"
    " bool mass = channel == 0u;\n"
    " uint c = mass ? 0u : channel-1u;\n"
    " bool fused = (p.w & (1u<<c)) != 0;\n"
    " uint at = 2u*(keys[i].idx+1u);\n"
    " uint seed = 4u*(order[at]-1u)+channel;\n"
    " ulong sum = seeds[seed];\n"
    " uint end = i;\n"
    " do {\n"
    "  uint idx = keys[end].idx, corner = idx%8u;\n"
    "  ICCSource next = source[idx/8u];\n"
    "  uint tap_id = next.tap, repeat = next.repeat;\n"
    "  ++end;\n"
    "  // Group only identical transitions adjacent within this bin.\n"
    "  while (end < p.x && keys[end].proj == keys[i].proj) {\n"
    "   idx = keys[end].idx;\n"
    "   next = source[idx/8u];\n"
    "   if (idx%8u != corner || next.tap != tap_id) break;\n"
    "   repeat += next.repeat;\n"
    "   ++end;\n"
    "  }\n"
    "  device const ICCTaps &tap = input[tap_id];\n"
    "  sum = km_icc_repeat(sum,tap.weights[corner],tap.color[c],fused,\n"
    "                       mass,repeat);\n"
    " } while (end < p.x && !km_bin_start(keys,end));\n"
    " seeds[seed] = sum;\n"
    " if (mass) order[at+1u] |= 0x80000000u;\n"
    "}\n";

/* Merge adjacent ascending runs of source/corner ordinals in place.
 * A bin's leader owns its links. No run from another bin enters the merge. */
static char const sixel_km_metal_icc_hash_sort[] =
    "struct ICCNode { uint next, bucket; };\n"
    "static uint km_icc_last_in_run(device const ICCNode *nodes, uint i) {\n"
    " for (uint next = nodes[i-1u].next; next && next > i;\n"
    "      next = nodes[i-1u].next) i = next;\n"
    " return i;\n"
    "}\n"
    "static uint km_icc_merge_list(device ICCNode *nodes, uint head) {\n"
    " for (;;) {\n"
    "  uint out = 0u, tail = 0u;\n"
    "  while (head) {\n"
    "   uint left = head;\n"
    "   uint end = km_icc_last_in_run(nodes,left);\n"
    "   uint right = nodes[end-1u].next;\n"
    "   if (!right) {\n"
    "    if (!tail) return left;\n"
    "    nodes[tail-1u].next = left;\n"
    "    break;\n"
    "   }\n"
    "   nodes[end-1u].next = 0u;\n"
    "   end = km_icc_last_in_run(nodes,right);\n"
    "   head = nodes[end-1u].next;\n"
    "   nodes[end-1u].next = 0u;\n"
    "   while (left || right) {\n"
    "    bool take_left = !right || (left && left < right);\n"
    "    uint next = take_left ? left : right;\n"
    "    if (take_left) left = nodes[next-1u].next;\n"
    "    else right = nodes[next-1u].next;\n"
    "    if (tail) nodes[tail-1u].next = next;\n"
    "    else out = next;\n"
    "    tail = next;\n"
    "   }\n"
    "  }\n"
    "  head = out;\n"
    " }\n"
    "}\n";

/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_hash_kernels[] =
    "struct ICCHashBin { atomic_uint key, head; };\n"
    "struct ICCHot {\n"
    " atomic_uint count; uint keys[256]; atomic_uint first[256];\n"
    "};\n"
    "kernel void km_stage_icc_hash_insert(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device ICCNode *nodes [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device ICCHashBin *table [[buffer(7)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x) return;\n"
    " nodes[i].bucket = 0xffffffffu;\n"
    " device const ICCTaps &tap = input[source[i/8u].tap];\n"
    " if (!tap.weights[i%8u]) return;\n"
    " uint key = tap.keys[i%8u]+1u;\n"
    " uint slot = key*0x9e3779b1u;\n"
    " slot = (slot ^ (slot >> 16u)) & p.y;\n"
    " for (uint probe=0u; probe<64u; ++probe) {\n"
    "  uint expected = 0u;\n"
    "  bool acquired = atomic_compare_exchange_weak_explicit(\n"
    "     &table[slot].key,\n"
    "     &expected,key,memory_order_relaxed,memory_order_relaxed);\n"
    "  if (acquired || expected == key) {\n"
    "   nodes[i].next = atomic_exchange_explicit(&table[slot].head,i+1u,\n"
    "                                           memory_order_relaxed);\n"
    "   nodes[i].bucket = slot;\n"
    "   return;\n"
    "  }\n"
    "  if (expected) slot = (slot+1u) & p.y;\n"
    " }\n"
    " atomic_store_explicit(order,1u,memory_order_relaxed);\n"
    "}\n"
    "kernel void km_stage_icc_hash_order(\n"
    " device ICCNode *nodes [[buffer(1)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device ICCHashBin *table [[buffer(7)]],\n"
    " device ICCHot *hot [[buffer(8)]],\n"
    " constant uint &hot_min [[buffer(10)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x || nodes[i].bucket == 0xffffffffu) return;\n"
    " uint bucket = nodes[i].bucket;\n"
    " uint head = atomic_load_explicit(\n"
    "     &table[bucket].head,memory_order_relaxed);\n"
    " if (head != i+1u) return;\n"
    " uint sorted = 0u;\n"
    " for (uint count=0u; head; ++count) {\n"
    "  if (count == 64u) {\n"
    "   // Bound the probe of the suffix before committing to a bitmap.\n"
    "   if (p.z == 1u || p.z == 3u) {\n"
    "    uint end = head;\n"
    "    for (uint n=64u; end && n+1u<hot_min; ++n)\n"
    "     end = nodes[end-1u].next;\n"
    "    if (end) {\n"
    "     uint job = atomic_fetch_add_explicit(&hot->count,1u,\n"
    "                                           memory_order_relaxed);\n"
    "     // The host caps the number of tags via the minimum length.\n"
    "     uint key = atomic_load_explicit(&table[bucket].key,\n"
    "                                         memory_order_relaxed);\n"
    "     hot->keys[job] = key-1u;\n"
    "     atomic_store_explicit(hot->first+job,0xffffffffu,\n"
    "                            memory_order_relaxed);\n"
    "     atomic_store_explicit(&table[bucket].key,key|((job+1u)<<24u),\n"
    "                           memory_order_relaxed);\n"
    "     return;\n"
    "    }\n"
    "   }\n"
    "   uint tail = km_icc_last_in_run(nodes,sorted);\n"
    "   nodes[tail-1u].next = head;\n"
    "   sorted = km_icc_merge_list(nodes,sorted);\n"
    "   atomic_fetch_add_explicit(order+1u,1u,memory_order_relaxed);\n"
    "   break;\n"
    "  }\n"
    "  uint next = nodes[head-1u].next;\n"
    "  if (!sorted || head < sorted) {\n"
    "   nodes[head-1u].next = sorted;\n"
    "   sorted = head;\n"
    "  } else {\n"
    "   uint prev = sorted;\n"
    "   uint after = nodes[prev-1u].next;\n"
    "   while (after && after < head) {\n"
    "    prev = after;\n"
    "    after = nodes[prev-1u].next;\n"
    "   }\n"
    "   nodes[head-1u].next = after;\n"
    "   nodes[prev-1u].next = head;\n"
    "  }\n"
    "  head = next;\n"
    " }\n"
    " uint key = atomic_load_explicit(\n"
    "     &table[bucket].key,memory_order_relaxed);\n"
    " atomic_store_explicit(order+2u*sorted,sorted,memory_order_relaxed);\n"
    " atomic_store_explicit(order+2u*sorted+1u,key-1u,memory_order_relaxed);\n"
    "}\n";

/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_hash_moments[] =
    "kernel void km_stage_icc_hash_moments(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device const ICCNode *nodes [[buffer(1)]],\n"
    " device uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device ulong *seeds [[buffer(6)]],\n"
    " uint tid [[thread_position_in_grid]]) {\n"
    " uint i = tid/4u, channel = tid%4u;\n"
    " if (i >= p.x) return;\n"
    " uint placement = order[2u*(i+1u)];\n"
    " if (!placement || (placement & 0x80000000u)) return;\n"
    " bool mass = channel == 0u;\n"
    " uint c = mass ? 0u : channel-1u;\n"
    " bool fused = (p.w & (1u<<c)) != 0;\n"
    " ulong sum = seeds[tid];\n"
    " uint node = i+1u;\n"
    " do {\n"
    "  uint idx = node-1u;\n"
    "  ICCSource record = source[idx/8u];\n"
    "  device const ICCTaps &tap = input[record.tap];\n"
    "  ulong w = tap.weights[idx%8u];\n"
    "  sum = record.repeat == 1u ? km_icc_step(sum,w,tap.color[c],fused,mass)\n"
    "   : km_icc_repeat(sum,w,tap.color[c],fused,mass,record.repeat);\n"
    "  node = nodes[idx].next;\n"
    " } while (node);\n"
    " seeds[tid] = sum;\n"
    " if (mass) order[2u*(i+1u)+1u] |= 0x80000000u;\n"
    "}\n";

/* A set bit represents a source/corner ordinal. The bitmap needs no
 * permutation and the first set bit places the bin in CPU encounter order. */
/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_hot_bits[] =
    "kernel void km_stage_icc_hot_clear(\n"
    " constant uint &words [[buffer(10)]], device uint *masks [[buffer(9)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i < words) masks[i] = 0u;\n"
    "}\n"
    "kernel void km_stage_icc_hot_mark(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device const ICCNode *nodes [[buffer(1)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device ICCHashBin *table [[buffer(7)]],\n"
    " device ICCHot &hot [[buffer(8)]],\n"
    " device atomic_uint *masks [[buffer(9)]],\n"
    " constant uint &page [[buffer(10)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " if (i >= p.x) return;\n"
    " if (!atomic_load_explicit(&hot.count,memory_order_relaxed)) return;\n"
    " uint job;\n"
    " if (p.z == 2u) {\n"
    "  device const ICCTaps &tap = input[source[i/8u].tap];\n"
    "  if (!tap.weights[i%8u]) return;\n"
    "  job = tap.keys[i%8u];\n"
    " } else {\n"
    "  uint bucket = nodes[i].bucket;\n"
    "  if (bucket == 0xffffffffu) return;\n"
    "  uint id = atomic_load_explicit(&table[bucket].key,\n"
    "                                 memory_order_relaxed) >> 24u;\n"
    "  if (!id) return;\n"
    "  job = id-1u;\n"
    " }\n"
    " if (p.z == 3u) {\n"
    "  // Exactly one nonzero corner of a tap can address a given bin.\n"
    "  uint record = i/8u, words = (p.x/8u+31u)/32u;\n"
    "  atomic_fetch_or_explicit(masks+job*words+record/32u,\n"
    "                           1u<<(record%32u),memory_order_relaxed);\n"
    "  return;\n"
    " }\n"
    " if (job >= page && job-page < 64u) {\n"
    "  uint words = (p.x+31u)/32u;\n"
    "  atomic_fetch_or_explicit(masks+(job-page)*words+i/32u,1u<<(i%32u),\n"
    "                           memory_order_relaxed);\n"
    " } else if (!page) {\n"
    "  // Reserve every bin before seeding, even without its bitmap.\n"
    "  device atomic_uint *first = hot.first+job;\n"
    "  if (atomic_load_explicit(first,memory_order_relaxed) > i+1u)\n"
    "   atomic_fetch_min_explicit(first,i+1u,memory_order_relaxed);\n"
    " }\n"
    "}\n"
    "kernel void km_stage_icc_hot_order(\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " device ICCHot &hot [[buffer(8)]],\n"
    " device const uint *masks [[buffer(9)]],\n"
    " uint job [[threadgroup_position_in_grid]],\n"
    " ushort lane [[thread_index_in_simdgroup]],\n"
    " ushort lanes [[threads_per_simdgroup]]) {\n"
    " uint count = atomic_load_explicit(&hot.count,memory_order_relaxed);\n"
    " if (job >= count) return;\n"
    " uint first = 0u;\n"
    " if (job < 64u) {\n"
    "  uint words = (p.x+31u)/32u;\n"
    "  device const uint *bits = masks+job*words;\n"
    "  for (uint start=0u; start<words; start+=lanes) {\n"
    "   uint at = start+lane;\n"
    "   uint mask = at < words ? bits[at] : 0u;\n"
    "   uint found = simd_min(mask ? 32u*at+ctz(mask) : 0xffffffffu);\n"
    "   if (found != 0xffffffffu) { first = found+1u; break; }\n"
    "  }\n"
    " } else {\n"
    "  first = atomic_load_explicit(hot.first+job,memory_order_relaxed);\n"
    "  if (first == 0xffffffffu) first = 0u;\n"
    " }\n"
    " if (lane == 0u) {\n"
    "  atomic_store_explicit(hot.first+job,first,memory_order_relaxed);\n"
    "  if (first) {\n"
    "   order[2u*first] = first | 0x80000000u;\n"
    "   order[2u*first+1u] = hot.keys[job];\n"
    "  }\n"
    " }\n"
    "}\n";

/* Within one signed binade, same-sign updates move by an integer
 * number of ULPs. A halfway tie depends on the incoming parity. Compose
 * both parity transitions in ordinal order. A sentinel stops the prefix
 * before a sign change, a compressed record, or an exponent boundary. */
/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_hot_moments[] =
    "static ulong2 km_icc_hot_delta(ulong sum, ulong w, uint c, bool fused,\n"
    "                              bool mass, uint repeat) {\n"
    " uint magnitude = c & 0x7fffffffu;\n"
    " if (!mass && !magnitude) return 0;\n"
    " if (repeat != 1u || (!mass && uint(sum >> 63u) != (c >> 31u)))\n"
    "  return ulong2(1ul << 53u);\n"
    " int ulp = int((sum >> 52u) & 0x7fful)-1075;\n"
    " int power = int(w >> 52u)-1075;\n"
    " ulong2 term = ulong2(km_q31_mantissa(w),0);\n"
    " if (!mass) {\n"
    "  power += int(magnitude >> 23u)-150;\n"
    "  term = km_q31_multiply(term.x,(magnitude & 0x7fffffu) | 0x800000u);\n"
    "  if (!fused) {\n"
    "   ulong product = km_icc_round(term,power,0);\n"
    "   term = ulong2(km_q31_mantissa(product),0);\n"
    "   power = int(product >> 52u)-1075;\n"
    "  }\n"
    " }\n"
    " return km_q31_increments(term,ulp-power);\n"
    "}\n"
    "\n"
    "static uint km_icc_hot_prefix(thread ulong &sum, ulong2 delta,\n"
    "                              ushort lane, ushort lanes) {\n"
    " for (ushort n=1; n<lanes; n*=2) {\n"
    "  uint4 previous = simd_shuffle_up(as_type<uint4>(delta),n);\n"
    "  ulong2 before = as_type<ulong2>(previous);\n"
    "  if (lane >= n) delta = km_q31_join(before,delta);\n"
    " }\n"
    " ulong amount = delta[sum & 1u];\n"
    " ulong room = 0xffffffffffffful-(sum & 0xffffffffffffful);\n"
    " uint used = simd_max(amount <= room ? uint(lane)+1u : 0u);\n"
    " if (used) {\n"
    "  uint2 chosen = simd_shuffle(as_type<uint2>(amount),ushort(used-1u));\n"
    "  sum += as_type<ulong>(chosen);\n"
    " }\n"
    " return used;\n"
    "}\n"
    "\n"
    "kernel void km_stage_icc_hot_finish(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device ulong *seeds [[buffer(6)]], device ICCHot &hot [[buffer(8)]],\n"
    " device const uint *masks [[buffer(9)]],\n"
    " constant uint &page [[buffer(10)]],\n"
    " uint group [[threadgroup_position_in_grid]],\n"
    " ushort lane [[thread_index_in_simdgroup]],\n"
    " ushort lanes [[threads_per_simdgroup]]) {\n"
    " uint job = page+group/4u, channel = group%4u;\n"
    " uint first = atomic_load_explicit(hot.first+job,memory_order_relaxed);\n"
    " if (!first) return;\n"
    " uint seed = 4u*(first-1u)+channel;\n"
    " ulong sum = seeds[seed];\n"
    " bool mass = channel == 0u;\n"
    " uint c = mass ? 0u : channel-1u;\n"
    " bool fused = (p.w & (1u<<c)) != 0u;\n"
    " uint words = (p.x+31u)/32u;\n"
    " device const uint *bits = masks+(job-page)*words;\n"
    " for (uint word = (first-1u)/32u; word<words; ++word) {\n"
    "  uint mask = bits[word];\n"
    "  while (mask) {\n"
    "   if (sum) {\n"
    "    ulong2 delta = 0u;\n"
    "    uint offset = lanes == 32u ? 0u : (ctz(mask)/lanes)*lanes;\n"
    "    uint bit = offset+lane;\n"
    "    if (mask & (1u<<bit)) {\n"
    "     uint i = 32u*word+bit;\n"
    "     ICCSource record = source[i/8u];\n"
    "     device const ICCTaps &tap = input[record.tap];\n"
    "     delta = km_icc_hot_delta(sum,tap.weights[i%8u],tap.color[c],\n"
    "                              fused,mass,record.repeat);\n"
    "    }\n"
    "    uint used = km_icc_hot_prefix(sum,delta,lane,lanes);\n"
    "    if (used) {\n"
    "     uint consumed = offset+used;\n"
    "     if (consumed == 32u) break;\n"
    "     mask &= 0xffffffffu << consumed;\n"
    "     if (used == lanes && mask) continue;\n"
    "    }\n"
    "   }\n"
    "   if (mask) {\n"
    "    uint next = ctz(mask);\n"
    "    if (lane == 0u) {\n"
    "     uint i = 32u*word+next;\n"
    "     ICCSource record = source[i/8u];\n"
    "     device const ICCTaps &tap = input[record.tap];\n"
    "     sum = km_icc_repeat(sum,tap.weights[i%8u],tap.color[c],fused,mass,\n"
    "                         record.repeat);\n"
    "    }\n"
    "    sum = as_type<ulong>(simd_broadcast_first(as_type<uint2>(sum)));\n"
    "    mask &= mask-1u;\n"
    "   }\n"
    "  }\n"
    " }\n"
    " if (lane == 0u) {\n"
    "  seeds[seed] = sum;\n"
    "  if (mass) order[2u*first+1u] |= 0x80000000u;\n"
    " }\n"
    "}\n";

/* Pack each bin's record bitmap in ordinal order. The threadgroup prefix
 * assigns disjoint output spans without sorting or revisiting the frame. */
/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_compact_order_source[] =
    "struct ICCCompact {\n"
    " atomic_uint head;\n"
    " uint begin[256], end[256];\n"
    "};\n"
    "\n"
    "kernel void km_stage_icc_compact_order(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device atomic_uint *order [[buffer(2)]],\n"
    " constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device const ICCHot &hot [[buffer(8)]],\n"
    " device const uint *masks [[buffer(9)]],\n"
    " device ICCCompact &out [[buffer(11)]],\n"
    " uint job [[threadgroup_position_in_grid]],\n"
    " uint thread_id [[thread_index_in_threadgroup]],\n"
    " ushort lane [[thread_index_in_simdgroup]],\n"
    " ushort lanes [[threads_per_simdgroup]]) {\n"
    " uint count_jobs = atomic_load_explicit(&hot.count,\n"
    "                                        memory_order_relaxed);\n"
    " if (job >= count_jobs) return;\n"
    " uint words = (p.x/8u+31u)/32u;\n"
    " device const uint *bits = masks+job*words;\n"
    " uint begin = words*thread_id/128u, end = words*(thread_id+1u)/128u;\n"
    " uint count = 0u;\n"
    " for (uint word=begin; word<end; ++word) count += popcount(bits[word]);\n"
    " uint in_group = simd_prefix_exclusive_sum(count);\n"
    " uint group = thread_id/lanes;\n"
    " threadgroup uint sizes[16], destination;\n"
    " if (lane+1u == lanes) sizes[group] = in_group+count;\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " if (thread_id == 0u) {\n"
    "  uint total = 0u;\n"
    "  for (uint g=0u; g<128u/lanes; ++g) total += sizes[g];\n"
    "  destination = atomic_fetch_add_explicit(&out.head,total,\n"
    "                                           memory_order_relaxed);\n"
    "  out.begin[job] = destination;\n"
    "  out.end[job] = destination+total;\n"
    " }\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " uint rank = in_group;\n"
    " for (uint g=0u; g<group; ++g) rank += sizes[g];\n"
    " device uint *ordinals = (device uint *)(&out+1);\n"
    " uint key = hot.keys[job];\n"
    " for (uint word=begin; word<end; ++word) {\n"
    "  for (uint mask=bits[word]; mask; mask&=mask-1u) {\n"
    "   uint record = 32u*word+ctz(mask);\n"
    "   device const ICCTaps &tap = input[source[record].tap];\n"
    "   uint corner = 0u;\n"
    "   for (; corner<8u; ++corner)\n"
    "    if (tap.keys[corner] == key && tap.weights[corner]) break;\n"
    "   if (corner == 8u) {\n"
    "    atomic_store_explicit(order,1u,memory_order_relaxed);\n"
    "    return;\n"
    "   }\n"
    "   uint ordinal = record*8u+corner;\n"
    "   ordinals[destination+rank] = ordinal;\n"
    "   if (!rank) {\n"
    "    uint at = 2u*(ordinal+1u);\n"
    "    atomic_store_explicit(order+at,(ordinal+1u)|0x80000000u,\n"
    "                         memory_order_relaxed);\n"
    "    atomic_store_explicit(order+at+1u,key,memory_order_relaxed);\n"
    "   }\n"
    "   ++rank;\n"
    "  }\n"
    " }\n"
    "}\n";

/* Compact ordinals fill a SIMD group even when the original records are
 * far apart. The existing FP64 prefix and scalar boundary rules still apply. */
/* Accel: KMEANS-STAGED-ICC-SOFT-BINS metal-fp32 */
static char const sixel_km_metal_icc_compact_finish_source[] =
    "kernel void km_stage_icc_compact_finish(\n"
    " device const ICCTaps *input [[buffer(0)]],\n"
    " device uint *order [[buffer(2)]], constant uint4 &p [[buffer(3)]],\n"
    " device const ICCSource *source [[buffer(5)]],\n"
    " device ulong *seeds [[buffer(6)]],\n"
    " device const ICCCompact &out [[buffer(11)]],\n"
    " uint group [[threadgroup_position_in_grid]],\n"
    " ushort lane [[thread_index_in_simdgroup]],\n"
    " ushort lanes [[threads_per_simdgroup]]) {\n"
    " uint job = group/4u, channel = group%4u;\n"
    " uint at = out.begin[job], end = out.end[job];\n"
    " if (at == end) return;\n"
    " device const uint *ordinals = (device const uint *)(&out+1);\n"
    " uint first = ordinals[at]+1u;\n"
    " uint seed = 4u*(first-1u)+channel;\n"
    " ulong sum = seeds[seed];\n"
    " bool mass = channel == 0u;\n"
    " uint c = mass ? 0u : channel-1u;\n"
    " bool fused = (p.w & (1u<<c)) != 0u;\n"
    " while (at < end) {\n"
    "  if (sum) {\n"
    "   ulong2 delta = 0u;\n"
    "   if (at+lane < end) {\n"
    "    uint i = ordinals[at+lane];\n"
    "    ICCSource record = source[i/8u];\n"
    "    device const ICCTaps &tap = input[record.tap];\n"
    "    delta = km_icc_hot_delta(sum,tap.weights[i%8u],tap.color[c],\n"
    "                             fused,mass,record.repeat);\n"
    "   }\n"
    "   uint used = km_icc_hot_prefix(sum,delta,lane,lanes);\n"
    "   at += min(used,end-at);\n"
    "   if (used == lanes || at == end) continue;\n"
    "  }\n"
    "  if (lane == 0u) {\n"
    "   uint i = ordinals[at];\n"
    "   ICCSource record = source[i/8u];\n"
    "   device const ICCTaps &tap = input[record.tap];\n"
    "   sum = km_icc_repeat(sum,tap.weights[i%8u],tap.color[c],fused,mass,\n"
    "                       record.repeat);\n"
    "  }\n"
    "  sum = as_type<ulong>(simd_broadcast_first(as_type<uint2>(sum)));\n"
    "  ++at;\n"
    " }\n"
    " if (lane == 0u) {\n"
    "  seeds[seed] = sum;\n"
    "  if (mass) order[2u*first+1u] |= 0x80000000u;\n"
    " }\n"
    "}\n";

/* Accel: KMEANS-STAGED-BINS metal-fp32 */
static char const sixel_km_metal_sparse_source[] =
    "kernel void km_stage_sparse_tiles(\n"
    "    device const packed_float3 *input [[buffer(0)]],\n"
    "    device KMKey *keys [[buffer(1)]],\n"
    "    device atomic_uint *order [[buffer(2)]],\n"
    "    constant uint4 &p [[buffer(3)]], uint i [[thread_position_in_grid]],\n"
    "    device const packed_float3 *safe [[buffer(5)]],\n"
    "    device const StageRange &range [[buffer(6)]],\n"
    "    uint lane [[thread_index_in_threadgroup]])\n"
    "{\n"
    "    threadgroup KMKey tile[128];\n"
    "    KMKey key = {INFINITY, i};\n"
    "    if (i < p.x) {\n"
    "        float3 c = float3(input[i]);\n"
    "        if (!all(isfinite(c)) || any(c < 0) || any(c > 1)) {\n"
    "            atomic_store_explicit(order, 1u, memory_order_relaxed);\n"
    "        } else if (any(float3(ulong3(c * 0x1p32f)) * 0x1p-32f != c)) {\n"
    "            atomic_store_explicit(order, 1u, memory_order_relaxed);\n"
    "        } else {\n"
    "            key.proj = float(km_stage_bin_key(c, p.y, order, safe,\n"
    "                                              range, i, p.z));\n"
    "        }\n"
    "    }\n"
    "    km_sort_tile(tile, key, lane);\n"
    "    keys[i] = tile[lane];\n"
    "}\n"
    "\n"
    "kernel void km_stage_sparse_reduce(\n"
    "    device const packed_float3 *input [[buffer(0)]],\n"
    "    device const KMKey *keys [[buffer(1)]],\n"
    "    device atomic_uint *order [[buffer(2)]],\n"
    "    constant uint4 &p [[buffer(3)]],\n"
    "    device uint *bins [[buffer(4)]], uint i [[thread_position_in_grid]])\n"
    "{\n"
    "    if (i >= p.x || atomic_load_explicit(order, memory_order_relaxed) ||\n"
    "            !km_bin_start(keys, i))\n"
    "        return;\n"
    "    uint next;\n"
    "    ulong3 sums = km_bin_moments(keys, input, p.x, i, 0x1p32f, next);\n"
    "    device uint *cell = bins + i * 8u;\n"
    "    for (uint c = 0; c < 3; ++c) {\n"
    "        cell[2u * c] = uint(sums[c]);\n"
    "        cell[2u * c + 1u] = uint(sums[c] >> 32u);\n"
    "    }\n"
    "    cell[6] = next - i;\n"
    "    cell[7] = uint(keys[i].proj);\n"
    "    // Each bin has its own first occurrence. Index zero holds failure.\n"
    "    atomic_store_explicit(order + keys[i].idx + 1u, i + 1u,\n"
    "                          memory_order_relaxed);\n"
    "}\n";

/* Sort sortable binary64 keys using integer comparisons. The processor
 * supplies the exact projection bits; the device never rounds a key. */
/* Accel: KMEANS-STAGED-PCA metal-fp32 */
static char const sixel_km_metal_sort_source[] =
    "struct ProjectionKey { ulong key; uint index, padding; };\n"
    "static bool projection_before(ProjectionKey a, ProjectionKey b) {\n"
    " return a.key < b.key || (a.key == b.key && a.index < b.index); }\n"
    "kernel void km_stage_tiles(\n"
    " device ProjectionKey *keys [[buffer(0)]],\n"
    " uint i [[thread_position_in_grid]],\n"
    " uint t [[thread_index_in_threadgroup]]) {\n"
    " threadgroup ProjectionKey tile[128];\n"
    " tile[t] = keys[i];\n"
    " threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    " for (uint n = 2u; n <= 128u; n *= 2u)\n"
    "  for (uint step = n/2u; step; step /= 2u) {\n"
    "   uint u = t ^ step;\n"
    "   if (t < u && projection_before(tile[u],tile[t]) != bool(t&n)) {\n"
    "    ProjectionKey tmp = tile[t]; tile[t] = tile[u]; tile[u] = tmp; }\n"
    "   threadgroup_barrier(mem_flags::mem_threadgroup);\n"
    "  }\n"
    " keys[i] = tile[t];\n"
    "}\n"
    "kernel void km_stage_merge(\n"
    " device const ProjectionKey *src [[buffer(0)]],\n"
    " device ProjectionKey *dst [[buffer(1)]],\n"
    " constant uint2 &p [[buffer(2)]],\n"
    " uint i [[thread_position_in_grid]]) {\n"
    " uint n = p.y, base = i/n*n, other = base^n;\n"
    " uint lo = other, hi = min(other+n,p.x); ProjectionKey k = src[i];\n"
    " while (lo < hi) {\n"
    "  uint mid = lo+(hi-lo)/2u;\n"
    "  if (projection_before(src[mid],k)) lo=mid+1u; else hi=mid;\n"
    " }\n"
    " dst[min(base,other)+(i-base)+(lo-other)] = k;\n"
    "}\n";

void
sixel_kmeans_metal_append_lloyd_shader(void *source)
{
    NSMutableString *text;
    unsigned int i;

    text = (__bridge NSMutableString *)source;
    for (i = 0; i < sizeof(sixel_km_metal_source) /
                    sizeof(sixel_km_metal_source[0]); ++i)
        [text appendString:@(sixel_km_metal_source[i])];
}

void
sixel_kmeans_metal_append_sparse_shader(void *source)
{
    [(__bridge NSMutableString *)source
        appendString:@(sixel_km_metal_sparse_common)];
}

static id<MTLComputePipelineState>
sixel_km_metal_optional_pipeline(id<MTLLibrary> library, NSString *name)
{
    id<MTLFunction> function;
    id<MTLComputePipelineState> pipeline;

    function = [library newFunctionWithName:name];
    pipeline = function == nil ? nil : [sixel_km_metal_device
        newComputePipelineStateWithFunction:function error:NULL];
    [function release];
    return pipeline;
}

static SIXELSTATUS sixel_km_metal_prepare(void)
{
    NSMutableString *source;
    NSString *chunk;
    MTLCompileOptions *options;
    NSError *error;
    id<MTLLibrary> library;
    id<MTLFunction> function;
    char const *names[4];
    size_t index;

    if (sixel_km_metal_initialized) {
        return sixel_km_metal_status;
    }
    /* A transient initialization failure must not poison future requests.
     * The caller holds the lock; discard only unpublished partial state. */
    for (index = 0u; index < 4u; ++index) {
        [sixel_km_metal_pipelines[index] release];
        sixel_km_metal_pipelines[index] = nil;
    }
    [sixel_km_metal_queue release];
    sixel_km_metal_queue = nil;
    [sixel_km_metal_device release];
    sixel_km_metal_status = SIXEL_FALSE;
    sixel_km_metal_device = MTLCreateSystemDefaultDevice();
    if (sixel_km_metal_device == nil) {
        return SIXEL_FALSE;
    }
    sixel_km_metal_status = SIXEL_FEATURE_ERROR;
    sixel_km_metal_queue = [sixel_km_metal_device newCommandQueue];
    if (sixel_km_metal_queue == nil) {
        return sixel_km_metal_status;
    }
    source = [[NSMutableString alloc] init];
    if (source == nil) {
        return SIXEL_BAD_ALLOCATION;
    }
    for (index = 0u; index < sizeof(sixel_km_metal_source) /
                                 sizeof(sixel_km_metal_source[0]);
         ++index) {
        chunk =
            [[NSString alloc] initWithUTF8String:sixel_km_metal_source[index]];
        if (chunk == nil) {
            [source release];
            return SIXEL_BAD_ALLOCATION;
        }
        [source appendString:chunk];
        [chunk release];
    }
    options = [[MTLCompileOptions alloc] init];
    /* Keep the deployment target compatible with pre-macOS-15 SDKs. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    error = nil;
    library = [sixel_km_metal_device newLibraryWithSource:source
                                                  options:options
                                                    error:&error];
    [options release];
    [source release];
    if (library == nil) {
        return sixel_km_metal_status;
    }
    names[0] = "km_assign";
    names[1] = "km_partial";
    names[2] = "km_reduce";
    names[3] = "km_update";
    for (index = 0u; index < 4u; ++index) {
        function = [library
            newFunctionWithName:[NSString stringWithUTF8String:names[index]]];
        if (function == nil) {
            [library release];
            return sixel_km_metal_status;
        }
        sixel_km_metal_pipelines[index] =
            [sixel_km_metal_device newComputePipelineStateWithFunction:function
                                                                 error:&error];
        [function release];
        if (sixel_km_metal_pipelines[index] == nil) {
            [library release];
            return sixel_km_metal_status;
        }
    }
    [library release];
    sixel_km_metal_initialized = 1;
    sixel_km_metal_status = SIXEL_OK;
    return SIXEL_OK;
}

int
sixel_kmeans_metal_staged_enabled(void)
{
    char const *profile;

    if (!sixel_diagnostics_trace_topic_is_enabled("kmeans_backend"))
        return 1;
    profile = sixel_compat_getenv("SIXEL_KMEANS_GPU_PROFILE");
    return profile == NULL || strcmp(profile, "cpu-stages") != 0;
}

/* Called under the backend lock. An unavailable optional kernel must not
 * change the established Lloyd backend or block the CPU fallback. */
static void
sixel_km_metal_prepare_staged(void)
{
    NSMutableString *source;
    MTLCompileOptions *options;
    id<MTLLibrary> library;

    if (sixel_km_metal_staged_checked)
        return;
    sixel_km_metal_staged_checked = 1;
    source = [NSMutableString stringWithString:
        @"#include <metal_stdlib>\nusing namespace metal;\n"];
    [source appendString:@(sixel_km_metal_score_source)];
    [source appendString:@(sixel_km_metal_sparse_common)];
    [source appendString:@(sixel_km_metal_adaptive)];
    [source appendString:@(sixel_km_metal_bin_source)];
    [source appendString:@(sixel_km_metal_sparse_source)];
    [source appendString:@(sixel_km_metal_sort_source)];
    options = [[MTLCompileOptions alloc] init];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
    library = [sixel_km_metal_device newLibraryWithSource:source
                                                  options:options error:NULL];
    [options release];
    if (library == nil)
        return;
    sixel_km_metal_score = sixel_km_metal_optional_pipeline(library,
                                                            @"km_score_owner");
    sixel_km_metal_bin = sixel_km_metal_optional_pipeline(library,
                                                         @"km_stage_bin");
    sixel_km_metal_bin_order = sixel_km_metal_optional_pipeline(library,
        @"km_stage_bin_order");
    sixel_km_metal_sparse.tiles = sixel_km_metal_optional_pipeline(library,
        @"km_stage_sparse_tiles");
    sixel_km_metal_sparse.merge = sixel_km_metal_optional_pipeline(library,
        @"km_stage_sparse_merge");
    sixel_km_metal_sparse.reduce = sixel_km_metal_optional_pipeline(library,
        @"km_stage_sparse_reduce");
    sixel_km_metal_tiles = sixel_km_metal_optional_pipeline(library,
                                                           @"km_stage_tiles");
    sixel_km_metal_merge = sixel_km_metal_optional_pipeline(library,
                                                           @"km_stage_merge");
    [library release];
}

/* Compile on the first eligible soft request, independently of hard bins. */
static void
sixel_km_metal_prepare_soft(int sparse, int q31)
{
    NSMutableString *source;
    id<MTLLibrary> library;
    sixel_km_metal_sparse_pipelines_t *pipelines;
    int *checked;

    checked = &sixel_km_metal_soft_checked;
    if (sparse)
        checked = q31 ? &sixel_km_metal_soft_q31_checked :
                        &sixel_km_metal_soft_sparse_checked;
    if (*checked)
        return;
    *checked = 1;
    source = [NSMutableString stringWithString:
        @"#include <metal_stdlib>\nusing namespace metal;\n"];
    [source appendString:@(sixel_km_metal_soft_common)];
    if (sparse) {
        [source appendString:@(sixel_km_metal_sparse_common)];
        if (q31) {
            [source appendString:@(sixel_km_metal_soft_q31_math)];
            [source appendString:@(sixel_km_metal_soft_q31)];
            [source appendString:@(sixel_km_metal_q31_ordered_math)];
            [source appendString:@(sixel_km_metal_q31_ordered)];
            [source appendString:@(sixel_km_metal_q31_repeats)];
            [source appendString:@(sixel_km_metal_q31_repeat_math)];
            [source appendString:@(sixel_km_metal_q31_parity_math)];
            [source appendString:@(sixel_km_metal_q31_continued)];
        } else {
            [source appendString:@(sixel_km_metal_soft_sparse)];
        }
    } else {
        [source appendString:@(sixel_km_metal_soft_source)];
    }
    library = [sixel_km_metal_device newLibraryWithSource:source
                                                 options:nil error:NULL];
    if (library == nil)
        return;
    if (sparse) {
        pipelines = q31 ? &sixel_km_metal_q31_pipelines :
                          &sixel_km_metal_soft_pipelines;
        pipelines->tiles = sixel_km_metal_optional_pipeline(library,
            q31 ? @"km_stage_q31_tiles" : @"km_stage_soft_tiles");
        pipelines->merge = sixel_km_metal_optional_pipeline(library,
            @"km_stage_sparse_merge");
        pipelines->reduce = sixel_km_metal_optional_pipeline(library,
            q31 ? @"km_stage_q31_weights" : @"km_stage_soft_reduce");
        if (q31) {
            pipelines->finish = sixel_km_metal_optional_pipeline(library,
                @"km_stage_q31_ordered");
            pipelines->resume = sixel_km_metal_optional_pipeline(library,
                @"km_stage_q31_continue");
            pipelines->repeats = sixel_km_metal_optional_pipeline(library,
                @"km_stage_q31_repeats");
        }
    } else {
        sixel_km_metal_soft_bin = sixel_km_metal_optional_pipeline(library,
            @"km_stage_soft_bin");
        sixel_km_metal_soft_order = sixel_km_metal_optional_pipeline(library,
            @"km_stage_soft_order");
    }
    [library release];
}

static void
sixel_km_metal_prepare_icc(void)
{
    NSMutableString *source;
    id<MTLLibrary> library;
    NSError *error;
    sixel_km_metal_sparse_pipelines_t *pipelines;

    if (sixel_km_metal_icc_checked)
        return;
    sixel_km_metal_icc_checked = 1;
    source = [NSMutableString stringWithString:
        @"#include <metal_stdlib>\nusing namespace metal;\n"];
    [source appendString:@(sixel_km_metal_soft_common)];
    [source appendString:@(sixel_km_metal_sparse_common)];
    [source appendString:@(sixel_km_metal_soft_q31_math)];
    [source appendString:@(sixel_km_metal_q31_ordered_math)];
    [source appendString:@(sixel_km_metal_icc_math)];
    [source appendString:@(sixel_km_metal_icc_repeat)];
    [source appendString:@(sixel_km_metal_icc_kernels)];
    [source appendString:@(sixel_km_metal_icc_hash_sort)];
    [source appendString:@(sixel_km_metal_icc_hash_kernels)];
    [source appendString:@(sixel_km_metal_icc_hash_moments)];
    [source appendString:@(sixel_km_metal_q31_parity_math)];
    [source appendString:@(sixel_km_metal_icc_hot_bits)];
    [source appendString:@(sixel_km_metal_icc_hot_moments)];
    [source appendString:@(sixel_km_metal_icc_compact_order_source)];
    [source appendString:@(sixel_km_metal_icc_compact_finish_source)];
    error = nil;
    library = [sixel_km_metal_device newLibraryWithSource:source
                                                 options:nil error:&error];
    if (library == nil) {
        if (sixel_diagnostics_trace_topic_is_enabled("kmeans_backend"))
            fprintf(stderr, "Metal ICC soft bins: %s\n",
                    error != nil ? [[error localizedDescription] UTF8String]
                                 : "library compilation failed");
        return;
    }
    pipelines = &sixel_km_metal_icc_pipelines;
    pipelines->tiles = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_tiles");
    pipelines->merge = sixel_km_metal_optional_pipeline(library,
        @"km_stage_sparse_merge");
    pipelines->reduce = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_order");
    pipelines->finish = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_moments");
    sixel_km_metal_icc_hash_insert = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hash_insert");
    sixel_km_metal_icc_hash_order = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hash_order");
    sixel_km_metal_icc_hash_finish = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hash_moments");
    sixel_km_metal_icc_hot_clear = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hot_clear");
    sixel_km_metal_icc_hot_mark = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hot_mark");
    sixel_km_metal_icc_hot_order = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hot_order");
    sixel_km_metal_icc_hot_finish = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_hot_finish");
    sixel_km_metal_icc_compact_order = sixel_km_metal_optional_pipeline(library,
        @"km_stage_icc_compact_order");
    sixel_km_metal_icc_compact_finish = sixel_km_metal_optional_pipeline(
        library, @"km_stage_icc_compact_finish");
    [library release];
}

static int
sixel_km_metal_sparse_ready(sixel_km_metal_sparse_pipelines_t const *pipelines)
{
    return pipelines->tiles.maxTotalThreadsPerThreadgroup >= 128u &&
        pipelines->merge.maxTotalThreadsPerThreadgroup >= 128u &&
        pipelines->reduce.maxTotalThreadsPerThreadgroup >= 128u;
}

static id<MTLBuffer>
sixel_km_metal_record_sparse_bins(id<MTLComputeCommandEncoder> encoder,
    id<MTLBuffer> input, id<MTLBuffer> bins, id<MTLBuffer> order,
    id<MTLBuffer> keys, id<MTLBuffer> scratch, id<MTLBuffer> runs,
    uint32_t const params[4],
    sixel_km_metal_sparse_pipelines_t const *pipelines)
{
    id<MTLBuffer> tmp;
    NSUInteger groups;
    uint32_t n;

    groups = (params[0] + 127u) / 128u;
    [encoder setBuffer:order offset:0 atIndex:2];
    [encoder setBytes:params length:4u * sizeof(*params) atIndex:3];
    [encoder setBuffer:input offset:0 atIndex:0];
    [encoder setBuffer:keys offset:0 atIndex:1];
    [encoder setComputePipelineState:pipelines->tiles];
    [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
             threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];

    [encoder setComputePipelineState:pipelines->merge];
    for (n = 128u; n < params[0]; n *= 2u) {
        [encoder setBuffer:scratch offset:0 atIndex:0];
        [encoder setBuffer:keys offset:0 atIndex:1];
        [encoder setBytes:&n length:sizeof(n) atIndex:4];
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        tmp = keys;
        keys = scratch;
        scratch = tmp;
    }

    [encoder setBuffer:input offset:0 atIndex:0];
    [encoder setBuffer:keys offset:0 atIndex:1];
    [encoder setBuffer:bins offset:0 atIndex:4];
    [encoder setComputePipelineState:pipelines->reduce];
    [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
             threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
    if (runs != nil) {
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [encoder setBuffer:runs offset:0 atIndex:5];
        [encoder setBuffer:bins offset:0 atIndex:6];
        [encoder setComputePipelineState:pipelines->finish];
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
    }
    return keys;
}

/* Each subdivided interval contributes divisions - 1 thresholds. The
 * range allocator budgets at most 256 resulting addresses per axis. */
typedef struct sixel_km_stage_range_cell {
    uint32_t first, offset, splits;
} sixel_km_stage_range_cell_t;

typedef struct sixel_km_stage_range {
    sixel_km_stage_range_cell_t cells[3u * 256u];
    uint32_t thresholds[3u * 256u];
} sixel_km_stage_range_t;

static int
sixel_km_prepare_stage_range(sixel_km_stage_range_t *result,
    sixel_palette_bin_range_t const *range)
{
    sixel_km_stage_range_cell_t *entry;
    sixel_palette_bin_range_cell_t const *cell;
    unsigned int axis, bin, split, used;
    uint32_t lo, hi, mid;
    float value;

    used = 0;
    for (axis = 0; axis < 3u; ++axis) {
        if (range->scale[axis] != 255.0 || range->offset[axis] != 0.0)
            return 0;
        for (bin = 0; bin < range->levels; ++bin) {
            cell = &range->cells[axis][bin];
            entry = &result->cells[axis * 256u + bin];
            entry->offset = used;
            entry->first = bin;
            entry->splits = 0;
            if (!range->active[axis] || cell->divisions == 0u)
                continue;
            entry->first = cell->first;
            entry->splits = cell->divisions - 1u;
            if (used + entry->splits > 3u * 256u)
                return 0;

            /* For finite nonnegative binary32 the bit order is numeric.
             * Use the reference FP64 evaluator to find the first float
             * in each subdivision, including exact-boundary rounding.
             * One past 1.0 represents an unreachable subdivision. */
            for (split = 1; split < cell->divisions; ++split) {
                lo = 0;
                hi = 0x3f800001u;
                while (lo < hi) {
                    mid = lo + (hi - lo) / 2u;
                    memcpy(&value, &mid, sizeof(value));
                    if (sixel_palette_bin_range_index(range, axis, bin,
                            value) >= cell->first + split)
                        hi = mid;
                    else
                        lo = mid + 1u;
                }
                result->thresholds[used++] = lo;
            }
        }
    }
    return 1;
}

SIXELSTATUS
sixel_kmeans_metal_hard_bins(sixel_palette_bin_histogram_t *histogram,
    double const *samples, size_t count,
    sixel_palette_bin_range_t const *range)
{
    id<MTLBuffer> input, bins, order, keys, scratch, safe, mapping;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> encoder;
    unsigned int slots, key, threads, c;
    NSUInteger key_bytes;
    uint32_t params[4];
    uint32_t const *ordered, *cell, *moments;
    float *mapped;
    double sum[3], started;
    size_t i;
    int trace, sparse;
    SIXELSTATUS status;

    if (count < 16384u || count > (1u << 20) ||
            histogram->bits_per_axis > 8u || histogram->size)
        return SIXEL_FALSE;
    if (range != NULL &&
            (range->levels != histogram->bin_count ||
             range->statistics == NULL || range->statistics->byte_coordinates ||
             range->statistics->point_count != count ||
             range->statistics->safe_coordinates == NULL ||
             range->raw_coordinates ||
             range->grid_map != SIXEL_PALETTE_BINNING_GRID_UNIFORM))
        return SIXEL_FALSE;
    slots = 1u << (3u * histogram->bits_per_axis);
    sparse = histogram->bits_per_axis > 5u;
    /* The tile sorter owns one pair of 32-bit words per padded sample. */
    key_bytes = ((count + 127u) & ~(size_t)127u) * 8u;
    /* No rehash means inserting only first occurrences reproduces the
     * table order consumed by staged initialization and Lloyd ties. */
    if (((count < slots ? count : slots) + 1u) * 10u >
            (size_t)histogram->capacity * 7u)
        return SIXEL_FALSE;

    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    started = trace ? sixel_timer_now() : 0.0;
    @autoreleasepool {
        pthread_mutex_lock(&sixel_km_metal_lock);
        status = sixel_km_metal_prepare();
        if (status == SIXEL_OK)
            sixel_km_metal_prepare_staged();
        pthread_mutex_unlock(&sixel_km_metal_lock);
        if (status != SIXEL_OK)
            return SIXEL_FALSE;
        if (sparse) {
            if (!sixel_km_metal_sparse_ready(&sixel_km_metal_sparse))
                return SIXEL_FALSE;
        } else if (sixel_km_metal_bin == nil ||
                   sixel_km_metal_bin_order == nil) {
            return SIXEL_FALSE;
        }
        status = SIXEL_FALSE;
        input = [sixel_km_metal_device newBufferWithLength:count * 12u
            options:MTLResourceStorageModeShared];
        bins = [sixel_km_metal_device newBufferWithLength:
            (sparse ? count : (size_t)slots) * 32u
            options:MTLResourceStorageModeShared];
        order = [sixel_km_metal_device newBufferWithLength:(count + 1u) * 4u
            options:MTLResourceStorageModeShared];
        keys = sparse ? [sixel_km_metal_device newBufferWithLength:key_bytes
            options:MTLResourceStorageModePrivate] : nil;
        scratch = sparse ? [sixel_km_metal_device newBufferWithLength:key_bytes
            options:MTLResourceStorageModePrivate] : nil;
        safe = nil;
        mapping = nil;
        if (range != NULL) {
            safe = [sixel_km_metal_device newBufferWithBytes:
                range->statistics->safe_coordinates length:count * 12u
                options:MTLResourceStorageModeShared];
            mapping = [sixel_km_metal_device newBufferWithLength:
                sizeof(sixel_km_stage_range_t)
                options:MTLResourceStorageModeShared];
            if (safe == nil || mapping == nil ||
                    !sixel_km_prepare_stage_range([mapping contents], range))
                goto cleanup;
        }
        if (input == nil || bins == nil || order == nil ||
                (sparse && (keys == nil || scratch == nil)))
            goto cleanup;
        mapped = [input contents];
        for (i = 0; i < count * 3u; ++i) {
            mapped[i] = (float)samples[i];
            if ((double)mapped[i] != samples[i])
                goto cleanup;
        }
        command = [sixel_km_metal_queue commandBuffer];
        blit = [command blitCommandEncoder];
        if (blit == nil)
            goto cleanup;
        if (!sparse)
            [blit fillBuffer:bins range:NSMakeRange(0, [bins length]) value:0];
        [blit fillBuffer:order range:NSMakeRange(0, [order length]) value:0];
        [blit endEncoding];
        encoder = [command computeCommandEncoder];
        if (encoder == nil)
            goto cleanup;
        params[0] = (uint32_t)count;
        params[1] = histogram->bits_per_axis;
        params[2] = range != NULL;
        params[3] = 0u;
        /* Metal validates buffer bindings even for a disabled branch. */
        [encoder setBuffer:(safe != nil ? safe : input) offset:0 atIndex:5];
        [encoder setBuffer:(mapping != nil ? mapping : input) offset:0
                   atIndex:6];
        if (sparse) {
            sixel_km_metal_record_sparse_bins(encoder, input, bins, order,
                                             keys, scratch, nil, params,
                                             &sixel_km_metal_sparse);
        } else {
            [encoder setBuffer:input offset:0 atIndex:0];
            [encoder setBuffer:bins offset:0 atIndex:1];
            [encoder setBuffer:order offset:0 atIndex:2];
            [encoder setBytes:params length:sizeof(params) atIndex:3];
            [encoder setComputePipelineState:sixel_km_metal_bin];
            threads = (unsigned int)sixel_km_metal_bin.threadExecutionWidth;
            [encoder dispatchThreadgroups:MTLSizeMake(
                (count + threads - 1u) / threads, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
            [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
            [encoder setComputePipelineState:sixel_km_metal_bin_order];
            threads =
                (unsigned int)sixel_km_metal_bin_order.threadExecutionWidth;
            [encoder dispatchThreadgroups:MTLSizeMake(
                (slots + threads - 1u) / threads, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
        }
        [encoder endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto cleanup;
        ordered = [order contents];
        if (ordered[0])
            goto cleanup;
        moments = [bins contents];
        for (i = 1; i <= count; ++i) {
            if (!ordered[i])
                continue;
            key = ordered[i] - 1u;
            cell = moments + 8u * key;
            if (sparse)
                key = cell[7];
            for (c = 0; c < 3u; ++c)
                sum[c] = (double)(((uint64_t)cell[2u * c + 1u] << 32u) |
                                  cell[2u * c]) * 0x1p-32;
            sixel_palette_bin_histogram_insert_moments(histogram, key,
                                                       cell[6], sum);
        }
        status = SIXEL_OK;
    cleanup:
        [mapping release];
        [safe release];
        [scratch release];
        [keys release];
        [order release];
        [bins release];
        [input release];
    }
    if (trace && status == SIXEL_OK)
        fprintf(stderr, "LSXKMBINMETAL1|samples=%" SIXEL_PRI_SIZE
            "|bins=%u|wall_ms=%.6f|bits=%u|layout=%s|adaptive=%u|\n",
            SIXEL_PRINTF_SIZE(count), histogram->size,
            (sixel_timer_now() - started) * 1000.0, histogram->bits_per_axis,
            sparse ? "sparse" : "dense", (unsigned int)(range != NULL));
    return status;
}

/* Long runs use a second command only when the first dispatch found one.
 * The host reads the queue count and longest length, so it can record every
 * slice at once. The host publishes the accumulators after completion. */
typedef struct sixel_km_q31_run {
    uint32_t first, end, placement, padding;
    uint64_t sums[4];
} sixel_km_q31_run_t;
static int
sixel_km_metal_resume_q31(id<MTLBuffer> input, id<MTLBuffer> bins,
    id<MTLBuffer> order, id<MTLBuffer> runs, id<MTLBuffer> seeds,
    uint32_t const params[4], uint32_t run_count, uint32_t longest)
{
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    id<MTLComputePipelineState> pipeline;
    NSUInteger width;
    uint32_t pass[2];

    command = [sixel_km_metal_queue commandBuffer];
    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return 0;
    pipeline = sixel_km_metal_q31_pipelines.resume;
    width = pipeline.threadExecutionWidth;
    [encoder setBuffer:input offset:0 atIndex:0];
    [encoder setBuffer:order offset:0 atIndex:2];
    [encoder setBytes:params length:4u * sizeof(*params) atIndex:3];
    [encoder setBuffer:bins offset:0 atIndex:4];
    [encoder setBuffer:runs offset:0 atIndex:5];
    [encoder setBuffer:(seeds != nil ? seeds : bins) offset:0 atIndex:7];
    [encoder setComputePipelineState:sixel_km_metal_q31_pipelines.repeats];
    [encoder dispatchThreadgroups:MTLSizeMake(run_count, 1, 1)
             threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
    [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    [encoder setComputePipelineState:pipeline];
    for (pass[0] = 0u; pass[0] < longest; pass[0] = pass[1]) {
        pass[1] = pass[0] + 4096u;
        [encoder setBytes:pass length:sizeof(pass) atIndex:6];
        [encoder dispatchThreadgroups:MTLSizeMake(run_count * 4u, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(width, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
    }
    [encoder endEncoding];
    [command commit];
    [command waitUntilCompleted];
    sixel_gpu_statistics_record_metal(command);
    return [command status] == MTLCommandBufferStatusCompleted;
}

/* Insert completed Metal moments or replay the original records for
 * uncertified runs. The order table lists first occurrences. */
static unsigned int
sixel_km_metal_publish_q31(sixel_palette_bin_histogram_t *histogram,
    double const *samples, uint32_t const *order, uint64_t const *records,
    sixel_km_q31_run_t const *runs, size_t contributions,
    unsigned int *reduced, unsigned int *long_bins)
{
    uint64_t const *entry;
    size_t i;
    unsigned int key, completed;
    double weight, sum[3];

    completed = 0u;
    *reduced = *long_bins = 0u;
    for (i = 1u; i <= contributions; ++i) {
        if (!order[2u * i])
            continue;
        key = order[2u * i + 1u];
        entry = key & 0x10000000u ? runs[order[2u * i] - 1u].sums :
            records + 4u * (order[2u * i] - 1u);
        if (key & 0x80000000u) {
            memcpy(&weight, entry, sizeof(weight));
            memcpy(sum, entry + 1u, sizeof(sum));
            sixel_palette_bin_histogram_insert_moments(histogram,
                key & 0xffffffu, weight, sum);
            ++completed;
            *reduced += (key >> 30u) & 1u;
            *long_bins += (key >> 29u) & 1u;
        } else {
            do {
                memcpy(&weight, entry, sizeof(weight));
                sixel_palette_bin_histogram_add_bounded(histogram, key,
                    weight, samples + 3u * entry[1]);
                if (entry[2])
                    break;
                entry += 4u;
            } while (1);
        }
    }
    return completed;
}

/* Reserve entries in original sample/corner order. Existing values are
 * seeds, not partial sums to add after the batch. Replace the key in the
 * order table with its stable CPU table slot for final publication. */
static int
sixel_km_metal_seed_q31(sixel_palette_bin_histogram_t *histogram,
    uint32_t *order, uint64_t *seeds, uint32_t contributions)
{
    sixel_palette_bin_entry_t *entry;
    uint64_t *seed;
    size_t limit;
    uint32_t i, key;

    limit = (size_t)histogram->capacity * 7u / 10u;
    for (i = 1u; i <= contributions; ++i) {
        if (!order[2u * i])
            continue;
        key = order[2u * i + 1u];
        entry = sixel_palette_bin_histogram_entry(histogram, key);
        seed = seeds + 4u * (order[2u * i] - 1u);
        memcpy(seed, &entry->weight, sizeof(entry->weight));
        memcpy(seed + 1u, entry->sum, sizeof(entry->sum));
        if (entry->weight == 0.0) {
            if ((size_t)histogram->size + 2u > limit)
                return 0;
            entry->key = key;
            /* A nonzero weight keeps this slot reserved until GPU output. */
            entry->weight = 1.0;
            ++histogram->size;
        }
        order[2u * i + 1u] = (uint32_t)(entry - histogram->entries);
    }
    return 1;
}

static int
sixel_km_metal_store_q31_batch(sixel_palette_bin_histogram_t *histogram,
    uint32_t const *order, uint64_t const *seeds,
    sixel_km_q31_run_t const *runs, uint32_t contributions)
{
    sixel_palette_bin_entry_t *entry;
    uint64_t const *moments;
    uint32_t i, slot;

    for (i = 1u; i <= contributions; ++i) {
        if (!order[2u * i])
            continue;
        slot = order[2u * i + 1u];
        if (!(slot & 0x80000000u))
            return 0;
        moments = slot & 0x10000000u ? runs[order[2u * i] - 1u].sums :
            seeds + 4u * (order[2u * i] - 1u);
        entry = histogram->entries + (slot & 0xffffffu);
        memcpy(&entry->weight, moments, sizeof(entry->weight));
        memcpy(entry->sum, moments + 1u, sizeof(entry->sum));
    }
    return 1;
}

typedef struct sixel_km_icc_taps {
    uint32_t color[3], padding, keys[8];
    double weights[8];
} sixel_km_icc_taps_t;

typedef struct sixel_km_icc_source {
    uint32_t tap, repeat;
} sixel_km_icc_source_t;

typedef struct sixel_km_icc_entry {
    uint32_t raw[3], index;
} sixel_km_icc_entry_t;

/* Raw triplets are immutable during the window. Hash collisions only affect
 * lookup time. Bitwise equality preserves the CPU's signed-zero input. */
static sixel_km_icc_entry_t *
sixel_km_icc_find(sixel_km_icc_entry_t *dictionary, unsigned int mask,
    float const *raw)
{
    uint32_t bits[3], key;
    unsigned int slot;

    memcpy(bits, raw, sizeof(bits));
    key = (uint32_t)((uint64_t)bits[0] * 0x9e3779b1u) ^
          (uint32_t)((uint64_t)bits[1] * 0x85ebca77u) ^
          (uint32_t)((uint64_t)bits[2] * 0xc2b2ae3du);
    key = (uint32_t)((uint64_t)(key ^ (key >> 16u)) * 0x7feb352du);
    slot = (key ^ (key >> 15u)) & mask;
    while (dictionary[slot].index != 0u &&
            memcmp(dictionary[slot].raw, bits, sizeof(bits)) != 0) {
        slot = (slot + 1u) & mask;
    }
    return dictionary + slot;
}

static int
sixel_km_prepare_icc_taps(sixel_km_icc_taps_t *tap, float const color[3],
    unsigned int bits, sixel_filter_binning_config_t const *config)
{
    double mapped[3];
    unsigned int i;

    memcpy(tap->color, color, sizeof(tap->color));
    tap->padding = 0u;
    for (i = 0u; i < 3u; ++i) {
        if (!isfinite(color[i]) ||
                (color[i] != 0.0f && fabsf(color[i]) < 0x1p-126f))
            return 0;
        mapped[i] = sixel_palette_bin_map_sample_to_unit(color[i], 1, i,
            config->scale, config->offset, config->binning->grid_map);
    }
    sixel_palette_bin_soft_contributions(bits, mapped, 1.0, tap->keys,
                                         tap->weights);
    /* With normal binary32 and weights down to 2^-256, even exact
     * cancellation of two products cannot reach the FP64 subnormal range. */
    for (i = 0u; i < 8u; ++i) {
        if (tap->weights[i] == 0.0) {
            /* The sort tests the representation, including a zero sign. */
            tap->weights[i] = 0.0;
        } else if (!(tap->weights[i] >= 0x1p-256 &&
                     tap->weights[i] <= 1.0)) {
            return 0;
        }
    }
    return 1;
}

enum { SIXEL_KM_ICC_TAP_JOBS = 8, SIXEL_KM_ICC_TAPS_PER_JOB = 4096 };

typedef struct sixel_km_icc_tap_job {
    sixel_km_icc_taps_t *taps;
    sixel_filter_binning_config_t const *config;
    fenv_t environment;
    unsigned int bits, count, jobs;
    int success[SIXEL_KM_ICC_TAP_JOBS];
} sixel_km_icc_tap_job_t;

/* Each slot already has its raster-order identity. The workers only
 * convert independent triplets and write their corresponding taps. */
static void
sixel_km_prepare_icc_tap_job(void *context, size_t job_index)
{
    sixel_km_icc_tap_job_t *job;
    sixel_palette_icc_sample_cache_t cache;
    fenv_t saved;
    unsigned int i, end;
    float raw[3], converted[3];

    job = context;
    job->success[job_index] = 0;
    if (fegetenv(&saved) || fesetenv(&job->environment))
        return;
    i = job->count * job_index / job->jobs;
    end = job->count * (job_index + 1u) / job->jobs;
    cache.valid = 0;
    for (; i < end; ++i) {
        memcpy(raw, job->taps[i].color, sizeof(raw));
        if (SIXEL_FAILED(sixel_palette_read_icc_sample(converted, raw,
                job->config->icc_samples, &cache)) ||
                !sixel_km_prepare_icc_taps(job->taps + i, converted,
                                           job->bits, job->config))
            break;
    }
    fesetenv(&saved);
    job->success[job_index] = i == end;
}

static int
sixel_km_prepare_icc_window(sixel_km_icc_tap_job_t *job, unsigned int count,
    unsigned int workers)
{
    unsigned int i;

    job->count = count;
    job->jobs = (count + SIXEL_KM_ICC_TAPS_PER_JOB - 1u) /
                SIXEL_KM_ICC_TAPS_PER_JOB;
    if (job->jobs > workers)
        job->jobs = workers;
    if (job->jobs > 1u) {
        dispatch_apply_f(job->jobs,
            dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), job,
            sixel_km_prepare_icc_tap_job);
    } else {
        sixel_km_prepare_icc_tap_job(job, 0u);
    }
    for (i = 0u; i < job->jobs; ++i) {
        if (!job->success[i])
            return 0;
    }
    return 1;
}

/* Leave the ordinary scan in place when starts are spread across the
 * table. Each sample checks eight adjacent ordinals. */
static int
sixel_km_icc_sparse_ordinals(uint32_t const *order, uint32_t limit)
{
    uint32_t stride, sample, occupied;
    uint32_t const *block;

    if (limit < 256u)
        return 0;
    stride = limit / 32u;
    occupied = 0u;
    for (sample = 0u; sample < 32u; ++sample) {
        block = order + 2u * (1u + sample * stride);
        if (block[0] | block[2] | block[4] | block[6] |
                block[8] | block[10] | block[12] | block[14]) {
            if (++occupied > 8u)
                return 0;
        }
    }
    return 1;
}

/* Skip only empty spans. Return the next start or the end sentinel. */
static inline uint32_t
sixel_km_icc_next_ordinal(uint32_t const *order, uint32_t i, uint32_t limit)
{
    uint32_t const *block;

    while (i <= limit && limit - i >= 7u) {
        block = order + 2u * i;
        if (block[0] | block[2] | block[4] | block[6] | block[8] |
                block[10] | block[12] | block[14])
            break;
        i += 8u;
    }
    while (i <= limit && !order[2u * i])
        ++i;
    return i;
}

static int
sixel_km_metal_seed_icc(sixel_palette_bin_histogram_t *histogram,
    uint32_t const *order, uint64_t *seeds, uint32_t *slots,
    uint32_t contributions, int sparse, sixel_allocator_t *allocator)
{
    sixel_palette_bin_entry_t *entry;
    uint64_t *seed;
    unsigned int capacity;
    uint32_t i, index;
    int inserted;

    capacity = histogram->capacity;
    for (i = 1u; i <= contributions; ++i) {
        if (!order[2u * i]) {
            if (sparse)
                i = sixel_km_icc_next_ordinal(order, i + 1u,
                                             contributions) - 1u;
            continue;
        }
        index = (order[2u * i] & 0x7fffffffu) - 1u;
        entry = sixel_palette_bin_histogram_claim(histogram,
                    order[2u * i + 1u], allocator, &inserted);
        if (entry == NULL)
            return 0;
        slots[index] = (uint32_t)(entry - histogram->entries);
        seed = seeds + 4u * index;
        if (inserted) {
            memset(seed, 0, 4u * sizeof(*seed));
        } else {
            memcpy(seed, &entry->weight, sizeof(entry->weight));
            memcpy(seed + 1u, entry->sum, sizeof(entry->sum));
        }
    }
    /* Most windows do not grow the table. Refresh physical destinations
     * only when a reservation actually rehashed it. */
    if (capacity != histogram->capacity) {
        for (i = 1u; i <= contributions; ++i) {
            if (!order[2u * i]) {
                if (sparse)
                    i = sixel_km_icc_next_ordinal(order, i + 1u,
                                                 contributions) - 1u;
                continue;
            }
            entry = sixel_palette_bin_histogram_entry(histogram,
                                                     order[2u * i + 1u]);
            index = (order[2u * i] & 0x7fffffffu) - 1u;
            slots[index] =
                (uint32_t)(entry - histogram->entries);
        }
    }
    return 1;
}

static int
sixel_km_metal_store_icc(sixel_palette_bin_histogram_t *histogram,
    uint32_t const *order, uint64_t const *seeds, uint32_t const *slots,
    uint32_t contributions, int sparse)
{
    sixel_palette_bin_entry_t *entry;
    uint64_t const *moments;
    uint32_t i, index;

    for (i = 1u; i <= contributions; ++i) {
        if (!order[2u * i]) {
            if (sparse)
                i = sixel_km_icc_next_ordinal(order, i + 1u,
                                             contributions) - 1u;
            continue;
        }
        if (!(order[2u * i + 1u] & 0x80000000u))
            return 0;
        index = (order[2u * i] & 0x7fffffffu) - 1u;
        entry = histogram->entries + slots[index];
        moments = seeds + 4u * index;
        memcpy(&entry->weight, moments, sizeof(entry->weight));
        memcpy(entry->sum, moments + 1u, sizeof(entry->sum));
    }
    return 1;
}

enum {
    SIXEL_KM_ICC_HOT_PAGE = 64, SIXEL_KM_ICC_HOT_TAPS = 32,
    SIXEL_KM_ICC_HOT_MIN = 1025, SIXEL_KM_ICC_HOT_JOBS = 256,
    SIXEL_KM_ICC_HOT_SHORT_SLOTS = 131072,
    SIXEL_KM_ICC_HOT_SHORT_MIN = 705,
    SIXEL_KM_ICC_HOT_SHORT_JOBS = 2 * SIXEL_KM_ICC_HOT_PAGE,
    SIXEL_KM_ICC_COMPACT_MIN = 513,
    /* The largest record bitmaps use 512 KiB. The following region
     * holds one ordinal per contribution slot and the per-bin ranges. */
    SIXEL_KM_ICC_COMPACT_OFFSET =
        SIXEL_KM_ICC_HOT_SHORT_SLOTS / 8 / 8 * SIXEL_KM_ICC_HOT_JOBS
};

typedef struct sixel_km_icc_hot {
    uint32_t count, keys[SIXEL_KM_ICC_HOT_JOBS];
    uint32_t first[SIXEL_KM_ICC_HOT_JOBS];
} sixel_km_icc_hot_t;

/* A small tap dictionary can give every occupied bin a bit plane.
 * Leave its keys intact until the plan fits a single bitmap page. */
static int
sixel_km_icc_hot_plan(sixel_km_icc_hot_t *hot, sixel_km_icc_taps_t *taps,
    unsigned int distinct)
{
    uint8_t slots[SIXEL_KM_ICC_HOT_TAPS][8];
    unsigned int i, c, k, count;

    count = 0u;
    for (i = 0u; i < distinct; ++i) {
        for (c = 0u; c < 8u; ++c) {
            if (!taps[i].weights[c])
                continue;
            for (k = 0u; k < count && hot->keys[k] != taps[i].keys[c]; ++k)
                ;
            if (k == count) {
                if (count == SIXEL_KM_ICC_HOT_PAGE)
                    return 0;
                hot->keys[count++] = taps[i].keys[c];
            }
            slots[i][c] = (uint8_t)k;
        }
    }
    for (i = 0u; i < distinct; ++i) {
        for (c = 0u; c < 8u; ++c) {
            if (taps[i].weights[c])
                taps[i].keys[c] = slots[i][c];
        }
    }
    hot->count = count;
    return 1;
}

typedef struct sixel_km_icc_batch_stats {
    size_t local_sorts, hot_bins, hot_pages, compact_bins;
    double order_gpu, moments_gpu;
    int trace;
} sixel_km_icc_batch_stats_t;

static int
sixel_km_metal_icc_batch(sixel_palette_bin_histogram_t *histogram,
    id<MTLBuffer> input, id<MTLBuffer> raster, id<MTLBuffer> keys,
    id<MTLBuffer> scratch, id<MTLBuffer> order, id<MTLBuffer> seeds,
    id<MTLBuffer> hot, id<MTLBuffer> masks, uint32_t const params[4],
    int hash, uint32_t *slots, sixel_km_icc_batch_stats_t *stats,
    sixel_allocator_t *allocator)
{
    sixel_km_metal_sparse_pipelines_t const *pipelines;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> encoder;
    id<MTLBuffer> sorted;
    uint32_t *ordered;
    uint32_t hot_count, hot_min, page, jobs, words, clear_words;
    NSUInteger groups;
    int direct, compact, sparse;

    pipelines = &sixel_km_metal_icc_pipelines;
    ordered = [order contents];
    groups = (params[0] + 127u) / 128u;
    direct = params[2] == 2u;
    compact = params[2] == 3u;
    hot_count = page = 0u;
    /* Shorter windows can amortize bitmap preparation over shorter lists.
     * Bound the number of such lists to two pages. More pages can cost
     * more than the local merge even when the ordering command is faster. */
    hot_min = SIXEL_KM_ICC_HOT_MIN;
    if (params[0] <= SIXEL_KM_ICC_HOT_SHORT_SLOTS) {
        hot_min = params[0] / (SIXEL_KM_ICC_HOT_SHORT_JOBS + 1u) + 1u;
        if (hot_min < SIXEL_KM_ICC_HOT_SHORT_MIN)
            hot_min = SIXEL_KM_ICC_HOT_SHORT_MIN;
    }
    if (compact)
        hot_min = SIXEL_KM_ICC_COMPACT_MIN;
    words = (params[0] + 31u) / 32u;
    command = [sixel_km_metal_queue commandBuffer];
    blit = [command blitCommandEncoder];
    if (blit == nil)
        return 0;
    [blit fillBuffer:order range:NSMakeRange(0, (params[0] + 1u) * 8u)
                          value:0];
    if (hash)
        [blit fillBuffer:scratch range:NSMakeRange(0, (params[1] + 1u) * 8u)
                                value:0];
    if (compact) {
        clear_words = ((params[0] / 8u + 31u) / 32u) * (params[0] / hot_min);
        [blit fillBuffer:masks range:NSMakeRange(0, clear_words * 4u) value:0];
        [blit fillBuffer:masks range:NSMakeRange(SIXEL_KM_ICC_COMPACT_OFFSET,
                                                sizeof(uint32_t)) value:0];
    } else if (params[2]) {
        [blit fillBuffer:masks range:NSMakeRange(0,
            words * SIXEL_KM_ICC_HOT_PAGE * 4u) value:0];
    }
    [blit endEncoding];
    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return 0;
    [encoder setBuffer:raster offset:0 atIndex:5];
    [encoder setBuffer:hot != nil ? hot : order offset:0 atIndex:8];
    if (hash) {
        [encoder setBuffer:input offset:0 atIndex:0];
        [encoder setBuffer:keys offset:0 atIndex:1];
        [encoder setBuffer:order offset:0 atIndex:2];
        [encoder setBytes:params length:4u * sizeof(*params) atIndex:3];
        [encoder setBuffer:scratch offset:0 atIndex:7];
        [encoder setComputePipelineState:sixel_km_metal_icc_hash_insert];
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [encoder setBytes:&hot_min length:sizeof(hot_min) atIndex:10];
        [encoder setComputePipelineState:sixel_km_metal_icc_hash_order];
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        sorted = keys;
    } else if (direct) {
        sorted = nil;
    } else {
        sorted = sixel_km_metal_record_sparse_bins(encoder, input, seeds,
            order, keys, scratch, nil, params, pipelines);
    }
    if (params[2]) {
        if (hash) {
            /* Bitmap marking reads the bindings left by hash ordering. */
            [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        } else {
            [encoder setBuffer:input offset:0 atIndex:0];
            [encoder setBuffer:keys offset:0 atIndex:1];
            [encoder setBuffer:order offset:0 atIndex:2];
            [encoder setBuffer:scratch offset:0 atIndex:7];
            [encoder setBytes:params length:4u * sizeof(*params) atIndex:3];
        }
        [encoder setBuffer:masks offset:0 atIndex:9];
        [encoder setBytes:&page length:sizeof(page) atIndex:10];
        [encoder setComputePipelineState:sixel_km_metal_icc_hot_mark];
        [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        jobs = direct ? ((sixel_km_icc_hot_t *)[hot contents])->count :
                        params[0] / hot_min;
        if (compact) {
            [encoder setBuffer:masks offset:SIXEL_KM_ICC_COMPACT_OFFSET
                      atIndex:11];
            [encoder setComputePipelineState:sixel_km_metal_icc_compact_order];
            [encoder dispatchThreadgroups:MTLSizeMake(jobs, 1, 1)
                     threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        } else if (jobs) {
            [encoder setComputePipelineState:sixel_km_metal_icc_hot_order];
            [encoder dispatchThreadgroups:MTLSizeMake(jobs, 1, 1)
                     threadsPerThreadgroup:MTLSizeMake(
                         sixel_km_metal_icc_hot_order.threadExecutionWidth,
                         1, 1)];
        }
    }
    [encoder endEncoding];
    [command commit];
    [command waitUntilCompleted];
    sixel_gpu_statistics_record_metal(command);
    if ([command status] != MTLCommandBufferStatusCompleted)
        return 0;
    if (stats->trace)
        stats->order_gpu += command.GPUEndTime - command.GPUStartTime;
    if (hash) {
        /* Slot zero holds hash status and the number of local merges. */
        if (ordered[0])
            return -1;
        stats->local_sorts += ordered[1];
    }
    if (params[2]) {
        hot_count = ((sixel_km_icc_hot_t *)[hot contents])->count;
        if (hot_count > SIXEL_KM_ICC_HOT_JOBS)
            return 0;
        stats->hot_bins += hot_count;
    }
    sparse = sixel_km_icc_sparse_ordinals(ordered, params[0]);
    if (ordered[0] > [seeds length] / 32u ||
            !sixel_km_metal_seed_icc(histogram, ordered, [seeds contents],
                                    slots, params[0], sparse, allocator))
        return 0;

    command = [sixel_km_metal_queue commandBuffer];
    encoder = [command computeCommandEncoder];
    if (encoder == nil)
        return 0;

    [encoder setBuffer:input offset:0 atIndex:0];
    [encoder setBuffer:sorted offset:0 atIndex:1];
    [encoder setBuffer:order offset:0 atIndex:2];
    [encoder setBytes:params length:4u * sizeof(*params) atIndex:3];
    [encoder setBuffer:raster offset:0 atIndex:5];
    [encoder setBuffer:seeds offset:0 atIndex:6];
    if (!direct) {
        [encoder setComputePipelineState:hash ? sixel_km_metal_icc_hash_finish
                                             : pipelines->finish];
        [encoder dispatchThreadgroups:
                     MTLSizeMake((params[0] * 4u + 127u) / 128u, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
    }
    if (compact && hot_count) {
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [encoder setBuffer:masks offset:SIXEL_KM_ICC_COMPACT_OFFSET atIndex:11];
        [encoder setComputePipelineState:sixel_km_metal_icc_compact_finish];
        [encoder dispatchThreadgroups:MTLSizeMake(hot_count * 4u, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(
                     sixel_km_metal_icc_compact_finish.threadExecutionWidth,
                     1, 1)];
        stats->compact_bins += hot_count;
    } else if (hot_count) {
        /* All jobs have seeded slots before reusing the planes. Pages
         * contain disjoint bins and cannot change each other's seeds. */
        [encoder setBuffer:hot offset:0 atIndex:8];
        [encoder setBuffer:masks offset:0 atIndex:9];
        if (hot_count > SIXEL_KM_ICC_HOT_PAGE)
            [encoder setBuffer:scratch offset:0 atIndex:7];
        for (page = 0u; page < hot_count; page += SIXEL_KM_ICC_HOT_PAGE) {
            jobs = hot_count - page;
            if (jobs > SIXEL_KM_ICC_HOT_PAGE)
                jobs = SIXEL_KM_ICC_HOT_PAGE;
            if (page) {
                [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
                clear_words = jobs * words;
                [encoder setBytes:&clear_words length:sizeof(clear_words)
                          atIndex:10];
                [encoder setComputePipelineState:sixel_km_metal_icc_hot_clear];
                [encoder dispatchThreadgroups:
                             MTLSizeMake((clear_words + 127u) / 128u, 1, 1)
                         threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
                [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
                [encoder setBytes:&page length:sizeof(page) atIndex:10];
                [encoder setComputePipelineState:sixel_km_metal_icc_hot_mark];
                [encoder dispatchThreadgroups:MTLSizeMake(groups, 1, 1)
                         threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
            }
            if (page || !direct)
                [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
            /* Later pages already bound their index for bitmap marking. */
            if (!page)
                [encoder setBytes:&page length:sizeof(page) atIndex:10];
            [encoder setComputePipelineState:sixel_km_metal_icc_hot_finish];
            [encoder dispatchThreadgroups:MTLSizeMake(jobs * 4u, 1, 1)
                     threadsPerThreadgroup:MTLSizeMake(
                         sixel_km_metal_icc_hot_finish.threadExecutionWidth,
                         1, 1)];
            ++stats->hot_pages;
        }
    }
    [encoder endEncoding];
    [command commit];
    [command waitUntilCompleted];
    sixel_gpu_statistics_record_metal(command);
    if ([command status] != MTLCommandBufferStatusCompleted)
        return 0;
    if (stats->trace)
        stats->moments_gpu += command.GPUEndTime - command.GPUStartTime;
    return sixel_km_metal_store_icc(histogram, ordered, [seeds contents],
                                 slots, params[0], sparse);
}

SIXELSTATUS
sixel_kmeans_metal_icc_soft_bins(sixel_palette_bin_histogram_t *histogram,
    float const *samples, unsigned char const *mask, size_t extent,
    sixel_filter_binning_config_t const *config, sixel_allocator_t *allocator)
{
    enum {
        TAPS = 32768, DICTIONARY = 2 * TAPS, RECORDS = 32768,
        CONTRIBUTIONS = 8 * RECORDS, PIXELS = 1u << 20
    };
    id<MTLBuffer> input, raster, keys, scratch, order, seeds, hot, masks;
    sixel_km_metal_sparse_pipelines_t const *pipelines;
    sixel_km_icc_taps_t *taps;
    sixel_km_icc_source_t *source;
    sixel_km_icc_entry_t *dictionary, *entry;
    sixel_km_icc_tap_job_t tap_job;
    sixel_km_icc_batch_stats_t stats;
    float const *raw, *previous;
    uint32_t params[4], *locations;
    unsigned int batches, hash_batches, used, distinct, slots;
    size_t pixel, first, visible, records, prepared;
    size_t window_visible;
    double started, phase, packing, dispatch;
    int trace, fma_mask, hash_ready, hash, completed, workers, hot_ready;
    int compact_ready;
    SIXELSTATUS status;

    if (histogram->size || histogram->bits_per_axis < 7u ||
            histogram->bits_per_axis > 8u || config->icc_samples == NULL ||
            extent > (1u << 25) || config->visible_sample_count < 16384u ||
            mask == NULL || sizeof(double) != 8u || sizeof(float) != 4u ||
            sizeof(sixel_km_icc_taps_t) != 112u ||
            sizeof(sixel_km_icc_source_t) != 8u ||
            fegetround() != FE_TONEAREST)
        return SIXEL_FALSE;
    fma_mask = sixel_palette_bin_histogram_fma_mask();
    if (fma_mask < 0)
        return SIXEL_FALSE;

    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    started = trace ? sixel_timer_now() : 0.0;
    @autoreleasepool {
        pthread_mutex_lock(&sixel_km_metal_lock);
        status = sixel_km_metal_prepare();
        if (status == SIXEL_OK)
            sixel_km_metal_prepare_icc();
        pthread_mutex_unlock(&sixel_km_metal_lock);
    }
    pipelines = &sixel_km_metal_icc_pipelines;
    if (status != SIXEL_OK || !sixel_km_metal_sparse_ready(pipelines) ||
            pipelines->finish.maxTotalThreadsPerThreadgroup < 128u)
        return SIXEL_FALSE;

    input = [sixel_km_metal_device newBufferWithLength:TAPS * sizeof(*taps)
        options:MTLResourceStorageModeShared];
    raster = [sixel_km_metal_device
        newBufferWithLength:RECORDS * sizeof(*source)
        options:MTLResourceStorageModeShared];
    keys = [sixel_km_metal_device newBufferWithLength:CONTRIBUTIONS * 8u
        options:MTLResourceStorageModePrivate];
    hash_ready =
        sixel_km_metal_icc_hash_insert.maxTotalThreadsPerThreadgroup >= 128u &&
        sixel_km_metal_icc_hash_order.maxTotalThreadsPerThreadgroup >= 128u &&
        sixel_km_metal_icc_hash_finish.maxTotalThreadsPerThreadgroup >= 128u;
    scratch = [sixel_km_metal_device
        newBufferWithLength:CONTRIBUTIONS * (hash_ready ? 16u : 8u)
        options:MTLResourceStorageModePrivate];
    order = [sixel_km_metal_device newBufferWithLength:(CONTRIBUTIONS + 1u) * 8u
        options:MTLResourceStorageModeShared];
    /* The sort packs seeds by occupied bin. The hash uses the ordinal
     * of each bin's first contribution as its seed index. */
    seeds = [sixel_km_metal_device newBufferWithLength:TAPS * 8u * 32u
        options:MTLResourceStorageModeShared];
    hot = masks = nil;
    hot_ready = sixel_km_metal_icc_hot_order.threadExecutionWidth >= 8u &&
        sixel_km_metal_icc_hot_order.threadExecutionWidth <= 32u &&
        sixel_km_metal_icc_hot_finish.threadExecutionWidth >= 8u &&
        sixel_km_metal_icc_hot_finish.threadExecutionWidth <= 32u;
    if (histogram->bits_per_axis == 7u &&
            hot_ready &&
            sixel_km_metal_icc_hot_clear.maxTotalThreadsPerThreadgroup >=
                128u &&
            sixel_km_metal_icc_hot_mark.maxTotalThreadsPerThreadgroup >= 128u) {
        hot = [sixel_km_metal_device
            newBufferWithLength:sizeof(sixel_km_icc_hot_t)
            options:MTLResourceStorageModeShared];
        masks = [sixel_km_metal_device newBufferWithLength:
            CONTRIBUTIONS / 8u * SIXEL_KM_ICC_HOT_PAGE
            options:MTLResourceStorageModePrivate];
    }
    hot_ready = hot != nil && masks != nil;
    compact_ready = hot_ready &&
        sixel_km_metal_icc_compact_order.threadExecutionWidth >= 8u &&
        sixel_km_metal_icc_compact_order.threadExecutionWidth <= 32u &&
        sixel_km_metal_icc_compact_order.maxTotalThreadsPerThreadgroup >=
            128u &&
        sixel_km_metal_icc_compact_finish.threadExecutionWidth >= 8u &&
        sixel_km_metal_icc_compact_finish.threadExecutionWidth <= 32u;
    status = SIXEL_FALSE;
    dictionary = NULL;
    locations = NULL;
    if (input == nil || raster == nil || keys == nil || scratch == nil ||
            order == nil || seeds == nil)
        goto cleanup;
    dictionary = sixel_allocator_malloc(allocator,
                                        DICTIONARY * sizeof(*dictionary));
    locations = sixel_allocator_malloc(allocator,
                                       CONTRIBUTIONS * sizeof(*locations));
    if (dictionary == NULL || locations == NULL)
        goto cleanup;
    taps = [input contents];
    source = [raster contents];
    tap_job.taps = taps;
    tap_job.config = config;
    tap_job.bits = histogram->bits_per_axis;
    if (fegetenv(&tap_job.environment))
        goto cleanup;
    workers = sixel_threads_resolve_fanout();
    if (workers < 1)
        workers = 1;
    if (workers > SIXEL_KM_ICC_TAP_JOBS)
        workers = SIXEL_KM_ICC_TAP_JOBS;
    params[3] = (uint32_t)fma_mask;
    batches = hash_batches = 0u;
    pixel = visible = records = prepared = 0u;
    memset(&stats, 0, sizeof(stats));
    stats.trace = trace;
    packing = dispatch = 0.0;
    while (pixel < extent) {
        phase = trace ? sixel_timer_now() : 0.0;
        used = distinct = 0u;
        window_visible = visible;
        previous = NULL;
        memset(dictionary, 0, DICTIONARY * sizeof(*dictionary));
        for (first = pixel; pixel < extent && pixel - first < PIXELS &&
                used < RECORDS; ++pixel) {
            if (mask[pixel] != 0u)
                continue;
            raw = samples + pixel * 3u;
            if (previous != NULL &&
                    memcmp(raw, previous, sizeof(entry->raw)) == 0) {
                ++visible;
                ++source[used - 1u].repeat;
                continue;
            }
            entry = sixel_km_icc_find(dictionary, DICTIONARY - 1u, raw);
            if (entry->index == 0u) {
                memcpy(taps[distinct].color, raw, sizeof(entry->raw));
                memcpy(entry->raw, raw, sizeof(entry->raw));
                entry->index = ++distinct;
            }
            source[used].tap = entry->index - 1u;
            source[used].repeat = 1u;
            previous = raw;
            ++visible;
            ++used;
        }
        if (used && !sixel_km_prepare_icc_window(&tap_job, distinct, workers))
            goto cleanup;
        if (trace)
            packing += sixel_timer_now() - phase;
        if (!used)
            continue;
        params[0] = used * 8u;
        params[1] = histogram->bits_per_axis;
        /* Bitmap jobs use hash buckets (1), a small tap dictionary (2),
         * or hash buckets with packed ordinals (3). */
        params[2] = 0u;
        hash = hash_ready && distinct * 8u >= used * 7u;
        if (hot_ready) {
            ((sixel_km_icc_hot_t *)[hot contents])->count = 0u;
            if (hash) {
                params[2] = compact_ready &&
                    params[0] <= SIXEL_KM_ICC_HOT_SHORT_SLOTS &&
                    used >= SIXEL_KM_ICC_COMPACT_MIN ? 3u : 1u;
            }
            else if (used >= 2048u && distinct <= SIXEL_KM_ICC_HOT_TAPS &&
                    visible - window_visible <= used + used / 8u &&
                    sixel_km_icc_hot_plan([hot contents], taps, distinct))
                params[2] = 2u;
        }
        if (hash) {
            slots = 128u;
            while (slots < params[0] * 2u)
                slots *= 2u;
            params[1] = slots - 1u;
        }
        phase = trace ? sixel_timer_now() : 0.0;
        @autoreleasepool {
            completed = sixel_km_metal_icc_batch(histogram, input, raster,
                keys, scratch, order, seeds, hot, masks, params, hash,
                locations, &stats, allocator);
            if (completed < 0) {
                hash_ready = hash = 0;
                params[1] = histogram->bits_per_axis;
                params[2] = 0u;
                completed = sixel_km_metal_icc_batch(histogram, input, raster,
                    keys, scratch, order, seeds, hot, masks, params, 0,
                    locations, &stats, allocator);
            }
            if (!completed)
                goto cleanup;
        }
        if (trace)
            dispatch += sixel_timer_now() - phase;
        ++batches;
        hash_batches += hash != 0;
        records += used;
        prepared += distinct;
    }
    if (visible != config->visible_sample_count)
        goto cleanup;
    status = SIXEL_OK;
    if (trace)
        fprintf(stderr, "LSXKMSOFTBINICCMETAL1|samples=%" SIXEL_PRI_SIZE
            "|bins=%u|bits=%u|records=%" SIXEL_PRI_SIZE
            "|batches=%u|replayed_bins=0|fma_mask=%d|prepared=%" SIXEL_PRI_SIZE
            "|hash_batches=%u|local_sorts=%" SIXEL_PRI_SIZE
            "|hot_bins=%" SIXEL_PRI_SIZE "|hot_pages=%" SIXEL_PRI_SIZE
            "|compact_bins=%" SIXEL_PRI_SIZE
            "|hot_ready=%d|compact_ready=%d|prepare_ms=%.6f|submit_ms=%.6f|"
            "order_gpu_ms=%.6f|"
            "moments_gpu_ms=%.6f|wall_ms=%.6f|\n",
            SIXEL_PRINTF_SIZE(visible), histogram->size,
            histogram->bits_per_axis, SIXEL_PRINTF_SIZE(records),
            batches, fma_mask, SIXEL_PRINTF_SIZE(prepared), hash_batches,
            SIXEL_PRINTF_SIZE(stats.local_sorts),
            SIXEL_PRINTF_SIZE(stats.hot_bins),
            SIXEL_PRINTF_SIZE(stats.hot_pages),
            SIXEL_PRINTF_SIZE(stats.compact_bins), hot_ready,
            compact_ready, packing * 1000.0, dispatch * 1000.0,
            stats.order_gpu * 1000.0, stats.moments_gpu * 1000.0,
            (sixel_timer_now() - started) * 1000.0);

cleanup:
    if (locations != NULL)
        sixel_allocator_free(allocator, locations);
    if (dictionary != NULL)
        sixel_allocator_free(allocator, dictionary);
    [masks release];
    [hot release];
    [seeds release];
    [order release];
    [scratch release];
    [keys release];
    [raster release];
    [input release];
    if (status != SIXEL_OK && histogram->size) {
        memset(histogram->entries, 0,
               (size_t)histogram->capacity * sizeof(*histogram->entries));
        if (histogram->reference_occupied != NULL)
            memset(histogram->reference_occupied, 0,
                   (histogram->reference_mask + 1u) / 8u);
        histogram->size = 0u;
    }
    return status;
}

/* Window the contribution sort and moment buffers. The CPU table retains
 * the first-occurrence placement and exact GPU accumulators across batches,
 * but never adds a weight or color. A declined frame clears all reservations
 * before the caller retries the complete reference histogram. */
/* Widen native samples as needed without copying the full frame. */
static inline double
sixel_km_metal_soft_coordinate(void const *samples, size_t index,
    int input_is_float32)
{
    return input_is_float32 ? ((float const *)samples)[index]
                            : ((double const *)samples)[index];
}

static SIXELSTATUS
sixel_km_metal_soft_q31_batches(sixel_palette_bin_histogram_t *histogram,
    void const *samples, size_t count, int input_is_float32, int fma_mask,
    int trace, double started, unsigned char const *mask, size_t extent)
{
    enum {
        BATCH = 65536,
        CONTRIBUTIONS = 8 * BATCH,
        RUNS = CONTRIBUTIONS / 1025
    };
    sixel_km_metal_sparse_pipelines_t const *pipelines;
    id<MTLBuffer> input, bins, order, keys, scratch, runs, seeds, sorted;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> encoder;
    uint32_t params[4];
    uint32_t *packed, *ordered;
    size_t first, points, i, pixel, output;
    double scaled;
    unsigned int batches, continued, longest;
    SIXELSTATUS status;

    pipelines = &sixel_km_metal_q31_pipelines;
    if (pipelines->finish.maxTotalThreadsPerThreadgroup < 128u ||
            pipelines->repeats.maxTotalThreadsPerThreadgroup < 128u ||
            pipelines->resume.threadExecutionWidth == 0u ||
            CONTRIBUTIONS * 32u > sixel_km_metal_device.maxBufferLength)
        return SIXEL_FALSE;
    input = [sixel_km_metal_device newBufferWithLength:BATCH * 12u
        options:MTLResourceStorageModeShared];
    bins = [sixel_km_metal_device newBufferWithLength:CONTRIBUTIONS * 32u
        options:MTLResourceStorageModePrivate];
    order = [sixel_km_metal_device newBufferWithLength:(CONTRIBUTIONS + 1u) * 8u
        options:MTLResourceStorageModeShared];
    keys = [sixel_km_metal_device newBufferWithLength:CONTRIBUTIONS * 8u
        options:MTLResourceStorageModePrivate];
    scratch = [sixel_km_metal_device newBufferWithLength:CONTRIBUTIONS * 8u
        options:MTLResourceStorageModePrivate];
    runs = [sixel_km_metal_device
        newBufferWithLength:RUNS * sizeof(sixel_km_q31_run_t)
        options:MTLResourceStorageModeShared];
    seeds = [sixel_km_metal_device newBufferWithLength:CONTRIBUTIONS * 32u
        options:MTLResourceStorageModeShared];
    status = SIXEL_FALSE;
    if (input == nil || bins == nil || order == nil || keys == nil ||
            scratch == nil || runs == nil || seeds == nil)
        goto cleanup;

    packed = [input contents];
    ordered = [order contents];
    params[1] = histogram->bits_per_axis;
    params[2] = 1u;
    params[3] = (uint32_t)fma_mask;
    batches = continued = longest = 0u;
    pixel = 0u;
    for (first = 0u; first < count; first += points) {
        @autoreleasepool {
            points = count - first < BATCH ? count - first : BATCH;
            params[0] = (uint32_t)(points * 8u);
            if (mask == NULL) {
                for (i = 0u; i < points * 3u; ++i)
                    packed[i] = (uint32_t)(sixel_km_metal_soft_coordinate(
                        samples, first * 3u + i, input_is_float32) * 0x1p31);
            } else {
                /* Fill exactly one batch of visible samples in raster order.
                 * A failed coordinate check rolls back the whole histogram. */
                output = 0u;
                for (; pixel < extent && output < points * 3u; ++pixel) {
                    if (mask[pixel] != 0u)
                        continue;
                    for (i = 0u; i < 3u; ++i) {
                        scaled = ((float const *)samples)[pixel * 3u + i]
                            * 0x1p31;
                        if (!(scaled >= 0.0 && scaled <= 0x1p31) ||
                                scaled != (uint32_t)scaled)
                            goto cleanup;
                        packed[output++] = (uint32_t)scaled;
                    }
                }
                if (output != points * 3u)
                    goto cleanup;
            }

            command = [sixel_km_metal_queue commandBuffer];
            blit = [command blitCommandEncoder];
            if (blit == nil)
                goto cleanup;
            [blit fillBuffer:order range:NSMakeRange(0, (params[0] + 1u) * 8u)
                                  value:0];
            [blit endEncoding];
            encoder = [command computeCommandEncoder];
            if (encoder == nil)
                goto cleanup;
            sorted = sixel_km_metal_record_sparse_bins(encoder, input, bins,
                order, keys, scratch, nil, params, pipelines);
            [encoder endEncoding];
            [command commit];
            [command waitUntilCompleted];
            sixel_gpu_statistics_record_metal(command);
            if ([command status] != MTLCommandBufferStatusCompleted ||
                    !sixel_km_metal_seed_q31(histogram, ordered,
                                             [seeds contents], params[0]))
                goto cleanup;

            command = [sixel_km_metal_queue commandBuffer];
            encoder = [command computeCommandEncoder];
            if (encoder == nil)
                goto cleanup;
            [encoder setComputePipelineState:pipelines->finish];
            [encoder setBuffer:input offset:0 atIndex:0];
            [encoder setBuffer:sorted offset:0 atIndex:1];
            [encoder setBuffer:order offset:0 atIndex:2];
            [encoder setBytes:params length:sizeof(params) atIndex:3];
            [encoder setBuffer:bins offset:0 atIndex:4];
            [encoder setBuffer:runs offset:0 atIndex:5];
            [encoder setBuffer:seeds offset:0 atIndex:6];
            [encoder dispatchThreadgroups:MTLSizeMake(
                (params[0] + 127u) / 128u, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
            [encoder endEncoding];
            [command commit];
            [command waitUntilCompleted];
            sixel_gpu_statistics_record_metal(command);
            if ([command status] != MTLCommandBufferStatusCompleted)
                goto cleanup;
            if (ordered[0] &&
                    (ordered[0] > params[0] / 1025u ||
                     ordered[1] <= 1024u || ordered[1] > points ||
                     !sixel_km_metal_resume_q31(input, bins, order, runs, seeds,
                          params, ordered[0], ordered[1])))
                goto cleanup;
            if (!sixel_km_metal_store_q31_batch(histogram, ordered,
                    [seeds contents], [runs contents], params[0]))
                goto cleanup;
            ++batches;
            continued += ordered[0];
            if (longest < ordered[1])
                longest = ordered[1];
        }
    }
    status = SIXEL_OK;
    if (trace)
        fprintf(stderr, "LSXKMSOFTBINQ31METAL1|samples=%" SIXEL_PRI_SIZE
            "|bins=%u|wall_ms=%.6f|bits=%u|device_bins=%u|replayed_bins=0|"
            "fma_mask=%d|continued_bins=%u|largest_run=%u|batches=%u|\n",
            SIXEL_PRINTF_SIZE(count), histogram->size,
            (sixel_timer_now() - started) * 1000.0,
            histogram->bits_per_axis, histogram->size, fma_mask, continued,
            longest, batches);

cleanup:
    [seeds release];
    [runs release];
    [scratch release];
    [keys release];
    [order release];
    [bins release];
    [input release];
    if (status != SIXEL_OK && histogram->size) {
        memset(histogram->entries, 0,
               (size_t)histogram->capacity * sizeof(*histogram->entries));
        histogram->size = 0u;
    }
    return status;
}

static SIXELSTATUS
sixel_kmeans_metal_soft_bins_impl(sixel_palette_bin_histogram_t *histogram,
    void const *samples, size_t count, int input_is_float32,
    unsigned char const *mask, size_t extent)
{
    enum {
        Q10_SAMPLE_LIMIT = 1u << 20,
        Q31_SAMPLE_LIMIT = 1u << 25
    };
    id<MTLBuffer> input, bins, order, keys, scratch, runs;
    id<MTLCommandBuffer> command;
    id<MTLBlitCommandEncoder> blit;
    id<MTLComputeCommandEncoder> encoder;
    uint16_t *packed;
    uint32_t *packed_q31;
    sixel_km_metal_sparse_pipelines_t const *pipelines;
    uint32_t params[4];
    uint32_t const *ordered, *moments, *cell;
    unsigned int bits, slots, q, used, threads, key, c;
    unsigned int completed, reduced, long_bins, continued, largest_run;
    size_t i, contributions, key_bytes, occupancy_limit, occupied, bin_bytes;
    double coord, scaled, sum[3], weight, weight_scale, sum_scale, started;
    int trace, sparse, q31, fma_mask;
    SIXELSTATUS status;

    bits = histogram->bits_per_axis;
    if (count < 16384u || count > Q31_SAMPLE_LIMIT ||
            bits < 4u || bits > 8u || histogram->size)
        return SIXEL_FALSE;
    slots = 1u << (3u * bits);
    sparse = bits > 6u;
    contributions = count * 8u;
    occupancy_limit = (size_t)histogram->capacity * 7u / 10u;
    occupied = contributions < slots ? contributions : slots;

    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    started = trace ? sixel_timer_now() : 0.0;
    used = 0u;
    q31 = 0;
    completed = reduced = long_bins = continued = largest_run = 0u;
    fma_mask = 0;
    /* Above either Q10 sample budget, validate directly in Q31. */
    for (i = 0u; mask == NULL && count <= Q10_SAMPLE_LIMIT &&
            (!sparse || count <= (1u << 17)) && i < count * 3u; ++i) {
        scaled = sixel_km_metal_soft_coordinate(samples, i, input_is_float32)
                 * 1024.0;
        if (!(scaled >= 0.0 && scaled <= 1024.0) ||
                scaled != (unsigned int)scaled)
            break;
        used |= (unsigned int)scaled;
    }
    if (i != count * 3u) {
        /* The device products explicitly round to nearest, ties to even. */
        if (sizeof(double) != sizeof(uint64_t) ||
                fegetround() != FE_TONEAREST)
            return SIXEL_FALSE;
        for (; mask == NULL && i < count * 3u; ++i) {
            coord = sixel_km_metal_soft_coordinate(samples, i,
                                                   input_is_float32);
            scaled = coord * 0x1p31;
            if (!(scaled >= 0.0 && scaled <= 0x1p31) ||
                    scaled != (uint32_t)scaled ||
                    (double)(float)coord != coord)
                return SIXEL_FALSE;
        }
        fma_mask = sixel_palette_bin_histogram_fma_mask();
        if (fma_mask < 0)
            return SIXEL_FALSE;
        q31 = 1;
        sparse = 1;
    } else if (occupied + 1u > occupancy_limit) {
        return SIXEL_FALSE;
    }
    pipelines = q31 ? &sixel_km_metal_q31_pipelines :
                      &sixel_km_metal_soft_pipelines;
    /* Use the coarsest exact denominator common to all coordinates.
     * Each moment has denominator at most 2^40, so the full integer
     * sum is at most 2^60 and cannot overflow. Each individual CPU
     * product is exact. If a bin has at most 2^53 numerator units,
     * all its nonnegative prefix sums are exact too, in any order. */
    q = 10u;
    while (q && !(used & 1u)) {
        used >>= 1u;
        --q;
    }
    weight_scale = ldexp(1.0, -3 * (int)q);
    sum_scale = ldexp(1.0, -4 * (int)q);

    @autoreleasepool {
        pthread_mutex_lock(&sixel_km_metal_lock);
        status = sixel_km_metal_prepare();
        if (status == SIXEL_OK)
            sixel_km_metal_prepare_soft(sparse, q31);
        pthread_mutex_unlock(&sixel_km_metal_lock);
        if (status != SIXEL_OK)
            return SIXEL_FALSE;
        if (sparse) {
            if (!sixel_km_metal_sparse_ready(pipelines))
                return SIXEL_FALSE;
        } else if (sixel_km_metal_soft_bin == nil ||
                   sixel_km_metal_soft_order == nil) {
            return SIXEL_FALSE;
        }
        if (q31 && (mask != NULL || count > (1u << 19)))
            return sixel_km_metal_soft_q31_batches(histogram, samples, count,
                input_is_float32, fma_mask, trace, started, mask, extent);
        key_bytes = ((contributions + 127u) & ~(size_t)127u) * 8u;
        bin_bytes = sparse ? contributions * 32u : (size_t)slots * 36u;
        /* The moment buffer is the largest individual Q31 allocation. */
        if (q31 && bin_bytes > sixel_km_metal_device.maxBufferLength)
            return SIXEL_FALSE;
        status = SIXEL_FALSE;
        runs = nil;
        /* A queued run needs at least 1025 distinct sorted contributions.
         * Its 48-byte record holds bounds, placement and four FP64 sums. */
        if (q31 && pipelines->finish.maxTotalThreadsPerThreadgroup >= 128u &&
                pipelines->resume.threadExecutionWidth > 0u &&
                pipelines->repeats.maxTotalThreadsPerThreadgroup >= 128u)
            runs = [sixel_km_metal_device
                newBufferWithLength:
                    (contributions / 1025u) * sizeof(sixel_km_q31_run_t)
                options:MTLResourceStorageModeShared];
        input = [sixel_km_metal_device newBufferWithLength:
            count * (q31 ? 12u : 6u) options:MTLResourceStorageModeShared];
        bins = [sixel_km_metal_device newBufferWithLength:bin_bytes
            options:MTLResourceStorageModeShared];
        keys = sparse ? [sixel_km_metal_device newBufferWithLength:key_bytes
            options:MTLResourceStorageModePrivate] : nil;
        scratch = sparse ? [sixel_km_metal_device newBufferWithLength:key_bytes
            options:MTLResourceStorageModePrivate] : nil;
        order = [sixel_km_metal_device
            newBufferWithLength:(contributions + 1u) * (q31 ? 8u : 4u)
            options:MTLResourceStorageModeShared];
        if (input == nil || bins == nil || order == nil ||
                (sparse && (keys == nil || scratch == nil)))
            goto cleanup;
        if (q31) {
            packed_q31 = [input contents];
            for (i = 0u; i < count * 3u; ++i)
                packed_q31[i] = (uint32_t)(sixel_km_metal_soft_coordinate(
                    samples, i, input_is_float32) * 0x1p31);
        } else {
            packed = [input contents];
            for (i = 0u; i < count * 3u; ++i)
                packed[i] = (uint16_t)(sixel_km_metal_soft_coordinate(
                    samples, i, input_is_float32) * 1024.0);
        }

        command = [sixel_km_metal_queue commandBuffer];
        blit = [command blitCommandEncoder];
        if (blit == nil)
            goto cleanup;
        if (!sparse)
            [blit fillBuffer:bins range:NSMakeRange(0, [bins length]) value:0];
        [blit fillBuffer:order range:NSMakeRange(0, [order length]) value:0];
        [blit endEncoding];
        encoder = [command computeCommandEncoder];
        if (encoder == nil)
            goto cleanup;
        params[0] = (uint32_t)(sparse ? contributions : count);
        params[1] = bits;
        params[2] = q31 ? 0u : q;
        params[3] = (uint32_t)fma_mask;
        if (sparse) {
            sixel_km_metal_record_sparse_bins(encoder, input, bins, order,
                                             keys, scratch, runs, params,
                                             pipelines);
        } else {
            [encoder setBuffer:input offset:0 atIndex:0];
            [encoder setBuffer:bins offset:0 atIndex:1];
            [encoder setBuffer:order offset:0 atIndex:2];
            [encoder setBytes:params length:sizeof(params) atIndex:3];
            [encoder setComputePipelineState:sixel_km_metal_soft_bin];
            threads =
                (unsigned int)sixel_km_metal_soft_bin.threadExecutionWidth;
            [encoder dispatchThreadgroups:MTLSizeMake(
                (count + threads - 1u) / threads, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
            [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
            [encoder setComputePipelineState:sixel_km_metal_soft_order];
            threads = (unsigned int)
                sixel_km_metal_soft_order.threadExecutionWidth;
            [encoder dispatchThreadgroups:MTLSizeMake(
                (slots + threads - 1u) / threads, 1, 1)
                threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
        }
        [encoder endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto cleanup;
        ordered = [order contents];
        if (q31) {
            /* When the theoretical occupancy exceeds the reference
             * capacity, count actual first occurrences before publishing.
             * Rehashing would change the CPU table's native order. */
            if (occupied + 1u > occupancy_limit) {
                occupied = 0u;
                for (i = 1u; i <= contributions; ++i)
                    occupied += ordered[2u * i] != 0u;
                if (occupied + 1u > occupancy_limit)
                    goto cleanup;
            }
            if (ordered[0] &&
                    (ordered[0] > contributions / 1025u ||
                     ordered[1] <= 1024u || ordered[1] > count ||
                     !sixel_km_metal_resume_q31(input, bins, order, runs, nil,
                          params, ordered[0], ordered[1])))
                goto cleanup;
            continued = ordered[0];
            largest_run = ordered[1];
            completed = sixel_km_metal_publish_q31(histogram, samples,
                ordered, [bins contents], [runs contents], contributions,
                &reduced, &long_bins);
            status = SIXEL_OK;
            goto cleanup;
        }
        if (ordered[0]) {
            if (trace)
                fprintf(stderr, "LSXKMSOFTBINREJECT1|bits=%u|"
                    "fraction_bits=%u|reason=fp64-prefix-bound|\n", bits, q);
            goto cleanup;
        }
        moments = [bins contents];
        /* Publish only after certification. The first sample and corner
         * that reach each bin determine the reference hash insertion order. */
        for (i = 1u; i <= contributions; ++i) {
            if (!ordered[i])
                continue;
            key = ordered[i] - 1u;
            cell = moments + (sparse ? 8u * (i - 1u) : 9u * key);
            weight = (double)(((uint64_t)cell[1] << 32u) | cell[0]) *
                weight_scale;
            for (c = 0u; c < 3u; ++c)
                sum[c] = (double)(((uint64_t)cell[2u*c+3u] << 32u) |
                                  cell[2u*c+2u]) * sum_scale;
            sixel_palette_bin_histogram_insert_moments(histogram, key,
                                                       weight, sum);
        }
        status = SIXEL_OK;
    cleanup:
        [runs release];
        [scratch release];
        [keys release];
        [order release];
        [bins release];
        [input release];
    }
    if (trace && status == SIXEL_OK && q31)
        fprintf(stderr, "LSXKMSOFTBINQ31METAL1|samples=%" SIXEL_PRI_SIZE
            "|bins=%u|wall_ms=%.6f|bits=%u|device_bins=%u|ordered_bins=%u|"
            "replayed_bins=%u|long_bins=%u|fma_mask=%d|"
            "continued_bins=%u|largest_run=%u|\n", SIXEL_PRINTF_SIZE(count),
            histogram->size, (sixel_timer_now() - started) * 1000.0, bits,
            completed, reduced, histogram->size - completed, long_bins,
            fma_mask, continued, largest_run);
    else if (trace && status == SIXEL_OK)
        fprintf(stderr, "LSXKMSOFTBINMETAL1|samples=%" SIXEL_PRI_SIZE
            "|bins=%u|wall_ms=%.6f|bits=%u|fraction_bits=%u|layout=%s|\n",
            SIXEL_PRINTF_SIZE(count), histogram->size,
            (sixel_timer_now() - started) * 1000.0, bits, q,
            sparse ? "sparse" : "dense");
    return status;
}

SIXELSTATUS
sixel_kmeans_metal_soft_bins(sixel_palette_bin_histogram_t *histogram,
    void const *samples, size_t count, int input_is_float32)
{
    return sixel_kmeans_metal_soft_bins_impl(histogram, samples, count,
        input_is_float32, NULL, count);
}

SIXELSTATUS
sixel_kmeans_metal_masked_soft_bins(sixel_palette_bin_histogram_t *histogram,
    float const *samples, unsigned char const *mask, size_t extent,
    size_t visible_count)
{
    if (mask == NULL || visible_count > extent || extent > (1u << 25))
        return SIXEL_FALSE;
    return sixel_kmeans_metal_soft_bins_impl(histogram, samples,
        visible_count, 1, mask, extent);
}


typedef struct sixel_km_projection_key {
    uint64_t key;
    uint32_t index, padding;
} sixel_km_projection_key_t;

int
sixel_kmeans_metal_sort_projections(sixel_kmeans_projection_entry_t *entries,
    double const *weights, unsigned int count)
{
    id<MTLBuffer> input, scratch, tmp;
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    sixel_km_projection_key_t *keys;
    NSUInteger bytes;
    uint64_t bits;
    uint32_t params[2];
    unsigned int i, index;
    int trace, sorted;
    double started;
    SIXELSTATUS status;

    if (count < 16384u || count > (1u << 20) || sizeof(double) != sizeof(bits))
        return 0;
    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    started = trace ? sixel_timer_now() : 0.0;
    sorted = 0;
    @autoreleasepool {
        pthread_mutex_lock(&sixel_km_metal_lock);
        status = sixel_km_metal_prepare();
        if (status == SIXEL_OK)
            sixel_km_metal_prepare_staged();
        pthread_mutex_unlock(&sixel_km_metal_lock);
        if (status != SIXEL_OK || sixel_km_metal_tiles == nil ||
                sixel_km_metal_merge == nil ||
                sixel_km_metal_tiles.maxTotalThreadsPerThreadgroup < 128u ||
                sixel_km_metal_merge.maxTotalThreadsPerThreadgroup < 128u)
            return 0;
        params[0] = (count + 127u) & ~127u;
        bytes = (NSUInteger)params[0] * sizeof(*keys);
        input = [sixel_km_metal_device newBufferWithLength:bytes
            options:MTLResourceStorageModeShared];
        scratch = [sixel_km_metal_device newBufferWithLength:bytes
            options:MTLResourceStorageModeShared];
        if (input == nil || scratch == nil)
            goto cleanup;
        keys = [input contents];
        for (i = 0; i < count; ++i) {
            if (!isfinite(entries[i].projection))
                goto cleanup;
            memcpy(&bits, &entries[i].projection, sizeof(bits));
            /* Zero of either sign compares equal. Sorting the sign-folded
             * unsigned key gives the reference order for finite doubles. */
            if (entries[i].projection == 0.0)
                bits = 0;
            keys[i].key = bits >> 63u ? ~bits :
                bits ^ (UINT64_C(1) << 63u);
            keys[i].index = i;
        }
        for (; i < params[0]; ++i) {
            keys[i].key = UINT64_MAX;
            keys[i].index = i;
        }
        command = [sixel_km_metal_queue commandBuffer];
        encoder = [command computeCommandEncoder];
        if (encoder == nil)
            goto cleanup;
        [encoder setComputePipelineState:sixel_km_metal_tiles];
        [encoder setBuffer:input offset:0 atIndex:0];
        [encoder dispatchThreadgroups:MTLSizeMake(params[0] / 128u, 1, 1)
                 threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
        [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [encoder setComputePipelineState:sixel_km_metal_merge];
        for (params[1] = 128u; params[1] < count; params[1] *= 2u) {
            [encoder setBuffer:input offset:0 atIndex:0];
            [encoder setBuffer:scratch offset:0 atIndex:1];
            [encoder setBytes:params length:sizeof(params) atIndex:2];
            [encoder dispatchThreadgroups:MTLSizeMake(params[0] / 128u, 1, 1)
                     threadsPerThreadgroup:MTLSizeMake(128u, 1, 1)];
            [encoder memoryBarrierWithScope:MTLBarrierScopeBuffers];
            tmp = input;
            input = scratch;
            scratch = tmp;
        }
        [encoder endEncoding];
        [command commit];
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        if ([command status] != MTLCommandBufferStatusCompleted)
            goto cleanup;
        keys = [input contents];
        /* qsort need not be stable. Preserve the platform's original seed
         * and accumulation order by returning ties to that comparator. */
        for (i = 1; i < count; ++i)
            if (keys[i - 1u].key >= keys[i].key)
                goto cleanup;
        for (i = 0; i < count; ++i) {
            index = keys[i].index;
            entries[i].index = index;
            entries[i].weight = weights == NULL ? 1.0 : weights[index];
        }
        sorted = 1;
    cleanup:
        [scratch release];
        [input release];
    }
    if (trace)
        fprintf(stderr, "LSXKMPCAMETAL1|points=%u|sorted=%d|wall_ms=%.6f|\n",
            count, sorted, (sixel_timer_now() - started) * 1000.0);
    return sorted;
}

static int
sixel_kmeans_metal_is_initialized(void)
{
    int initialized;

    /* The compiler publishes all four pipelines under this lock and never
     * replaces them after success. A concurrent preparation is still cold
     * for AUTO: do not wait for it or speculatively compile for later work. */
    if (pthread_mutex_trylock(&sixel_km_metal_lock) != 0) {
        return 0;
    }
    initialized = sixel_km_metal_initialized;
    pthread_mutex_unlock(&sixel_km_metal_lock);
    return initialized;
}

static int
sixel_kmeans_metal_is_available(void)
{
    id<MTLDevice> device;
    int available;

    available = 0;
    @autoreleasepool {
        device = MTLCreateSystemDefaultDevice();
        available = device != nil;
        [device release];
    }
    return available;
}

SIXELSTATUS
sixel_kmeans_metal_refine_hints(sixel_kmeans_refine_request_t const *request,
    unsigned int *iterations, unsigned int *hints)
{
    SIXELSTATUS status;
    sixel_km_metal_params_t params;
    sixel_km_metal_state_t *state;
    id<MTLBuffer> buffers[SIXEL_KM_BUFFERS];
    id<MTLCommandBuffer> command;
    id<MTLComputeCommandEncoder> encoder;
    NSUInteger lengths[SIXEL_KM_BUFFERS];
    NSUInteger counts[4];
    NSUInteger threads;
    NSUInteger count;
    size_t index;
    unsigned int iteration;
    unsigned int stage;
    float *values;
    double minimum[3];
    double maximum[3];
    double value;
    double margin;
    unsigned int channel;
    /* Profiling splits dispatches only when explicitly requested. Normal
     * tracing retains the production single-command-buffer submission. */
    id<MTLCommandBuffer> commands[116 * 4];
    double encode_ms[116 * 4];
    double submit_ms[116 * 4];
    double phase_ms[9];
    double start, mark, phase_start, gpu_start, gpu_end, total_ms;
    char const *profile;
    char const *device_name;
    char const *phase_names[9] = {"prepare",  "allocate", "upload",
                                  "encode",   "submit",   "wait",
                                  "validate", "publish",  "release"};
    char const *stage_names[4] = {"assign", "partial", "reduce", "update"};
    unsigned int command_count, finished_iterations, repairs, command_index;
    int trace, split, completed, active_phase, scored;

    trace = sixel_diagnostics_trace_topic_is_enabled("kmeans_backend");
    profile = sixel_compat_getenv("SIXEL_KMEANS_GPU_PROFILE");
    split = trace && profile != NULL && strcmp(profile, "stages") == 0;
    start = trace ? sixel_timer_now() : 0.0;
    phase_start = start;
    active_phase = 0;
    command_count = finished_iterations = repairs = 0u;
    completed = scored = 0;
    command = nil;
    memset(commands, 0, sizeof(commands));
    memset(encode_ms, 0, sizeof(encode_ms));
    memset(submit_ms, 0, sizeof(submit_ms));
    memset(phase_ms, 0, sizeof(phase_ms));
    memset(buffers, 0, sizeof(buffers));
    memset(&params, 0, sizeof(params));
    params.points = request->point_count;
    params.centers = request->center_count;
    params.groups = (params.points + 511u) / 512u;
    params.min_iterations = request->min_iterations;
    params.round_centers = request->round_centers != 0;
    params.threshold = (float)request->threshold;
    lengths[SIXEL_KM_POINTS] = (NSUInteger)params.points * 3u * sizeof(float);
    lengths[SIXEL_KM_WEIGHTS] = (NSUInteger)params.points * sizeof(float);
    lengths[SIXEL_KM_CENTERS] = (NSUInteger)params.centers * 3u * sizeof(float);
    lengths[SIXEL_KM_MEMBERSHIP] = (NSUInteger)params.points * sizeof(uint32_t);
    lengths[SIXEL_KM_DISTANCES] = lengths[SIXEL_KM_WEIGHTS];
    lengths[SIXEL_KM_PARTIALS] =
        (NSUInteger)params.groups * params.centers * 4u * sizeof(float);
    lengths[SIXEL_KM_SUMS] = (NSUInteger)params.centers * 4u * sizeof(float);
    lengths[SIXEL_KM_STATE] = sizeof(*state);
    lengths[SIXEL_KM_MAXIMA] = (NSUInteger)params.groups *
        SIXEL_KMEANS_GPU_MAXIMA_PER_TILE * sizeof(uint32_t);
    counts[0] = params.points;
    counts[1] = params.groups;
    counts[2] = params.centers;
    counts[3] = 1u;

    @autoreleasepool {
        if (request->test_failure == 1) {
            status = SIXEL_FEATURE_ERROR;
            goto cleanup;
        }
        pthread_mutex_lock(&sixel_km_metal_lock);
        status = sixel_km_metal_prepare();
        if (status == SIXEL_OK && hints != NULL && !split)
            sixel_km_metal_prepare_staged();
        pthread_mutex_unlock(&sixel_km_metal_lock);
        if (status != SIXEL_OK) {
            goto cleanup;
        }
        if (trace) {
            phase_ms[0] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = 1;
        status = SIXEL_BAD_ALLOCATION;
        for (index = 0u; index < SIXEL_KM_BUFFERS; ++index) {
            buffers[index] = [sixel_km_metal_device
                newBufferWithLength:lengths[index]
                            options:MTLResourceStorageModeShared];
            if (buffers[index] == nil ||
                (request->test_failure == 2 && index == 3u)) {
                goto cleanup;
            }
        }
        if (trace) {
            phase_ms[1] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = 2;
        values = [buffers[SIXEL_KM_POINTS] contents];
        for (index = 0u; index < (size_t)params.points * 3u; ++index) {
            values[index] = (float)request->points[index];
        }
        values = [buffers[SIXEL_KM_WEIGHTS] contents];
        for (index = 0u; index < params.points; ++index) {
            values[index] = request->weights == NULL
                                ? 1.0f
                                : (float)request->weights[index];
        }
        values = [buffers[SIXEL_KM_CENTERS] contents];
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            values[index] = (float)request->centers[index];
        }
        state = [buffers[SIXEL_KM_STATE] contents];
        memset(state, 0, sizeof(*state));
        if (trace) {
            phase_ms[2] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = -1;
        mark = trace ? sixel_timer_now() : 0.0;
        if (!split) {
            command = [sixel_km_metal_queue commandBuffer];
            if (command == nil)
                goto cleanup;
        }
        if (trace)
            phase_ms[3] += (sixel_timer_now() - mark) * 1000.0;
        for (iteration = 0u; iteration < request->max_iterations; ++iteration) {
            for (stage = 0u; stage < 4u; ++stage) {
                command_index = iteration * 4u + stage;
                mark = trace ? sixel_timer_now() : 0.0;
                if (split) {
                    command = [sixel_km_metal_queue commandBuffer];
                    if (command == nil)
                        goto cleanup;
                }
                encoder = [command computeCommandEncoder];
                if (encoder == nil) {
                    goto cleanup;
                }
                [encoder
                    setComputePipelineState:sixel_km_metal_pipelines[stage]];
                for (index = 0u; index < SIXEL_KM_BUFFERS; ++index) {
                    [encoder setBuffer:buffers[index] offset:0 atIndex:index];
                }
                [encoder setBytes:&params
                           length:sizeof(params)
                          atIndex:SIXEL_KM_BUFFERS];
                threads = stage == 3u ? 1u : 128u;
                if (threads > [sixel_km_metal_pipelines[stage]
                                  maxTotalThreadsPerThreadgroup]) {
                    threads = [sixel_km_metal_pipelines[stage]
                        maxTotalThreadsPerThreadgroup];
                }
                /* Partial sums use one cooperative group per 512 points;
                 * the other kernels retain one thread per output item. */
                count = stage == 1u ? counts[stage]
                                    : (counts[stage] + threads - 1u) / threads;
                [encoder dispatchThreadgroups:MTLSizeMake(count, 1, 1)
                        threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
                [encoder endEncoding];
                if (trace) {
                    encode_ms[command_index] =
                        (sixel_timer_now() - mark) * 1000.0;
                    phase_ms[3] += encode_ms[command_index];
                }
                if (split) {
                    /* Queue order preserves every dependency. There is no
                     * CPU wait/readback between iterations, even here. */
                    commands[command_count++] = command;
                    mark = sixel_timer_now();
                    [command commit];
                    submit_ms[command_index] =
                        (sixel_timer_now() - mark) * 1000.0;
                    phase_ms[4] += submit_ms[command_index];
                }
            }
        }
        if (!split && hints != NULL && sixel_km_metal_score != nil) {
            mark = trace ? sixel_timer_now() : 0.0;
            encoder = [command computeCommandEncoder];
            if (encoder != nil) {
                [encoder setComputePipelineState:sixel_km_metal_score];
                [encoder setBuffer:buffers[SIXEL_KM_POINTS] offset:0
                           atIndex:SIXEL_KM_POINTS];
                [encoder setBuffer:buffers[SIXEL_KM_CENTERS] offset:0
                           atIndex:SIXEL_KM_CENTERS];
                [encoder setBuffer:buffers[SIXEL_KM_DISTANCES] offset:0
                           atIndex:SIXEL_KM_DISTANCES];
                [encoder setBytes:&params length:2u * sizeof(uint32_t)
                           atIndex:SIXEL_KM_BUFFERS];
                threads = [sixel_km_metal_score threadExecutionWidth];
                [encoder dispatchThreadgroups:MTLSizeMake(
                    (params.points + threads - 1u) / threads, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(threads, 1, 1)];
                [encoder endEncoding];
                scored = 1;
            }
            if (trace)
                phase_ms[3] += (sixel_timer_now() - mark) * 1000.0;
        }
        if (!split) {
            commands[command_count++] = command;
            mark = trace ? sixel_timer_now() : 0.0;
            [command commit];
            if (trace)
                phase_ms[4] = (sixel_timer_now() - mark) * 1000.0;
        }
        mark = trace ? sixel_timer_now() : 0.0;
        [command waitUntilCompleted];
        sixel_gpu_statistics_record_metal(command);
        completed = 1;
        if (trace)
            phase_ms[5] = (sixel_timer_now() - mark) * 1000.0;
        phase_start = trace ? sixel_timer_now() : 0.0;
        active_phase = 6;
        status = SIXEL_RUNTIME_ERROR;
        /* A later buffer can complete after an earlier one failed. Check
         * every submission before reading or publishing shared results. */
        for (index = 0u; index < command_count; ++index) {
            if ([commands[index] status] != MTLCommandBufferStatusCompleted)
                goto cleanup;
        }
        if (request->test_failure == 3 || state->failed ||
            state->iterations == 0u ||
            state->iterations > request->max_iterations) {
            goto cleanup;
        }
        finished_iterations = state->iterations;
        repairs = state->repairs;
        /* Means must remain in the convex coordinate envelope. Empty
         * centers may retain their seeds; byte rounding expands by 0.5.
         * This also catches unstable cancellation during donor repair. */
        for (channel = 0u; channel < 3u; ++channel) {
            minimum[channel] = maximum[channel] = request->points[channel];
        }
        for (index = 0u; index < (size_t)params.points * 3u; ++index) {
            channel = (unsigned int)(index % 3u);
            value = request->points[index];
            minimum[channel] = fmin(minimum[channel], value);
            maximum[channel] = fmax(maximum[channel], value);
        }
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            channel = (unsigned int)(index % 3u);
            value = request->centers[index];
            minimum[channel] = fmin(minimum[channel], value);
            maximum[channel] = fmax(maximum[channel], value);
        }
        values = [buffers[SIXEL_KM_CENTERS] contents];
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            channel = (unsigned int)(index % 3u);
            margin =
                fmax(maximum[channel] - minimum[channel],
                     fmax(fabs(minimum[channel]), fabs(maximum[channel]))) *
                0.0001;
            if (request->round_centers)
                margin += 0.5;
            if (!isfinite(values[index]) ||
                values[index] < minimum[channel] - margin ||
                values[index] > maximum[channel] + margin) {
                goto cleanup;
            }
        }
        if (trace) {
            phase_ms[6] = (sixel_timer_now() - phase_start) * 1000.0;
            phase_start = sixel_timer_now();
        }
        active_phase = 7;
        /* Publish atomically with respect to fallback: no caller-owned
         * state changes until every output component has been checked. */
        for (index = 0u; index < (size_t)params.centers * 3u; ++index) {
            request->centers[index] = (double)values[index];
        }
        if (request->membership != NULL) {
            memcpy(request->membership, [buffers[SIXEL_KM_MEMBERSHIP] contents],
                   (size_t)params.points * sizeof(unsigned int));
        }
        if (hints != NULL) {
            if (scored)
                memcpy(hints, [buffers[SIXEL_KM_DISTANCES] contents],
                       lengths[SIXEL_KM_DISTANCES]);
            else
                memset(hints, 255, lengths[SIXEL_KM_DISTANCES]);
        }
        *iterations = state->iterations;
        status = SIXEL_OK;
    cleanup:
        if (trace && active_phase >= 0)
            phase_ms[active_phase] +=
                (sixel_timer_now() - phase_start) * 1000.0;
        /* Encoding failure after partial submission must still drain the
         * queue before freeing attempt resources or returning to fallback. */
        if (!completed && command_count > 0u) {
            mark = trace ? sixel_timer_now() : 0.0;
            [commands[command_count - 1u] waitUntilCompleted];
            sixel_gpu_statistics_record_metal(commands[command_count - 1u]);
            if (trace)
                phase_ms[5] += (sixel_timer_now() - mark) * 1000.0;
        }
        mark = trace ? sixel_timer_now() : 0.0;
        for (index = 0u; index < SIXEL_KM_BUFFERS; ++index) {
            [buffers[index] release];
        }
        if (trace) {
            phase_ms[8] = (sixel_timer_now() - mark) * 1000.0;
            total_ms = (sixel_timer_now() - start) * 1000.0;
            device_name = [[sixel_km_metal_device name] UTF8String];
            fprintf(stderr,
                    "LSXKMTIME1|mode=%s|M=%u|K=%u|limit=%u|"
                    "iterations=%u|repairs=%u|commands=%u|status=0x%04x|"
                    "wall_ms=%.6f|device=%s|\n",
                    split ? "stages" : "batch", params.points, params.centers,
                    request->max_iterations, finished_iterations, repairs,
                    command_count, (unsigned int)status, total_ms,
                    device_name != NULL ? device_name : "unavailable");
            for (index = 0u; index < 9u; ++index) {
                fprintf(stderr, "LSXKMPHASE1|phase=%s|cpu_ms=%.6f|\n",
                        phase_names[index], phase_ms[index]);
            }
            for (index = 0u; index < command_count; ++index) {
                /* GPU timestamps are valid only after completion. Zero
                 * means unavailable, not a zero-cost GPU dispatch. */
                gpu_start = [commands[index] GPUStartTime];
                gpu_end = [commands[index] GPUEndTime];
                fprintf(stderr,
                        "LSXKMSTAGE1|mode=%s|phase=%s|iteration=%u|"
                        "noop=%d|gpu_valid=%d|gpu_start_s=%.9f|gpu_end_s=%.9f|"
                        "gpu_ms=%.6f|encode_ms=%.6f|submit_ms=%.6f|\n",
                        split ? "stages" : "batch",
                        split ? stage_names[index % 4u] : "batch",
                        split ? (unsigned int)(index / 4u + 1u) : 0u,
                        split && index / 4u >= finished_iterations,
                        gpu_start > 0.0 && gpu_end >= gpu_start, gpu_start,
                        gpu_end,
                        gpu_start > 0.0 && gpu_end >= gpu_start
                            ? (gpu_end - gpu_start) * 1000.0
                            : -1.0,
                        split ? encode_ms[index] : phase_ms[3],
                        split ? submit_ms[index] : phase_ms[4]);
            }
        }
    }
    return status;
}

typedef struct kmeans_m32_refiner {
    sixel_kmeans_refiner_interface_t iface;
    sixel_atomic_u32_t ref;
    sixel_allocator_t *allocator;
} kmeans_m32_refiner_t;

static void
kmeans_m32_ref(sixel_kmeans_refiner_interface_t *self)
{
    kmeans_m32_refiner_t *refiner;

    refiner = (kmeans_m32_refiner_t *)self;
    (void)sixel_atomic_fetch_add_u32(&refiner->ref, 1);
}

static void
kmeans_m32_unref(sixel_kmeans_refiner_interface_t *self)
{
    kmeans_m32_refiner_t *refiner;
    sixel_allocator_t *allocator;

    refiner = (kmeans_m32_refiner_t *)self;
    if (sixel_atomic_fetch_sub_u32(&refiner->ref, 1) != 1) return;
    allocator = refiner->allocator;
    sixel_allocator_free(allocator, refiner);
    sixel_allocator_unref(allocator);
}

static int
kmeans_m32_available(sixel_kmeans_refiner_interface_t *self)
{
    (void)self;
    return sixel_kmeans_metal_is_available();
}

static int
kmeans_m32_initialized(sixel_kmeans_refiner_interface_t *self)
{
    (void)self;
    return sixel_kmeans_metal_is_initialized();
}

static SIXELSTATUS
kmeans_m32_refine(sixel_kmeans_refiner_interface_t *self,
    sixel_kmeans_refine_request_t const *request, unsigned int *iterations)
{
    (void)self;
    return sixel_kmeans_metal_refine_hints(request, iterations, NULL);
}

static sixel_kmeans_refiner_vtbl_t const kmeans_m32_vtbl = {
    kmeans_m32_ref, kmeans_m32_unref, kmeans_m32_available,
    kmeans_m32_initialized, kmeans_m32_refine
};

/* Ownership escapes through the returned component interface. */
#if defined(HAVE_OBJC_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic push
# pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
#endif
SIXELSTATUS
sixel_palette_kmeans_metal_float32_refine_new(sixel_allocator_t *allocator,
    void **result)
{
    kmeans_m32_refiner_t *refiner;

    if (allocator == NULL || result == NULL) return SIXEL_BAD_ARGUMENT;
    *result = NULL;
    refiner = sixel_allocator_calloc(allocator, 1, sizeof(*refiner));
    if (refiner == NULL) return SIXEL_BAD_ALLOCATION;
    refiner->iface.vtbl = &kmeans_m32_vtbl;
    refiner->ref = 1;
    refiner->allocator = allocator;
    sixel_allocator_ref(allocator);
    *result = &refiner->iface;
    return SIXEL_OK;
}
#if defined(HAVE_OBJC_DIAGNOSTIC_WANALYZER_MALLOC_LEAK)
# pragma GCC diagnostic pop
#endif
#endif /* HAVE_METAL */
