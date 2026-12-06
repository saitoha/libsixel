#!/bin/sh
# I8MM scans two- and three-pixel tails with five surviving candidates.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=i8mm SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact tail i8mm 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP AArch64 I8MM is unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - I8MM tail indexes or output guards differ'
    exit 0
}
case "${trace}" in
    *'kernel=i8mm pixels=6 candidates=5'*'kernel=i8mm pixels=7 candidates=5'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - I8MM missed the expected tail scans'
    exit 0
}

printf '\n%s\n' 'ok 1 - I8MM tails preserve exact indexes and output guards'
exit 0
