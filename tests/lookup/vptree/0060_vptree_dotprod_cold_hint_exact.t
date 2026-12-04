#!/bin/sh
# Cold hinted byte queries traverse DotProd and match exhaustive distances.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=auto SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0039_ordered_exact vptree-dotprod-hint 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP AArch64 DotProd is unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' \
        'not ok 1 - cold hinted VP-tree indexes differ from exhaustive search'
    exit 0
}

# Require multiple rounds for the distant hint and a scan for the tied hint.
scan='libsixel[lookup_cpu]: policy=vptree kernel=dotprod-hint'
case "${trace}" in
    *vptree-hint-case=restart*"${scan}"*"${scan}"*vptree-hint-case=tie*"${scan}"*)
        true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' \
        'not ok 1 - cold hints did not execute the expected DotProd scans'
    exit 0
}

printf '\n%s\n' 'ok 1 - cold hinted DotProd scans match exhaustive search'
exit 0
