#!/bin/sh
# Exercise the hosted runner retry policy with isolated API fixtures.
# JSON fixtures are exported as data for the mock API.
# shellcheck disable=SC2089,SC2090

set -eux
echo '1..1'
set -v

{ command -v bash && command -v jq; } >/dev/null 2>&1 || {
    echo 'ok 1 # SKIP Bash and jq are required by this CI policy'
    exit 0
}

launcher=$1/.github/scripts/retry-ci-infrastructure.sh
fixture=$(mktemp -d "${TMPDIR:-/tmp}/sixel-ci-retry-XXXXXX")
trap 'rm -rf "$fixture"' EXIT HUP INT TERM
cat > "$fixture/gh" <<'MOCK'
#!/bin/sh
test "$1" = api || exit 90
shift
case "$1" in
    --method)
        test "$2" = POST && test "$3" = --silent || exit 91
        printf '%s\n' "$4" >> "$RETRY_LOG"
        ;;
    --paginate)
        test "$2" = --slurp || exit 92
        case "$3" in
            */attempts/1/jobs*) printf '%s\n' "$MOCK_JOBS" ;;
            */check-runs/1/*|*/check-runs/5/*)
                echo '[[{"annotation_level":"failure","path":".github","message":"The hosted runner lost communication with the server. Check the host."}]]'
                ;;
            */check-runs/3/*)
                echo '[[{"annotation_level":"failure","path":".github","message":"The job was not acquired by Runner of type hosted even after multiple attempts"}]]'
                ;;
            */check-runs/2/*)
                echo '[[{"annotation_level":"failure","path":"src/planner-feedback.c","message":"The hosted runner lost communication with the server."}]]'
                ;;
            *) exit 93 ;;
        esac
        ;;
    */branches/develop) printf '%s\n' "$MOCK_HEAD" ;;
    */actions/runs/10)
        if test "$#" -eq 3 && test "$3" = .conclusion; then
            printf '%s\n' "$MOCK_CONCLUSION"
        else
            printf '{"head_repository":{"full_name":"owner/repo"},"head_sha":"sha","head_branch":"develop","path":".github/workflows/ci.yml","event":"push","status":"completed","run_attempt":%s,"conclusion":"%s"}\n' "$MOCK_ATTEMPT" "$MOCK_CONCLUSION"
        fi
        ;;
    *) exit 94 ;;
esac
MOCK
chmod +x "$fixture/gh"

PATH="$fixture:$PATH"
GITHUB_REPOSITORY=owner/repo
RUN_ID=10
RUN_SHA=sha
RETRY_LOG=$fixture/retries
export PATH GITHUB_REPOSITORY RUN_ID RUN_SHA RETRY_LOG

for scenario in disconnect batch capacity mixed_cancel source stale manual incomplete; do
    MOCK_HEAD=sha
    MOCK_ATTEMPT=1
    MOCK_CONCLUSION=failure
    expected=
    expected_status=0
    case "$scenario" in
        disconnect)
            MOCK_JOBS='[{"total_count":2,"jobs":[{"id":1,"conclusion":"failure"},{"id":2,"conclusion":"failure"}]}]'
            expected=repos/owner/repo/actions/jobs/1/rerun
            ;;
        batch)
            MOCK_JOBS='[{"total_count":2,"jobs":[{"id":1,"conclusion":"failure"},{"id":5,"conclusion":"failure"}]}]'
            expected=repos/owner/repo/actions/runs/10/rerun-failed-jobs
            ;;
        capacity)
            MOCK_CONCLUSION=cancelled
            MOCK_JOBS='[{"total_count":1,"jobs":[{"id":3,"conclusion":"cancelled","runner_name":"","steps":[]}]}]'
            expected=repos/owner/repo/actions/jobs/3/rerun
            ;;
        mixed_cancel)
            MOCK_CONCLUSION=cancelled
            MOCK_JOBS='[{"total_count":2,"jobs":[{"id":3,"conclusion":"cancelled","runner_name":"","steps":[]},{"id":4,"conclusion":"cancelled","runner_name":"assigned","steps":[{}]}]}]'
            ;;
        source)
            MOCK_JOBS='[{"total_count":1,"jobs":[{"id":2,"conclusion":"failure"}]}]'
            ;;
        stale) MOCK_HEAD=newer ;;
        manual) MOCK_ATTEMPT=2 ;;
        incomplete)
            MOCK_JOBS='[{"total_count":2,"jobs":[{"id":1,"conclusion":"failure"}]}]'
            expected_status=1
            ;;
    esac
    export MOCK_HEAD MOCK_ATTEMPT MOCK_CONCLUSION MOCK_JOBS
    : > "$RETRY_LOG"
    observed_status=0
    bash "$launcher" >&2 || observed_status=$?
    test "$observed_status" -eq "$expected_status" &&
        test "$(cat "$RETRY_LOG")" = "$expected" || {
        echo "not ok 1 - unsafe infrastructure retry decision for $scenario"
        exit 0
    }
done
echo 'ok 1 - CI retries confirmed runner failures once on the current develop SHA'
exit 0
