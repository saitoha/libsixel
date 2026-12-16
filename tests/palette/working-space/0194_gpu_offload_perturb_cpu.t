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
# Metal has fixed Floyd-Steinberg taps. OFFLOAD keeps the CPU for this form.
cpu=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G off -W lab-d65 \
    -d fs:perturb=0.5 -p 16 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || cpu=
gpu=$(set +xv; ${SIXEL_RUNTIME-} "${IMG2SIXEL_PATH}" -G offload -W lab-d65 \
    -d fs:perturb=0.5 -p 16 \
    "${TOP_SRCDIR}/tests/data/inputs/snake_64.png") || gpu=
(set +xv; test -n "$cpu" && test "$cpu" = "$gpu") || {
    printf '\n%s\n' 'not ok 1 - offloaded perturbation differs from the CPU'
    exit 0
}
printf '\n%s\n' 'ok 1 - offload keeps perturbed diffusion on the CPU'
exit 0
