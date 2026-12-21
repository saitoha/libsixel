#!/bin/sh
# Compare normalized RGB888 soft bins with the staged CPU reference.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    printf '%s\n' 'ok 1 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    printf '%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$probe_status" -eq 0 || {
    printf '%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
set -- -.float32 -L 'builtin!' -Goffload -Wsrgb -Xsrgb -Fnone -p64 -dnone \
    --lookup-policy=none -4full-frame -5soft \
    -Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=4:iter=2:restarts=1 \
    -_none -aoff
set +x
# The mixed patch shares bins across a Metal continuation slice boundary.
input=$("${AWK:-awk}" 'BEGIN {
    print "P3\n129 129\n255"
    for (i = 0; i < 256; i++)
        print "13 29 41"
    for (i = 0; i < 4097; i++) {
        v = i % 3
        print 13 + v, 29 + v, 0
    }
    s = 1
    for (i = 0; i < (129 * 129 - 256 - 4097) * 3; i++) {
        s = (s * 1664525 + 1013904223) % 4294967296
        print int(s / 16777216)
    }
}')
reference=$(printf '%s\n' "$input" | SIXEL_TRACE_TOPIC=kmeans_backend \
    SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" 2>/dev/null) || {
    printf '%s\n' 'not ok 1 - CPU stage reference failed'
    exit 0
}
metal=$(printf '%s\n' "$input" | SIXEL_TRACE_TOPIC=kmeans_backend \
    SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" 2>/dev/null) || {
    printf '%s\n' 'not ok 1 - Q31 Metal encode failed'
    exit 0
}
test -n "$metal" && test "$metal" = "$reference" || {
    printf '%s\n' 'not ok 1 - Q31 Metal and CPU SIXEL differ'
    exit 0
}
reference_trace=$(printf '%s\n' "$input" | SIXEL_TRACE_TOPIC=kmeans_backend \
    SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '%s\n' 'not ok 1 - CPU stage trace failed'
    printf '%s\n' "$reference_trace" >&2
    exit 0
}
trace=$(printf '%s\n' "$input" | SIXEL_TRACE_TOPIC=kmeans_backend \
    SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '%s\n' 'not ok 1 - Metal stage trace failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMSOFTBINQ31METAL1|samples=16641|'*'|replayed_bins=0|'*'|continued_bins='[1-9]*) true ;;
    *) false ;;
esac || {
    printf '%s\n' 'not ok 1 - expected long Metal runs to continue on device'
    printf '%s\n' "$trace" >&2
    exit 0
}
reference_sse=${reference_trace##*|sse=}
metal_sse=${trace##*|sse=}
test "$reference_sse" != "$reference_trace" &&
    test "$metal_sse" != "$trace" &&
    test "${metal_sse%%|*}" = "${reference_sse%%|*}" || {
    printf '%s\n' 'not ok 1 - Q31 Metal and CPU FP64 objectives differ'
    printf '%s\n' "$reference_trace" "$trace" >&2
    exit 0
}
printf '%s\n' 'ok 1 - normalized RGB888 Metal soft bins preserve CPU SSE and SIXEL'
exit 0
