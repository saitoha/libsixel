#!/bin/sh
# Verify dependent RGB888 queries keep their scalar results in scan order.
set -eux

echo '1..1'
set -v

status=0
set +x
trace=$(set +v; SIXEL_SIMD_LEVEL=auto SIXEL_TRACE_TOPIC=lookup_cpu_point \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/none/0016_positional_batch lso2 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP AArch64 DotProd is unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - lso2 DotProd indexes differ from scalar'
    exit 0
}

dotprod='policy=none point=dotprod'
scalar='policy=none point=scalar'
case "${trace}" in
    *'point-opaque cap=scalar'*"${scalar}"*'point-opaque cap=dotprod'*"${dotprod}"*'point-masked cap=dotprod'*"${dotprod}"*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - lso2 missed the expected point kernels'
    exit 0
}

set -x
printf '\n%s\n' 'ok 1 - lso2 DotProd preserves scalar point indexes'
exit 0
