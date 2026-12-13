#!/bin/sh
# Policy: docs/encoder/palette-application/lookup-policy/fhedt.md
set -eux
echo '1..1'
set -v

status=0
trace=$(${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    none/metal_rgbf32_playback_delta reject-fhedt-weights 2>&1) || status=$?
test "$status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal playback is unavailable'
    exit 0
}
test "$status" -eq 0 || {
    printf '%s\n' "$trace" >&2
    printf '\n%s\n' 'not ok 1 - forced FHEDT must fail before output'
    exit 0
}
case "$trace" in
    *'forced Metal FP32 Delta FHEDT requires resolution=64'*) ;;
    *)
        printf '%s\n' "$trace" >&2
        printf '\n%s\n' 'not ok 1 - expected a specific FHEDT diagnostic'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - forced Metal Delta rejects unsupported FHEDT weights'
exit 0
