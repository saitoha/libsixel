#!/bin/sh
# Policy: docs/encoder/palette-application/lookup-policy/README.md
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    echo '1..0 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    echo '1..0 # SKIP requires Metal'
    exit 0
}
echo '1..1'
set -v
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
# Plain mapping has no feedback, so Metal must select the CPU register for
# every pixel. The opponent axes have a declared range above one.
cpu=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G off -W lab-d65 \
    -d none --lookup-policy=mahalanobis -p 64 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || cpu=
gpu=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G force -W lab-d65 \
    -d none --lookup-policy=mahalanobis -p 64 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || gpu=
(set +xv; test -n "$cpu" && test "$cpu" = "$gpu") || {
    printf '\n%s\n' 'not ok 1 - Metal mahalanobis differs from the CPU in lab-d65'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal mahalanobis keeps the CPU metric in lab-d65'
exit 0
