#!/bin/sh
# Verify point and hinted DotProd lookup, including palette indexes 254 and 255.
set -eux

echo '1..1'
set -v

status=0
set +x
trace=$(set +v; SIXEL_SIMD_LEVEL=dotprod SIXEL_TRACE_TOPIC=lookup_cpu_point \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-tail dotprod 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP AArch64 DotProd is unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - point indexes differ from exhaustive search'
    exit 0
}
case "${trace}" in
    *'policy=none point=dotprod'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - point lookup missed DotProd'
    exit 0
}

set -x
printf '\n%s\n' 'ok 1 - DotProd point indexes match exhaustive search'
exit 0
