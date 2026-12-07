#!/bin/sh
# Compare positional RGB888 indexes with scalar and require eligible SIMD scans.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=auto SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/none/0016_positional_batch bluenoise 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP DotProd and I8MM are unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - bluenoise color indexes differ from scalar'
    exit 0
}

dotprod='policy=none kernel=dotprod pixels=6 colors=256'
i8mm='policy=none kernel=i8mm pixels=6 colors=256'
case "${trace}" in
    *'positional-simd=both'*"${dotprod}"*"${i8mm}"*) true ;;
    *'positional-simd=dotprod'*"${dotprod}"*) true ;;
    *'positional-simd=i8mm'*"${i8mm}"*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - bluenoise missed the expected SIMD batch'
    exit 0
}

case "${trace}" in
    *'positional-mask=begin'*'policy=none kernel='*) false ;;
    *'positional-mask=begin'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - transparent rows must retain point lookup'
    exit 0
}

printf '\n%s\n' 'ok 1 - bluenoise SIMD batches match scalar'
exit 0
