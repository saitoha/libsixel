#!/usr/bin/env bash
# Request at most one retry from trusted GitHub job metadata.

set -euo pipefail

actions_api="repos/$GITHUB_REPOSITORY/actions"
run_api="$actions_api/runs/$RUN_ID"

current_run() {
  local run head_sha
  run=$(gh api "$run_api") || return 2
  head_sha=$(gh api "repos/$GITHUB_REPOSITORY/branches/develop" --jq .commit.sha) || return 2
  test "$head_sha" = "$RUN_SHA" || return 1
  jq -e --arg sha "$RUN_SHA" --arg repo "$GITHUB_REPOSITORY" '
    .head_repository.full_name == $repo and .head_sha == $sha and .head_branch == "develop" and .event == "push"
    and .path == ".github/workflows/ci.yml" and .run_attempt == 1
    and .status == "completed"
    and (.conclusion == "failure" or .conclusion == "cancelled")
  ' <<< "$run" >/dev/null
}

# Protect against stale completion events, manual retries and branch updates.
if current_run; then
  :
else
  result=$?
  if test "$result" -eq 1; then exit 0; fi
  exit "$result"
fi

# Smaller pages avoid large responses from runs with hundreds of jobs.
jobs=$(gh api --paginate --slurp "$run_api/attempts/1/jobs?per_page=25")
complete=$(jq -r '([.[].jobs[].id] | unique | length) == .[0].total_count' <<< "$jobs")
if test "$complete" != true; then
  echo "::error::Incomplete job inventory for CI run $RUN_ID."
  exit 1
fi
candidates=$(jq -c '
  .[].jobs[] | select(
    .conclusion == "failure" or
    (.conclusion == "cancelled" and (.runner_id // 0) == 0
      and (.runner_name // "") == "" and (.steps | length) == 0)
  )' <<< "$jobs")
retry_jobs=()
if test -n "$candidates"; then
  while IFS= read -r job; do
    job_id=$(jq -r '.id' <<< "$job")
    conclusion=$(jq -r '.conclusion' <<< "$job")
    annotations=$(gh api --paginate --slurp \
      "repos/$GITHUB_REPOSITORY/check-runs/$job_id/annotations?per_page=100")
    eligible=$(jq -r --arg conclusion "$conclusion" '
      any(.[][]; .annotation_level == "failure" and .path == ".github"
        and (if $conclusion == "cancelled" then
          .message == "The job was not acquired by Runner of type hosted even after multiple attempts"
        else
          (.message | test("^The hosted runner lost communication with the server[.]([[:space:]]|$)"))
        end))
    ' <<< "$annotations")
    if test "$eligible" = true; then retry_jobs+=("$job_id"); fi
  done <<< "$candidates"
fi

case ${#retry_jobs[@]} in
  0)
    echo "No jobs with confirmed hosted runner failures."
    exit 0
    ;;
  1)
    # Do not revive a cancelled run with other unsuccessful jobs. The API
    # does not identify user cancellation separately from provider failures.
    run_conclusion=$(gh api "$run_api" --jq .conclusion)
    unfinished=$(jq '[.[].jobs[] | select(.conclusion != "success" and .conclusion != "skipped")] | length' <<< "$jobs")
    if test "$run_conclusion" = cancelled && test "$unfinished" -ne 1; then
      echo "Cancelled CI run $RUN_ID has other unsuccessful jobs; leaving it cancelled."
      exit 0
    fi
    rerun_api="$actions_api/jobs/${retry_jobs[0]}/rerun"
    ;;
  *)
    # GitHub has no selective batch endpoint. Use the failed-jobs endpoint
    # only if it is guaranteed to select precisely our confirmed failures.
    batch=$(jq --argjson count "${#retry_jobs[@]}" '
      ([.[].jobs[] | select(.conclusion == "failure")] | length) == $count
      and all(.[].jobs[]; .conclusion == "failure" or .conclusion == "success" or .conclusion == "skipped")
    ' <<< "$jobs")
    if test "$batch" != true; then
      echo "::warning::CI run $RUN_ID has no safe batch retry."
      exit 0
    fi
    rerun_api="$run_api/rerun-failed-jobs"
    ;;
esac

# Confirm the run is still eligible immediately before the only write.
if current_run; then
  gh api --method POST --silent "$rerun_api"
  echo "Requested an infrastructure retry for CI jobs: ${retry_jobs[*]}"
else
  result=$?
  if test "$result" -eq 1; then exit 0; fi
  exit "$result"
fi
