#!/bin/sh
# Verify the selected exhaustive RGB8 kernel, including odd palettes and tails.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=i8mm SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-tail i8mm 2>&1) || status=$?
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
    *'kernel=i8mm pixels=6 colors=256'*'kernel=i8mm pixels=7 colors=256'*'kernel=i8mm pixels=6 colors=255'*'kernel=i8mm pixels=7 colors=255'*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - exhaustive lookup missed I8MM'
    exit 0
}

SIXEL_SIMD_LEVEL=i8mm ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0035_blockcull_exact none-byte || {
    printf '\n%s\n' 'not ok 1 - I8MM exhaustive indexes differ'
    exit 0
}

printf '\n%s\n' 'ok 1 - I8MM exhaustive lookup is exact'
exit 0
