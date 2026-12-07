#!/bin/sh
# Reusing a cell seed preserves exact results across distinct query keys.
set -eux

echo '1..1'
set -v

trace=$(set +xv; SIXEL_TRACE_TOPIC=lookup_seed \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0039_ordered_exact vptree-cell-seed 2>&1) || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - RGB cell seed changed an exact index'
    exit 0
}

seed='libsixel[lookup_seed]: policy=vptree source=rgb-cell'
case "${trace}" in
    *"${seed}"*"${seed}"*"${seed}"*) false ;;
    *vptree-cell-case=0*vptree-cell-case=1*"${seed}"*\
vptree-cell-case=2*"${seed}"*vptree-cell-case=3*) true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - unexpected RGB cell seed use'
    exit 0
}

printf '\n%s\n' 'ok 1 - cell seed preserves exact indexes and memo precedence'
exit 0
