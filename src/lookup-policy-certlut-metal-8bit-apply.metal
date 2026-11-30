/* SPDX-License-Identifier: MIT */

struct CertlutByteApply {
    uint count, input_tail, index_tail;
};

/* Accel: LOOKUP-CERTLUT metal */
kernel void certlut_apply_plain(
    constant uint &colors [[buffer(1)]],
    device const uint *table [[buffer(3)]],
    constant CertlutByteApply &p [[buffer(4)]],
    device const packed_uchar3 *source [[buffer(5)]],
    device const packed_uchar3 *tail [[buffer(6)]],
    device uchar *indexes [[buffer(7)]],
    device uchar *index_tail [[buffer(8)]],
    uint gid [[thread_position_in_grid]])
{
    if (gid >= p.count) return;
    uchar3 q = gid < p.input_tail ? uchar3(source[gid])
        : uchar3(tail[gid - p.input_tail]);
    uint cell = (uint(q.x >> 4) << 8) | (uint(q.y >> 4) << 4) | (q.z >> 4);
    uint count = table[certlut_counts + cell];
    device const uint *row = table;
    if (count != 0U) row += certlut_palette_words + cell * certlut_capacity;
    uint index = count == 1U ? row[0] >> 24 :
        certlut_nearest(int3(q), count == 0U ? colors : count, row);
    device uchar *out = gid < p.index_tail ? indexes + gid
        : index_tail + (gid - p.index_tail);
    *out = uchar(index);
}
