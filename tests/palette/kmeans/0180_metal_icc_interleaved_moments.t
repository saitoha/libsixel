#!/bin/sh
# Verify bounded Metal windows and CPU-exact moments for interleaved colors.
# Policy: docs/encoder/palette-construction/gpu-kmeans.md
set -eux
echo '1..1'
set -v
run_status=0
trace=$(SIXEL_TRACE_TOPIC=kmeans_backend ${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    gpu-kmeans/icc-soft-moments interleaved 2>&1) || run_status=$?
test "$run_status" -ne 77 || {
    printf '\n%s\n' 'ok 1 # SKIP Metal device is unavailable'
    exit 0
}
test "$run_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - interleaved ICC moments or CPU slots differ'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'|bits=7|records=135541|batches=5|replayed_bins=0|'*'|bits=8|records=135541|batches=5|replayed_bins=0|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected five Metal windows per bin depth'
    printf '%s\n' "$trace" >&2
    exit 0
}
case "$trace" in
    *'|hash_batches=1|'*'|hash_batches=1|'*) true ;;
    *) false ;;
esac || {
    printf '\n%s\n' 'not ok 1 - expected one hash window per bin depth'
    printf '%s\n' "$trace" >&2
    exit 0
}
printf '\n%s\n' 'ok 1 - merged and hashed ICC windows match CPU moments and slots'
exit 0
