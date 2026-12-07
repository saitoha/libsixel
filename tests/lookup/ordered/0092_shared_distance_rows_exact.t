#!/bin/sh
# Verify shared distance order, duplicate ties and bounded SIMD tail stores.
set -eux

echo '1..1'
set -v

trace=$(set +xv; SIXEL_SIMD_LEVEL=auto SIXEL_TRACE_TOPIC=lookup_prepare \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0039_ordered_exact distance-rows 2>&1) || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - shared distance keys differ from the oracle'
    exit 0
}
case "${trace}" in
    *'dotprod-available=1'*'distance-row kernel=scalar'*'distance-row kernel=dotprod'*) true ;;
    *'dotprod-available=0'*'distance-row kernel=scalar'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - shared distance rows missed the expected kernel'
    exit 0
}

printf '\n%s\n' 'ok 1 - shared distance rows match the exact key order'
exit 0
