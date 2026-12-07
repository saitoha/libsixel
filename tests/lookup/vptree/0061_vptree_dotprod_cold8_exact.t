#!/bin/sh
# Eight cold RGB888 keys traverse DotProd and match exhaustive lookup.
set -eux

echo '1..1'
set -v

status=0
trace=$(set +xv; SIXEL_SIMD_LEVEL=dotprod SIXEL_TRACE_TOPIC=lookup_cpu \
    ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    lookup/0039_ordered_exact vptree-cold8 dotprod 2>&1) || status=$?
test "${status}" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP AArch64 DotProd is unavailable'
    exit 0
}
test "${status}" -eq 0 || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' \
        'not ok 1 - DotProd cold8 indexes differ from exhaustive lookup'
    exit 0
}

# Each cold pass must run exactly one SIMD batch and each replay none.
batch='libsixel[lookup_cpu]: policy=vptree kernel=dotprod-cold8'
other='kernel=i8mm-cold8'
case "${trace}" in
    *"${other}"*|*"${batch}"*"${batch}"*"${batch}"*)
        false ;;
    *vptree-cold8-case=255/0*"${batch}"*vptree-cold8-case=255/1*\
vptree-cold8-case=256/0*"${batch}"*vptree-cold8-case=256/1*)
        true ;;
    *) false ;;
esac || {
    printf '%s\n' "${trace}" >&2
    printf '\n%s\n' 'not ok 1 - expected DotProd cold8 batches did not run'
    exit 0
}

printf '\n%s\n' 'ok 1 - DotProd cold8 batches match exhaustive lookup'
exit 0
