#!/bin/sh
# Verify the selected exhaustive RGB8 kernel, including odd palettes and tails.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=scalar SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-tail scalar 2>&1) || status=$?
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - scalar tail indexes or output guards differ'
    exit 0
}
case "${trace}" in
    *'policy=none kernel=scalar'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - exhaustive lookup missed scalar'
    exit 0
}

SIXEL_SIMD_LEVEL=scalar ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-byte || {
    printf '\n%s\n' 'not ok 1 - scalar exhaustive indexes differ'
    exit 0
}

printf '\n%s\n' 'ok 1 - scalar exhaustive lookup is exact'
exit 0
