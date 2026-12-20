#!/bin/sh
# Policy: docs/encoder/palette-application/working-colorspace/README.md
set -eux

test "${HAVE_IMG2SIXEL-}" = 1 && test "${HAVE_METAL-}" = 1 || {
    echo '1..0 # SKIP requires img2sixel and Metal'
    exit 0
}
probe_status=0
${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" gpu-kmeans/resident-available || probe_status=$?
test "$probe_status" -ne 77 || {
    echo '1..0 # SKIP requires Metal'
    exit 0
}
echo '1..1'
set -v
test "$probe_status" -eq 0 || {
    printf '\n%s\n' 'not ok 1 - Metal availability probe failed'
    exit 0
}
trace=$(set +xv; SIXEL_TRACE_TOPIC=gpu_contract SIXEL_THREADS=2 \
    ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" \
    --threading-policy=greedy:global_budget=2 \
    -G offload -W lab-d65 --lookup-policy=none \
    -d fs:perturb=0.5:perturb_seed=7 -p 16 -o /dev/null \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png" 2>&1) || {
    printf '\n%s\n' 'not ok 1 - lab-d65 FS perturbation ran Metal'
    exit 0
}
case "$trace" in
    *'|workspace=lab-d65|'*) ;;
    *)
        printf '\n%s\n' 'not ok 1 - lab-d65 FS perturbation ran Metal'
        exit 0
        ;;
esac
printf '\n%s\n' 'ok 1 - lab-d65 FS perturbation ran Metal'
exit 0
