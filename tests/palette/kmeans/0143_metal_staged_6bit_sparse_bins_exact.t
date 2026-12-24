#!/bin/sh
# Compare staged 6-bit sparse Metal binning with the CPU reference.
set -eux
echo '1..1'
set -v
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    printf '\n%s\n' 'ok 1 # SKIP requires img2sixel and Metal'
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
set -- -.float32 -Goffload -Wsrgb -Xsrgb -Fnone -p64 -dnone \
    --lookup-policy=none -w257 -h255 -rnearest -4full-frame -5hard \
    -Qkmeans:backend=gpu:mapping=uniform:inittype=pca:binbits=6:iter=2 \
    -_none -aoff "${TOP_SRCDIR}/tests/data/inputs/snake_64.png"
set +x
reference=$(SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" 2>/dev/null) || {
    printf '\n%s\n' 'not ok 1 - CPU stage reference failed'
    exit 0
}
metal=$(SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" "$@" 2>/dev/null) || {
    printf '\n%s\n' 'not ok 1 - Metal stage encode failed'
    exit 0
}
test -n "$metal" && test "$metal" = "$reference" || {
    printf '\n%s\n' 'not ok 1 - staged Metal output differs from CPU stages'
    exit 0
}
set -x
reference_trace=$(set +xv; SIXEL_TRACE_TOPIC=kmeans_backend \
    SIXEL_KMEANS_GPU_PROFILE=cpu-stages \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - CPU stage trace failed'
    printf '%s\n' "$reference_trace" >&2
    exit 0
}
trace=$(set +xv; SIXEL_TRACE_TOPIC=kmeans_backend SIXEL_KMEANS_GPU_PROFILE='' \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -o /dev/null "$@" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - Metal stage trace failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMBINMETAL1|'*'|bits=6|layout=sparse|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - no staged sparse Metal histogram was used'
    printf '%s\n' "$trace" >&2
    exit 0
}
# Compare the complete FP64 objective strings without numeric conversion.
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
    printf '\n%s\n' 'not ok 1 - staged Metal FP64 objective differs from CPU'
    printf '%s\n' "$reference_trace" "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - sparse 6-bit Metal bins preserve CPU SSE and SIXEL'
exit 0
