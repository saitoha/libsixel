#!/bin/sh
# Verify Metal byte weight resolves the automatic lookup to certlut.
# Policy: docs/encoder/output/delta-encoding.md

set -eux

echo "1..1"
set -v

status=0
trace=$(set +xv; SIXEL_TRACE_TOPIC=palette_resident \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    "delta/comparison/0084_byte_weight" auto-lookup metal \
    2>&1 >/dev/null) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' "ok 1 # SKIP Metal device unavailable"
    exit 0
}
test "${status}" -eq 0 || {
    printf '\n%s\n' "not ok 1 - Metal byte weight resolves the automatic lookup to certlut"
    printf '# %s\n' "${trace}"
    exit 0
}
# The runner checks 8bit. The trace names the lookup of a native space.
case "${trace}" in
*"precision=float32|dither=cost|lookup=certlut"*)
    ;;
*)
    printf '\n%s\n' "not ok 1 - Metal byte weight resolves the automatic lookup to certlut"
    exit 0
    ;;
esac

printf '\n%s\n' "ok 1 - Metal byte weight resolves the automatic lookup to certlut"
exit 0
