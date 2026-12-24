#!/bin/sh
# Compare CPU moments and slots when only long bin lists use a Metal merge.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
trace=$(SIXEL_TRACE_TOPIC=kmeans_backend ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    gpu-kmeans/icc-soft-moments selective 2>&1) || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - selective ICC moments or CPU slots differ'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'|bits=7|'*'|hash_batches=2|local_sorts='[1-9]*'|bits=8|'*'|hash_batches=2|local_sorts='[1-9]*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected local merges in hashed ICC windows'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - locally merged ICC bins match CPU moments and slots'
exit 0
