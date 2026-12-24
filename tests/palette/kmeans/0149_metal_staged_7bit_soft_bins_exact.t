#!/bin/sh
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
# Verify sparse Metal 7-bit soft bins against CPU trilinear binning.
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 &&
    test "${HAVE_LIBTIFF-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP requires img2sixel, Metal and libtiff'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
set -- -.float32 -L 'libtiff!' -Goffload -Wsrgb -Xsrgb -Fnone -p64 -dnone \
    --lookup-policy=none -4full-frame -5soft \
    -Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=7:iter=2:restarts=1 \
    -_none -aoff
set +x
reference=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster q10 |
    SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" 2>/dev/null) || {
    printf '\n%s\n' 'not ok 1 - CPU soft stage encode failed'
    exit 0
}
metal=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster q10 |
    SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" 2>/dev/null) || {
    printf '\n%s\n' 'not ok 1 - Metal soft stage encode failed'
    exit 0
}
test -n "$metal" && test "$metal" = "$reference" || {
    printf '\n%s\n' 'not ok 1 - Metal and CPU soft binning changed SIXEL'
    exit 0
}
reference_trace=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster q10 |
    SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - CPU soft stage trace failed'
    printf '%s\n' "$reference_trace" >&2
    exit 0
}
trace=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/emit-raster q10 |
    SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Metal soft stage trace failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMSOFTBINMETAL1|samples=16384|'*'|bits=7|fraction_bits=10|layout=sparse|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Metal did not aggregate sparse 7-bit Q10 soft bins'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$reference_trace
$trace" in
    *'|sse='*'
'*'|sse='*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - missing FP64 objective in trace'
    exit 0
}
reference_sse=${reference_trace##*\|sse=}
metal_sse=${trace##*\|sse=}
test "${metal_sse%%\|*}" = "${reference_sse%%\|*}" || {
    printf '\n%s\n' 'not ok 1 - Metal and CPU soft-bin FP64 objectives differ'
    printf '%s\n' "$reference_trace" "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal soft bins preserve the CPU objective and SIXEL'
exit 0
