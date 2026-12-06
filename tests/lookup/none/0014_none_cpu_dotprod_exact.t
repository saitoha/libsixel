#!/bin/sh
# Verify the selected exhaustive RGB8 kernel, including odd palettes and tails.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=dotprod SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-tail dotprod 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP AArch64 DotProd is unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - DotProd tail indexes or output guards differ'
    exit 0
}
case "${trace}" in
    *'kernel=dotprod pixels=6 colors=256'*'kernel=dotprod pixels=7 colors=256'*'kernel=dotprod pixels=6 colors=255'*'kernel=dotprod pixels=7 colors=255'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - exhaustive lookup missed DotProd'
    exit 0
}

SIXEL_SIMD_LEVEL=dotprod ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-byte || {
    printf '\n%s\n' 'not ok 1 - DotProd exhaustive indexes differ'
    exit 0
}

printf '\n%s\n' 'ok 1 - DotProd exhaustive lookup is exact'
exit 0
