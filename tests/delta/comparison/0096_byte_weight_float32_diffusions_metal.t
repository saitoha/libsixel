#!/bin/sh
# Verify Metal float32 byte weight serves every error diffusion.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" float32-diffusions metal \
    2>&1 >/dev/null) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' "ok 1 # SKIP Metal device unavailable"
    exit 0
}
test "${status}" -eq 0 || {
    printf '\n%s\n' "not ok 1 - Metal float32 byte weight serves every error diffusion"
    printf '# %s\n' "${trace}"
    exit 0
}
# The CPU would pass the size check too. Require the Metal kernel.
case "${trace}" in
*"precision=float32|dither=cost"*)
    ;;
*)
    printf '\n%s\n' "not ok 1 - Metal float32 byte weight serves every error diffusion"
    exit 0
    ;;
esac

printf '\n%s\n' "ok 1 - Metal float32 byte weight serves every error diffusion"
exit 0
