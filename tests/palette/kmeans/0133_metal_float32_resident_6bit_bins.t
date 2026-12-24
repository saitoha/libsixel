#!/bin/sh
# Check compacted 6-bit hard bins on the resident Metal K-means path.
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
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.float32 -Gforce -Fnone -p16 -dnone \
    --lookup-policy=6bit -4adaptive-grid:solid=off -5hard \
    -Qkmeans:backend=gpu:inittype=pca:binbits=6:iter=6 -_none -aoff -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - FP32 encoding failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMF32RES1|'*'|bins=1588|'*'|submissions=1|'*'|published=1|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Missing expected Metal FP32 palette trace'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal resident FP32 K-means compacts the expected 6-bit bins'
exit 0
