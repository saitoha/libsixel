#!/bin/sh
# Policy: docs/encoder/execution-map/README.md
# Verify the planner's frame-paced GPU placement from synthetic costs.
set -eux

echo "1..1"
set -v

${SIXEL_RUNTIME-} "${TEST_RUNNER_PATH}" \
    planner/pipeline/0200_planner_feedback_paced || {
    printf '\n%s\n' "not ok 1 - planner paced placement"
    exit 0
}
printf '\n%s\n' "ok 1 - planner paced placement"
exit 0
