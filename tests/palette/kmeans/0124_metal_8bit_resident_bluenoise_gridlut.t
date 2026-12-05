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
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -.8bit -Gforce -Fnone -p16 \
    --lookup-policy=gridlut -dbluenoise -4adaptive-grid:solid=off -5hard \
    -Qkmeans:backend=gpu:inittype=pca:binbits=5:iter=6 -_reversible \
    -aoff -o /dev/null "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - 8bit K-means encoding failed'
    printf '# %s\n' "$trace"
    exit 0
}
case "$trace" in
    *'LSXMETALRECORD1|precision=8bit|dither=bluenoise|lookup=gridlut'*'LSXMETALRESIDENT1|output=indexed|'*'|submissions=1|completion_waits=1|intermediate_readbacks=0'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - 8bit blue-noise grid lookup was not resident'
    printf '# %s\n' "$trace"
    exit 0
}
printf '\n%s\n' 'ok 1 - 8bit blue-noise grid lookup uses the K-means command'
exit 0
