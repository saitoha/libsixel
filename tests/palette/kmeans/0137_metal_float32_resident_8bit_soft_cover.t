#!/bin/sh
# Check sparse 8-bit hard bin moments feed resident soft cover.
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
    -Fward -acorners:cover_mode=soft:cover_grow=1 \
    -Qkmeans:backend=gpu:inittype=pca:binbits=8:iter=6:restarts=4:seed=1 -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - FP32 encoding failed'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'LSXKMF32RES1|'*'|bins=3477|'*'|submissions=1|'*'|colors=1'[7-9]'|'*'|published=1|'*'|cover_soft=1'*|\
    *'LSXKMF32RES1|'*'|bins=3477|'*'|submissions=1|'*'|colors=2'[0-4]'|'*'|published=1|'*'|cover_soft=1'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - Missing expected Metal FP32 palette trace'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal soft cover grows the resident FP32 palette with 8-bit bins'
exit 0
