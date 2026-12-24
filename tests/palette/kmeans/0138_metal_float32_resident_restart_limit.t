#!/bin/sh
# Check all 32 resident candidates are scored and a later candidate wins.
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
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.float32 -Gforce -p16 -dnone \
    --lookup-policy=6bit -4adaptive-grid:solid=off -5hard -_none \
    -Fnone -aoff -Qkmeans:backend=gpu:inittype=pca:binbits=8:iter=2:restarts=32:seed=1 -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - FP32 encoding failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMF32RES1|'*'|submissions=1|'*'|published=1|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Missing expected Metal FP32 palette trace'
    printf '%s\n' "$trace" >&2
    exit 0
}
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/restart-trace <<EOF || {
$trace
EOF
    printf '\n%s\n' 'not ok 1 - the winning restart did not improve weighted SSE'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal publishes the winning FP32 candidate after 32 restarts'
exit 0
