#!/bin/sh
# Policy: docs/encoder/palette-application/working-colorspace/README.md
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
# This RGBA PNG has one fully transparent pixel and one opaque pixel.
rc=0
stream=$(${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -L builtin! \
    -G force -W oklab -d fs \
    "${TOP_SRCDIR}/tests/data/inputs/formats/snake-png-rgba16-alpha.png") || rc=$?
test "$rc" -ne 0 || {
    printf '\n%s\n' 'not ok 1 - forced transparent request was accepted'
    exit 0
}
test -z "$stream" || {
    printf '\n%s\n' 'not ok 1 - forced transparent rejection wrote output'
    exit 0
}
printf '\n%s\n' 'ok 1 - forced transparent rejection precedes DCS'
exit 0
