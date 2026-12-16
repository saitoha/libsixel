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
# Metal diffuses in four phases, so its pixels differ from the CPU. The tile
# search still has to feed back the register that the table search selects.
table=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G force -W lab-d65 \
    -d fs --lookup-policy=ordered -p 64 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || table=
tile=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G force -W lab-d65 \
    -d fs --lookup-policy=blockcull -p 64 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || tile=
(set +xv; test -n "$table" && test "$table" = "$tile") || {
    printf '\n%s\n' 'not ok 1 - Metal blockcull diffuses differently from ordered'
    exit 0
}
printf '\n%s\n' 'ok 1 - Metal tile and table lookup agree during diffusion'
exit 0
