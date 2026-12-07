#!/bin/sh
set -eux
test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    echo '1..0 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    echo '1..0 # SKIP Metal device is unavailable'
    exit 0
}
echo '1..1'
set -v
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.float32 -Gforce -Fward:O2:L2 -p16 \
    --lookup-policy=6bit -dnone -4adaptive-grid:solid=off -5hard \
    -Qkmeans:backend=gpu:inittype=pca:binbits=5:iter=6 -_none -aoff -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - FP32 Ward encoding failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *'|status=0|submissions=1|waits=1|intermediate_readbacks=0|'*'|published=1'*\
'LSXKMF32WARD1|oversplit=32|initial=32|merges=16|target=16|'*'|refine_iterations=2'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - FP32 Ward did not merge and refine in one command'
    printf '# %s\n' "$trace"
    exit 0
}
printf '\n%s\n' 'ok 1 - FP32 K-means publishes the resident Ward result'
exit 0
