#!/bin/sh
# Policy: docs/cli/gpu-policy.md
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
# FP32 sRGB application needs an explicit lookup policy.
rc=0
stream=$(SIXEL_THREADS=4 ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G force \
    --precision-policy=float32 -W srgb -d fs -p 16 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || rc=$?
test "$rc" -ne 0 || {
    printf '\n%s\n' 'not ok 1 - forced FP32 automatic lookup was accepted'
    exit 0
}
test -z "$stream" || {
    printf '\n%s\n' 'not ok 1 - forced FP32 automatic lookup refusal wrote output'
    exit 0
}
printf '\n%s\n' 'ok 1 - forced FP32 automatic lookup refusal precedes DCS'
exit 0
