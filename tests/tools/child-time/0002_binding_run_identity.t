#!/bin/sh
# Policy: docs/misc/platforms/cosmopolitan.md
# Coverage: COSMO-05
# Policy: docs/testing/guide.md
# Policy: docs/build/test-harness.md
set -eux
echo '1..1'
set -v

test -n "${SIXEL_TEST_CHILD_TIME-}" &&
    test -z "${SIXEL_RUNTIME-}" &&
    test "${CROSS_COMPILING-}" != yes || {
    printf '\n%s\n' 'ok 1 # SKIP a native child-time executor is required'
    exit 0
}

MESON_BUILD_ROOT=$PWD
export MESON_BUILD_ROOT
unset MESON_TEST_RUN_ID
export MESON_TEST_RUN_ID

# Replacing the substitution shell leaves the test shell as the invoker for
# both measured siblings. The final child must retain the explicit override.
set -- "$$" "$$" explicit-run
while test "$#" -ne 0; do
    expected=$1
    shift
    test "$expected" != explicit-run || MESON_TEST_RUN_ID=$expected
    retries=1
    while :; do
        status=0
        # The measured shell expands the inherited environment variable.
        # shellcheck disable=SC2016
        output=$(exec "${SIXEL_TEST_CHILD_TIME}" --record-child-time \
            binding-run-identity 5 -- /bin/sh -c \
            'printf "%s\n" "${MESON_TEST_RUN_ID-missing}"' </dev/null 2>&1) ||
            status=$?
        case "$status:$output" in
            0:*) break ;;
            125:*'child-time unsupported'*)
                printf '\n%s\n' 'ok 1 # SKIP complete-command timing is unavailable'
                exit 0 ;;
            124:*' ms 124 1 binding-run-identity')
                test "$retries" -gt 0 || {
                    printf '%s\n' "$output" >&2
                    printf '\n%s\n' 'not ok 1 - measured child timed out after retry'
                    exit 0
                }
                printf '# child-time probe timed out for %s, retrying\n' "$expected" >&2
                retries=$((retries - 1))
                continue ;;
        esac
        printf '%s\n' "$output" >&2
        printf '\n%s\n' 'not ok 1 - measured child failed'
        exit 0
    done
    test "${output%%'
'*}" = "$expected" || {
        printf 'expected parent identity %s, got %s\n' "$expected" "$output" >&2
        printf '\n%s\n' 'not ok 1 - measured siblings share binding run identity'
        exit 0
    }
done
printf '\n%s\n' 'ok 1 - measured siblings share binding run identity'
exit 0
