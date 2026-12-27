#!/bin/sh
# Run one stage of checks in deterministic order and present concise plain logs.

set -eu
source_files_helper=$(CDPATH='' cd -- "${0%/*}" && pwd -P)/list-source-files.sh

# Keep direct source-only invocations compatible. Workers receive the same
# stage explicitly, so the two targets can run independently in one tree.
stage=staticcheck
case ${1:-} in
    staticcheck|buildcheck) stage=$1; shift ;;
esac

src_root=${1:-}
build_root=${2:-}
# Configuration can predate installation of the CI tools. Keep explicit
# selections, but let an empty probe use the worker's current PATH.
actionlint_bin=${3:-actionlint}
shellcheck_driver=${4:-$src_root/tests/_static/sh/shellcheck.sh}
shellcheck_bin=${5:-shellcheck}
codespell_bin=${6:-codespell}
python_bin=${7:-}
have_tree_sitter_c=${8:-auto}

test -n "$src_root" || {
    echo "Usage: $0 [staticcheck|buildcheck] <src_root> <build_root> <actionlint> <shellcheck_driver> <shellcheck> <codespell> <python> [have_tree_sitter_c]" >&2
    exit 2
}

test -n "$build_root" || build_root="$src_root"
PATH="$build_root/tools/compare:$src_root/build-aux/compare:$PATH"
export PATH

# Workers share only immutable inventory and uniquely numbered result paths.
# The parent alone owns cleanup, after Make has reaped every worker.
tmpdir=${9:-}
worker_index=${10:-}
if test -z "$tmpdir"; then
    # Keep every child tool's scratch files inside the source tree. A sibling
    # of tests/ avoids races with recursive source scans while jobs clean up.
    mkdir -p "$src_root/.staticcheck-tmp"
    tmpdir=$(mktemp -d "$src_root/.staticcheck-tmp/suite-XXXXXX")
    TMPDIR=$tmpdir
    TMP=$tmpdir
    TEMP=$tmpdir
    export TMPDIR TMP TEMP
    # shellcheck disable=SC2329
    cleanup_suite() {
        # The foreground scheduler reaps workers before this trap runs.
        rm -rf "$tmpdir"
    }
    trap cleanup_suite EXIT
    trap 'exit 1' HUP INT TERM
fi

TOP_SRCDIR=${TOP_SRCDIR:-$src_root}
TOP_BUILDDIR=${TOP_BUILDDIR:-$build_root}
ARTIFACT_ROOT=${ARTIFACT_ROOT:-$build_root/tests/_artifacts}
export TOP_SRCDIR TOP_BUILDDIR ARTIFACT_ROOT

# Source-only TAP contracts retain ordinary test-harness coverage. Discover
# their stable roles once; the registrations below require exactly one owner.
if test -z "$worker_index"; then
    printf '[%s] preparing checks\n' "$stage" >&2
fi
if test -z "$worker_index" && test "$stage" = staticcheck; then
    # Every check sees the same source snapshot; enumerate the large test tree
    # once rather than repeating shell traversal for each source-only policy.
    sh "$src_root/tests/_static/sh/list-source-files.sh" "$src_root/tests" \
        > "$tmpdir/test-source-inventory"
    SIXEL_STATICCHECK_INVENTORY_ROOT=$src_root/tests
    SIXEL_STATICCHECK_TEST_INVENTORY=$tmpdir/test-source-inventory
    export SIXEL_STATICCHECK_INVENTORY_ROOT SIXEL_STATICCHECK_TEST_INVENTORY
    sh "$src_root/tests/_static/sh/collect-source-references.sh" \
        "$src_root" "$tmpdir"
    SIXEL_STATICCHECK_REFERENCE_DIR=$tmpdir
    export SIXEL_STATICCHECK_REFERENCE_DIR
fi

run_source_contract() {
    run_case_tap "$1" run_source_contract_test "$1"
}

# shellcheck disable=SC2329
run_source_contract_test() {
    contract_name=$1
    contract_path=$(awk -F "|" -v name="$contract_name" '
        $1 == name { path = $2; count++ }
        END { if (count != 1) exit 1; print path }
    ' "$tmpdir/source-contracts") || {
        echo "1..1"
        echo "not ok 1 - $contract_name requires exactly one Staticcheck owner"
        return 1
    }
    ARTIFACT_LOCAL_DIR="$ARTIFACT_ROOT/$contract_name" \
        TOP_SRCDIR="$TOP_SRCDIR" TOP_BUILDDIR="$TOP_BUILDDIR" \
        sh "$src_root/tests/meson-tap-exitcode-wrapper.sh" "$contract_path"
}

total=${STATICCHECK_TOTAL:-}
if test -z "$worker_index"; then
total=$(awk -v stage="$stage" '
$1 ~ /^(run_case_(tap|plain|skip)|run_source_contract)$/ {
    name=$2
    gsub(/"/, "", name)
    if (index(name, stage "-") == 1) {
        seen[name]=1
    }
}
END {
    count=0
    for (name in seen) {
        count++
    }
    print count + 0
}
' "$0")
fi
index=0
pass_count=0
skip_count=0
fail_count=0

tool_is_available() {
    tool_path=$1
    test -n "$tool_path" || return 1
    test -x "$tool_path" && return 0
    command -v "$tool_path" >/dev/null 2>&1
}

# shellcheck source=tests/_static/sh/tap-case.sh
. "$src_root/tests/_static/sh/tap-case.sh"

run_case_plain_impl() {
    case_name=$1
    shift

    index=$((index + 1))
    log_path="$tmpdir/${index}.plain.log"
    printf '==> [%02d/%02d] %s\n' "$index" "$total" "$case_name"

    if "$@" >"$log_path" 2>&1; then
        # Successful checks report only their verdict. Keep captured stdout,
        # stderr and shell traces available for the failure path below.
        pass_count=$((pass_count + 1))
        printf 'PASS %s\n' "$case_name"
        return 0
    fi

    if test -s "$log_path"; then
        cat "$log_path"
    fi
    fail_count=$((fail_count + 1))
    printf 'FAIL %s\n' "$case_name"
    return 1
}

run_case_skip_impl() {
    case_name=$1
    reason=$2

    index=$((index + 1))
    skip_count=$((skip_count + 1))
    printf '==> [%02d/%02d] %s\n' "$index" "$total" "$case_name"
    printf 'SKIP %s\n' "$case_name"
    printf 'SKIP: %s\n' "$reason"
}

# Registration remains the single source of ordering for both build systems.
# A worker walks these cheap registrations, executes exactly its selected case,
# and exits. No source inventory or preceding check is rerun by the worker.
select_case() {
    # Filter before numbering so an unselected check is never scheduled,
    # counted as a skip, or executed as a side effect of the other stage.
    test "${2%%-*}" = "$stage" || return 0
    case_kind=$1
    shift
    index=$((index + 1))
    if test -z "$worker_index"; then
        printf '%s %s\n' "$index" "$1" >> "$tmpdir/registrations"
        return 0
    fi
    test "$index" = "$worker_index" || return 0
    index=$((index - 1))
    case_status=0
    case "$case_kind" in
        tap)
            # Restore the shared strict TAP dispatcher only in this worker.
            # shellcheck source=tests/_static/sh/tap-case.sh
            . "$src_root/tests/_static/sh/tap-case.sh"
            run_case_tap "$@" || case_status=$?
            ;;
        plain) run_case_plain_impl "$@" || case_status=$? ;;
        skip) run_case_skip_impl "$@" ;;
    esac
    test "$case_status" -eq 0 || exit 1
    test "$skip_count" -eq 0 || exit 77
    exit 0
}

run_case_tap() { select_case tap "$@"; }
run_case_plain() { select_case plain "$@"; }
run_case_skip() { select_case skip "$@"; }

fail_and_exit() {
    exit "$1"
}

# shellcheck disable=SC2329
run_buildcheck_threading_no_threads_compile() {
    cc_bin=${1:-${CC:-cc}}
    config_dir=$tmpdir/threading-no-threads-config
    object_path=$tmpdir/threading.${cc_bin##*/}.no-threads.o

    mkdir -p "$config_dir"
    cp "$build_root/config.h" "$config_dir/config.h"
    cat >> "$config_dir/config.h" <<'EOF'
#undef SIXEL_ENABLE_THREADS
#define SIXEL_ENABLE_THREADS 0
EOF

    "$cc_bin" -DHAVE_CONFIG_H \
        -I"$config_dir" -I"$build_root/include" \
        -I"$src_root" -I"$src_root/src" -I"$src_root/include" \
        -std=c99 -Wall -Wextra -Wpedantic -Werror \
        -c "$src_root/src/threading.c" -o "$object_path"
}

# shellcheck disable=SC2329
run_buildcheck_timeline_logger_no_threads_symbols() {
    cc_bin=${1:-${CC:-cc}}
    config_dir=$tmpdir/timeline-logger-no-threads-config
    object_path=$tmpdir/timeline-logger.${cc_bin##*/}.no-threads.o
    undefined_path=$tmpdir/timeline-logger.no-threads.undefined

    mkdir -p "$config_dir"
    cp "$build_root/config.h" "$config_dir/config.h"
    cat >> "$config_dir/config.h" <<'EOF'
#undef SIXEL_ENABLE_THREADS
#define SIXEL_ENABLE_THREADS 0
EOF

    "$cc_bin" -DHAVE_CONFIG_H \
        -I"$config_dir" -I"$build_root/include" \
        -I"$src_root" -I"$src_root/src" -I"$src_root/include" \
        -std=c99 -Wall -Wextra -Wpedantic -Werror \
        -c "$src_root/src/timeline-logger.c" -o "$object_path"

    nm -u "$object_path" > "$undefined_path"
    awk '
    /sixel_mutex_|sixel_cond_|sixel_thread_/ {
        print
        found = 1
    }
    END {
        exit found ? 1 : 0
    }
    ' "$undefined_path"
}

# shellcheck disable=SC2329
run_buildcheck_threadpool_no_threads_symbols() {
    cc_bin=${1:-${CC:-cc}}
    config_dir=$tmpdir/threadpool-no-threads-config
    object_path=$tmpdir/threadpool.${cc_bin##*/}.no-threads.o
    undefined_path=$tmpdir/threadpool.no-threads.undefined

    mkdir -p "$config_dir"
    cp "$build_root/config.h" "$config_dir/config.h"
    cat >> "$config_dir/config.h" <<'EOF'
#undef SIXEL_ENABLE_THREADS
#define SIXEL_ENABLE_THREADS 0
EOF

    "$cc_bin" -DHAVE_CONFIG_H \
        -I"$config_dir" -I"$build_root/include" \
        -I"$src_root" -I"$src_root/src" -I"$src_root/include" \
        -std=c99 -Wall -Wextra -Wpedantic -Werror \
        -c "$src_root/src/threadpool.c" -o "$object_path"

    nm -u "$object_path" > "$undefined_path"
    awk '
    /sixel_mutex_|sixel_cond_|sixel_thread_/ {
        print
        found = 1
    }
    END {
        exit found ? 1 : 0
    }
    ' "$undefined_path"
}

# shellcheck disable=SC2329
run_buildcheck_threadpool_test_no_threads_compile() {
    cc_bin=${1:-${CC:-cc}}
    config_dir=$tmpdir/threadpool-test-no-threads-config
    object_path=$tmpdir/threadpool-test.${cc_bin##*/}.no-threads.o

    mkdir -p "$config_dir"
    cp "$build_root/config.h" "$config_dir/config.h"
    cat >> "$config_dir/config.h" <<'EOF'
#undef SIXEL_ENABLE_THREADS
#define SIXEL_ENABLE_THREADS 0
EOF

    "$cc_bin" -DHAVE_CONFIG_H -D_POSIX_C_SOURCE=200809L \
        -I"$config_dir" -I"$build_root/include" \
        -I"$src_root" -I"$src_root/tests" \
        -I"$src_root/src" -I"$src_root/include" \
        -std=c99 -Wall -Wextra -Wpedantic -Werror \
        -c "$src_root/tests/platform/threadpool/0001_threadpool_service.c" \
        -o "$object_path"
}

# shellcheck disable=SC2329
run_staticcheck_threadpool_vtbl_boundary() {
    violations=$tmpdir/threadpool-vtbl-boundary.txt

    sh "$source_files_helper" "$src_root/src" "$src_root/tests/platform/threadpool" --name '*.c' --name '*.h' --exec awk '
        function allowed_registry_hook_file(file) {
            return file ~ /\/src\/threadpool\.c$/ ||
                   file ~ /\/src\/threadpool\.h$/ ||
                   file ~ /\/src\/classid-service\.gperf$/ ||
                   file ~ /\/src\/classid-service\.h$/
        }
        /(^|[^A-Za-z0-9_])threadpool_[A-Za-z0-9_]+[ \t]*\(/ {
            print FILENAME ":" FNR ": bare threadpool function name"
        }
        /sixel_threadpool_create_pool[ \t]*\(/ {
            print FILENAME ":" FNR ": threadpool helper bypasses service vtbl"
        }
        /^[ \t]*static[ \t]+.*_vtbl_t[ \t]+const[ \t]+/ &&
                /[A-Za-z_][A-Za-z0-9_]*[ \t]*;/ {
            print FILENAME ":" FNR ": const vtbl declaration " \
                  "triggers MSVC C4132"
        }
        /(^|[^A-Za-z0-9_])(fhedt8_create_pool|fhedtf32_create_pool|scale_create_pool|scale_parallel_worker)[ \t]*\(/ {
            print FILENAME ":" FNR ": threadpool helper lacks sixel prefix"
        }
        /sixel_threadpool_service_get_default[ \t]*\(/ &&
                !allowed_registry_hook_file(FILENAME) {
            print FILENAME ":" FNR ": service getter is registry-only"
        }
        /^[ \t]*#[ \t]*include[ \t]+"threadpool\.h"/ &&
                !allowed_registry_hook_file(FILENAME) {
            print FILENAME ":" FNR ": threadpool.h is registry-only"
        }
        '> "$violations"
    test ! -s "$violations" || {
        cat "$violations"
        return 1
    }
}

run_case_tap "staticcheck-staticcheck-suite-sync" \
    "$src_root/tests/_static/sh/staticcheck-staticcheck-suite-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-tap-dispatch" \
    "$src_root/tests/_static/sh/staticcheck-tap-dispatch.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-suite-workers" \
    "$src_root/tests/_static/sh/staticcheck-suite-workers.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-source-reference-controls" \
    "$src_root/tests/_static/sh/staticcheck-source-reference-controls.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-header-modeline-controls" \
    "$src_root/tests/_static/sh/staticcheck-c-header-modeline-controls.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-source-batch-controls" \
    "$src_root/tests/_static/sh/staticcheck-c-source-batch-controls.sh" \
    "$src_root"

run_case_tap "staticcheck-suboption-image-coverage" \
    "$src_root/tests/_static/sh/staticcheck-suboption-image-coverage.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-shellcheck-cache-controls" \
    "$src_root/tests/_static/sh/staticcheck-shellcheck-cache-controls.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-loader-cms-boundary" \
    "$src_root/tests/_static/sh/staticcheck-loader-cms-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-stb-dll-linkage" \
    sh "$src_root/tests/_static/sh/staticcheck-stb-dll-linkage.sh" \
    "$src_root"

run_case_tap "staticcheck-private-includes" \
    "$src_root/tests/_static/sh/staticcheck-private-includes.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-header-backend-layout" \
    "$src_root/tests/_static/sh/staticcheck-header-backend-layout.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-src-no-direct-getenv" \
    "$src_root/tests/_static/sh/staticcheck-src-no-direct-getenv.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-no-direct-getenv" \
    "$src_root/tests/_static/sh/staticcheck-test-no-direct-getenv.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-ast" \
    "$src_root/tests/_static/sh/staticcheck-c-ast.sh" \
    "$src_root" "$python_bin" "$have_tree_sitter_c" || fail_and_exit $?

run_case_tap "staticcheck-positional-bluenoise-threadsafe-init" \
    sh "$src_root/tests/_static/sh/staticcheck-positional-bluenoise-threadsafe-init.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-preprocessor-portability" \
    sh "$src_root/tests/_static/sh/staticcheck-c-preprocessor-portability.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-c-conditional-operand" \
    sh "$src_root/tests/_static/sh/staticcheck-c-conditional-operand.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-indexed-gpu-fixture-sign-conversion" \
    sh "$src_root/tests/_static/sh/buildcheck-indexed-gpu-fixture-sign-conversion.sh" \
    "$src_root" "$build_root"

run_case_tap "staticcheck-c-octal-escape-boundary" \
    sh "$src_root/tests/_static/sh/staticcheck-c-octal-escape-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-unsigned-literal-suffix" \
    sh "$src_root/tests/_static/sh/staticcheck-c-unsigned-literal-suffix.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-size-format" \
    sh "$src_root/tests/_static/sh/staticcheck-c-size-format.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-output-buffer-storage" \
    sh "$src_root/tests/_static/sh/staticcheck-output-buffer-storage.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-test-skip-branches" \
    sh "$src_root/tests/_static/sh/staticcheck-c-test-skip-branches.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-size-max-header" \
    "$src_root/tests/_static/sh/staticcheck-c-size-max-header.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-identifier-significant-length" \
    "$src_root/tests/_static/sh/staticcheck-c-identifier-significant-length.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-makefile-recipes" \
    "$src_root/tests/_static/sh/staticcheck-makefile-recipes.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-makefile-generated-pairs" \
    "$src_root/tests/_static/sh/staticcheck-makefile-generated-pairs.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-psb-large-fixture-clean-sync" \
    "$src_root/tests/_static/sh/staticcheck-psb-large-fixture-clean-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-src-makefile-dist-sources-sync" \
    "$src_root/tests/_static/sh/staticcheck-src-makefile-dist-sources-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-wic-option-sources" \
    "$src_root/tests/_static/sh/staticcheck-wic-option-sources.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-inc-extra-dist-sync" \
    "$src_root/tests/_static/sh/staticcheck-test-inc-extra-dist-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-meson-palette-sources" \
    "$src_root/tests/_static/sh/staticcheck-meson-palette-sources.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-metal-source-literal-length" \
    "$src_root/tests/_static/sh/staticcheck-metal-source-literal-length.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-webgpu-source-literal-length" \
    "$src_root/tests/_static/sh/buildcheck-webgpu-source-literal-length.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-vulkan-source-literal-length" \
    "$src_root/tests/_static/sh/staticcheck-vulkan-source-literal-length.sh" \
    "$src_root" "$python_bin" "$src_root/tools/embed-shader.py" || fail_and_exit $?

run_case_tap "staticcheck-test-macro-isolation" \
    sh "$src_root/tests/_static/sh/staticcheck-test-macro-isolation.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-amalgamation-static-symbols" \
    "$src_root/tests/_static/sh/staticcheck-amalgamation-static-symbols.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-suboption-registry" \
    "$src_root/tests/_static/sh/staticcheck-suboption-registry.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-kmedoids-suboption-env-sync" \
    "$src_root/tests/_static/sh/staticcheck-kmedoids-suboption-env-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-kcenter-suboption-env-sync" \
    "$src_root/tests/_static/sh/staticcheck-kcenter-suboption-env-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-completion-medoids-tokens" \
    "$src_root/tests/_static/sh/staticcheck-completion-medoids-tokens.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-kmeans-suboption-env-sync" \
    "$src_root/tests/_static/sh/staticcheck-kmeans-suboption-env-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-lookup-suboption-shared-sync" \
    "$src_root/tests/_static/sh/staticcheck-lookup-suboption-shared-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-src-config-first-include" \
    "$src_root/tests/_static/sh/staticcheck-src-config-first-include.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-diffusion-legacy-scan-option" \
    "$src_root/tests/_static/sh/staticcheck-diffusion-legacy-scan-option.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-gd-policy-wrapper-sync" \
    "$src_root/tests/_static/sh/staticcheck-gd-policy-wrapper-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-gd-optional-fallback-profile-sync" \
    "$src_root/tests/_static/sh/staticcheck-gd-optional-fallback-profile-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-runner-dllexport" \
    "$src_root/tests/_static/sh/staticcheck-test-runner-dllexport.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-lookup-backend-exports" \
    "$src_root/tests/_static/sh/staticcheck-lookup-backend-exports.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-markdown-inventory" \
    "$src_root/tests/_static/sh/staticcheck-markdown-inventory.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-style" \
    "$src_root/tests/_static/sh/staticcheck-c-style.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-declarations" \
    "$src_root/tests/_static/sh/staticcheck-c-declarations.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-markdown-wrap" \
    "$src_root/tests/_static/sh/staticcheck-markdown-wrap.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-gpu-naming" \
    "$src_root/tests/_static/sh/staticcheck-gpu-naming.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-public-compat" \
    sh "$src_root/tests/_static/sh/buildcheck-public-compat.sh" \
    "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-public-compat" \
    "$src_root/tests/_static/sh/staticcheck-public-compat.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-6cells-idl-sync" \
    "$src_root/tests/_static/sh/staticcheck-6cells-idl-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-6cells-contract-attrs" \
    "$src_root/tests/_static/sh/staticcheck-6cells-contract-attrs.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-frame-post187-export-guard" \
    "$src_root/tests/_static/sh/staticcheck-frame-post187-export-guard.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-frame-instantiation-boundary" \
    "$src_root/tests/_static/sh/staticcheck-frame-instantiation-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-filter-vtbl-boundary" \
    "$src_root/tests/_static/sh/staticcheck-filter-vtbl-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-output-instantiation-boundary" \
    "$src_root/tests/_static/sh/staticcheck-output-instantiation-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-chunk-component-boundary" \
    "$src_root/tests/_static/sh/staticcheck-chunk-component-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-palette-component-boundary" \
    "$src_root/tests/_static/sh/staticcheck-palette-component-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-chunk-factory-vtbl-guard" \
    "$src_root/tests/_static/sh/staticcheck-chunk-factory-vtbl-guard.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-chunk-source-path-format-guard" \
    "$src_root/tests/_static/sh/staticcheck-chunk-source-path-format-guard.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-frombmp-chunk-view-bind" \
    "$src_root/tests/_static/sh/staticcheck-frombmp-chunk-view-bind.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-deprecated-diagnostic-guard" \
    "$src_root/tests/_static/sh/staticcheck-deprecated-diagnostic-guard.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-lookup-policy-no-backend-includes" \
    "$src_root/tests/_static/sh/staticcheck-lookup-policy-no-backend-includes.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-dither-clamp-precision" \
    "$src_root/tests/_static/sh/staticcheck-dither-clamp-precision.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-factory-classid-registry-sync" \
    "$src_root/tests/_static/sh/staticcheck-factory-classid-registry-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-serviceid-registry-sync" \
    "$src_root/tests/_static/sh/staticcheck-serviceid-registry-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-threadpool-vtbl-boundary" \
    run_staticcheck_threadpool_vtbl_boundary || fail_and_exit $?

run_case_tap "staticcheck-timeline-logging-boundary" \
    "$src_root/tests/_static/sh/staticcheck-timeline-logging-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-dither-policy-no-backend-dispatch" \
    "$src_root/tests/_static/sh/staticcheck-dither-policy-no-backend-dispatch.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-dither-policy-create-analyzer-guard-sync" \
    "$src_root/tests/_static/sh/staticcheck-dither-policy-create-analyzer-guard-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-dither-positional-macro-guarded-locals" \
    "$src_root/tests/_static/sh/staticcheck-dither-positional-macro-guarded-locals.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-dither-policy-warning-compile" \
    "$src_root/tests/_static/sh/buildcheck-dither-policy-warning-compile.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "buildcheck-refresh-spatial-rpc-macro" \
    sh "$src_root/tests/_static/sh/buildcheck-refresh-spatial-rpc-macro.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

# Keep these probes separate so each worker can report its own source
# and the jobserver controls analysis alongside the other compiler checks.
run_case_tap "buildcheck-fromsixel-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "fromsixel" || fail_and_exit $?

run_case_tap "buildcheck-palette-heckbert-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "palette-heckbert" || fail_and_exit $?

run_case_tap "buildcheck-palette-kmeans-build-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "palette-kmeans-build" || fail_and_exit $?

run_case_tap "buildcheck-palette-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "palette" || fail_and_exit $?

run_case_tap "buildcheck-encoder-palette-store-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "encoder-palette-store" || fail_and_exit $?

run_case_tap "buildcheck-filter-sample-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "filter-sample" || fail_and_exit $?

run_case_tap "buildcheck-lookup-fhedt-8bit-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-clang-analyzer.sh" \
    "$src_root" "$build_root" "lookup-fhedt-8bit" || fail_and_exit $?

run_case_tap "buildcheck-refresh-spatial-clang-analyzer" \
    sh "$src_root/tests/_static/sh/buildcheck-refresh-spatial-clang-analyzer.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-test-runner-batches" \
    sh "$src_root/tests/_static/sh/staticcheck-test-runner-batches.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-runner-amalgamation-defines-sync" \
    "$src_root/tests/_static/sh/staticcheck-test-runner-amalgamation-defines-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-amalgamation-test-fragments" \
    "$src_root/tests/_static/sh/staticcheck-amalgamation-test-fragments.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-suite-report" \
    "$src_root/tests/_static/sh/staticcheck-test-suite-report.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-log-cleanup" \
    "$src_root/tests/_static/sh/staticcheck-test-log-cleanup.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-windows-source-exclusion" \
    sh "$src_root/tests/build/discovery/0009_windows_source_exclusion.sh" \
    "$src_root"

run_case_tap "staticcheck-no-find" \
    "$src_root/tests/_static/sh/staticcheck-no-find.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-direct" \
    sh "$src_root/tests/build/no-find/0001_direct.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-substitution" \
    sh "$src_root/tests/build/no-find/0002_substitution.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-make-shell" \
    sh "$src_root/tests/build/no-find/0003_make_shell.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-wrapped" \
    sh "$src_root/tests/build/no-find/0004_wrapped.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-shell-code" \
    sh "$src_root/tests/build/no-find/0005_shell_code.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-python-subprocess" \
    sh "$src_root/tests/build/no-find/0007_python_subprocess.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-no-find-inert-word" \
    sh "$src_root/tests/build/no-find/0006_inert_word.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-layout" \
    "$src_root/tests/_static/sh/staticcheck-test-layout.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-two-levels" \
    sh "$src_root/tests/build/layout/0001_two_levels.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-third-level" \
    sh "$src_root/tests/build/layout/0002_third_level.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-leaf-200" \
    sh "$src_root/tests/build/layout/0003_leaf_200.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-leaf-201" \
    sh "$src_root/tests/build/layout/0004_leaf_201.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-children-24" \
    sh "$src_root/tests/build/layout/0005_children_24.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-children-25" \
    sh "$src_root/tests/build/layout/0006_children_25.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-roots-24" \
    sh "$src_root/tests/build/layout/0007_roots_24.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-roots-25" \
    sh "$src_root/tests/build/layout/0008_roots_25.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-number-gap" \
    sh "$src_root/tests/build/layout/0009_number_gap.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-duplicate-number" \
    sh "$src_root/tests/build/layout/0010_duplicate_number.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-support-excluded" \
    sh "$src_root/tests/build/layout/0011_support_excluded.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-execution-modes" \
    sh "$src_root/tests/build/layout/0012_execution_modes.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-symlink" \
    sh "$src_root/tests/build/layout/0013_symlink.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-layout-unnumbered" \
    sh "$src_root/tests/build/layout/0014_unnumbered.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-added" \
    sh "$src_root/tests/build/discovery/0001_added.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-renamed" \
    sh "$src_root/tests/build/discovery/0002_renamed.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-removed" \
    sh "$src_root/tests/build/discovery/0003_removed.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-selection" \
    sh "$src_root/tests/build/discovery/0004_selection.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-empty-selection" \
    sh "$src_root/tests/build/discovery/0005_empty_selection.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-scan-failure" \
    sh "$src_root/tests/build/discovery/0006_scan_failure.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-openvms-refresh" \
    sh "$src_root/tests/build/discovery/0007_openvms_refresh.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-openvms-failure" \
    sh "$src_root/tests/build/discovery/0008_openvms_failure.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-bounded-output" \
    sh "$src_root/tests/build/discovery/0010_bounded_output.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-discovery-batch-failure" \
    sh "$src_root/tests/build/discovery/0011_batch_failure.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-cli-string-copy" \
    "$src_root/tests/_static/sh/staticcheck-cli-string-copy.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-thread-backend-disabled" \
    sh "$src_root/tests/_static/sh/staticcheck-thread-backend-disabled.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-clangcl-object-output" \
    sh "$src_root/tests/_static/sh/staticcheck-clangcl-object-output.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-clangcl-link-response" \
    sh "$src_root/tests/_static/sh/staticcheck-clangcl-link-response.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-amalgamation-nested-fragments" \
    sh "$src_root/tests/_static/sh/staticcheck-amalgamation-nested-fragments.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-runner-link" \
    "$src_root/tests/_static/sh/staticcheck-test-runner-link.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-installcheck-launch" \
    "$src_root/tests/_static/sh/staticcheck-installcheck-launch.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-compare-binary-equal" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0001_binary_equal.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-binary-different" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0002_binary_different.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-final-newline" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0003_final_newline.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-empty-equal" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0004_empty_equal.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-empty-different" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0005_empty_different.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-missing-file" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0006_missing_file.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-unreadable-file" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0007_unreadable_file.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-stdin-right" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0008_stdin_right.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-multiblock-equal" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0009_multiblock_equal.t" || fail_and_exit $?

run_case_tap "staticcheck-compare-multiblock-different" \
    env SIXEL_TEST_COMPARE="$src_root/build-aux/compare/cmp" \
    sh "$src_root/tests/tools/compare/0010_multiblock_different.t" || fail_and_exit $?

run_case_tap "staticcheck-comparison-dependencies" \
    "$src_root/tests/_static/sh/staticcheck-comparison-dependencies.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-command-dependencies" \
    "$src_root/tests/_static/sh/staticcheck-command-dependencies.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-gperf-generated-undefs" \
    "$src_root/tests/_static/sh/staticcheck-gperf-generated-undefs.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-binding-loader-setopt-sync" \
    "$src_root/tests/_static/sh/staticcheck-binding-loader-setopt-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-binding-constants-sync" \
    "$src_root/tests/_static/sh/staticcheck-binding-constants-sync.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-no-test-python" \
    "$src_root/tests/_static/sh/staticcheck-no-test-python.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-python-compileall" \
    "$src_root/tests/_static/sh/staticcheck-python-compileall.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

if test "${SIXEL_STATICCHECK_IMAGE_AUDITS:-0}" = 1; then
    run_case_plain "staticcheck-png-color-oracles" \
        "$python_bin" "$src_root/tools/verify_color_oracles.py" \
        --source-root "$src_root" --kind png || fail_and_exit $?
    run_case_plain "staticcheck-tiff-uint16-oracles" \
        "$python_bin" "$src_root/tools/verify_color_oracles.py" \
        --source-root "$src_root" --kind uint16 || fail_and_exit $?
else
    run_case_skip "staticcheck-png-color-oracles" "image audits are disabled"
    run_case_skip "staticcheck-tiff-uint16-oracles" "image audits are disabled"
fi

run_case_tap "staticcheck-png-cms-matrix" \
    "$src_root/tests/_static/sh/staticcheck-png-cms-matrix.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-actionlint" \
    "$src_root/tests/_static/sh/staticcheck-actionlint.sh" \
    "$src_root" "$actionlint_bin" || fail_and_exit $?

run_case_tap "staticcheck-platform-compat" \
    "$src_root/tests/_static/sh/staticcheck-platform-compat.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-platform-ci-contracts" \
    "$src_root/tests/_static/sh/staticcheck-platform-ci-contracts.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-windows-path-compat" \
    "$src_root/tests/_static/sh/staticcheck-windows-path-compat.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-openvms-compat" \
    "$src_root/tests/_static/sh/staticcheck-openvms-compat.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-doc-public-surface" \
    "$src_root/tests/_static/sh/staticcheck-ci-doc-public-surface.sh" \
    "$src_root" || fail_and_exit $?

if tool_is_available "$shellcheck_bin"; then
    run_case_plain "staticcheck-shellcheck" \
        env SIXEL_STATICCHECK_MODE=plain \
        "$src_root/tests/_static/sh/staticcheck-shellcheck.sh" \
        "$shellcheck_driver" "$src_root" "$shellcheck_bin" || fail_and_exit $?
else
    run_case_skip "staticcheck-shellcheck" "shellcheck not found"
fi

if tool_is_available "$codespell_bin"; then
    run_case_plain "staticcheck-codespell" \
        env SIXEL_STATICCHECK_MODE=plain \
        "$src_root/tests/_static/sh/staticcheck-codespell.sh" \
        "$src_root" "$codespell_bin" || fail_and_exit $?
else
    run_case_skip "staticcheck-codespell" "codespell not found"
fi

run_case_tap "staticcheck-aborttrace-wine-skip" \
    "$src_root/tests/_static/sh/staticcheck-aborttrace-wine-skip.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-plan-single" \
    "$src_root/tests/_static/sh/staticcheck-test-plan-single.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-executable" \
    "$src_root/tests/_static/sh/staticcheck-test-executable.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-artifact-local-dir-mkdir" \
    "$src_root/tests/_static/sh/staticcheck-artifact-local-dir-mkdir.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-no-grep-awk" \
    "$src_root/tests/_static/sh/staticcheck-test-no-grep-awk.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-tap-result-newline" \
    sh "$src_root/tests/_static/sh/staticcheck-tap-result-newline.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-pattern-match" \
    "$src_root/tests/_static/sh/staticcheck-test-pattern-match.sh" \
    "$src_root" "$python_bin" || fail_and_exit $?

run_case_tap "staticcheck-test-no-for-until" \
    "$src_root/tests/_static/sh/staticcheck-test-no-for-until.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-header-modeline" \
    "$src_root/tests/_static/sh/staticcheck-c-header-modeline.sh" \
    "$src_root" || fail_and_exit $?

if test -f "$build_root/config.h"; then
    run_case_plain "buildcheck-threading-no-threads-compile" \
        run_buildcheck_threading_no_threads_compile || fail_and_exit $?
    run_case_plain "buildcheck-timeline-logger-no-threads-symbols" \
        run_buildcheck_timeline_logger_no_threads_symbols || fail_and_exit $?
    run_case_plain "buildcheck-threadpool-no-threads-symbols" \
        run_buildcheck_threadpool_no_threads_symbols || fail_and_exit $?
    run_case_plain "buildcheck-threadpool-test-no-threads-compile" \
        run_buildcheck_threadpool_test_no_threads_compile || fail_and_exit $?
else
    run_case_skip "buildcheck-threading-no-threads-compile" \
        "missing config.h in build root"
    run_case_skip "buildcheck-timeline-logger-no-threads-symbols" \
        "missing config.h in build root"
    run_case_skip "buildcheck-threadpool-no-threads-symbols" \
        "missing config.h in build root"
    run_case_skip "buildcheck-threadpool-test-no-threads-compile" \
        "missing config.h in build root"
fi

run_case_tap "buildcheck-no-threads" \
    sh "$src_root/tests/_static/sh/buildcheck-no-threads.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "buildcheck-c-minimal-build" \
    sh "$src_root/tests/_static/sh/buildcheck-c-minimal-build.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "buildcheck-c-unity-build" \
    sh "$src_root/tests/_static/sh/buildcheck-c-unity-build.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-build-doc-configure-help" \
    "$src_root/tests/_static/sh/staticcheck-build-doc-configure-help.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-build-doc-meson-options" \
    "$src_root/tests/_static/sh/staticcheck-build-doc-meson-options.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-help-quantize-source-contract" \
    "$src_root/tests/_static/sh/staticcheck-help-quantize-source-contract.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-help-sixel2png-source-contract" \
    "$src_root/tests/_static/sh/staticcheck-help-sixel2png-source-contract.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-docs-help-vs-man" \
    "$src_root/tests/_static/sh/buildcheck-docs-help-vs-man.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-docs-sixel2png-help-vs-man" \
    "$src_root/tests/_static/sh/buildcheck-docs-sixel2png-help-vs-man.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-docs-man-vs-bash-completion" \
    "$src_root/tests/_static/sh/staticcheck-docs-man-vs-bash-completion.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-docs-bash-vs-zsh-completion" \
    "$src_root/tests/_static/sh/staticcheck-docs-bash-vs-zsh-completion.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-docs-envvars-help-table" \
    "$src_root/tests/_static/sh/staticcheck-docs-envvars-help-table.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-docs-github-math" \
    "$src_root/tests/_static/sh/staticcheck-docs-github-math.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-doc-types-inventory" \
    "$src_root/tests/_static/sh/staticcheck-doc-types-inventory.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-accel-ledger" \
    "$src_root/tests/_static/sh/staticcheck-accel-ledger.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-accel-ledger-controls" \
    "$src_root/tests/_static/sh/staticcheck-accel-ledger-controls.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-avx-vector-params" \
    "$src_root/tests/_static/sh/staticcheck-avx-vector-params.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-docs-dist-sync" \
    "$src_root/tests/_static/sh/staticcheck-docs-dist-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-docs-length-limits" \
    "$src_root/tests/_static/sh/staticcheck-docs-length-limits.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-doc-test-links" \
    "$src_root/tests/_static/sh/staticcheck-doc-test-links.sh" \
    "$src_root" || fail_and_exit $?

run_case_plain "staticcheck-test-plan-manifest-agreement" \
    sh "$src_root/tests/build/test-plan/0001_manifest_agreement.sh" \
    "$src_root"

run_case_plain "staticcheck-test-plan-duplicate-member" \
    sh "$src_root/tests/build/test-plan/0002_duplicate_member.sh" \
    "$src_root"

run_case_plain "staticcheck-test-plan-missing-member" \
    sh "$src_root/tests/build/test-plan/0003_missing_member.sh" \
    "$src_root"

run_case_plain "staticcheck-test-plan-missing-backlink" \
    sh "$src_root/tests/build/test-plan/0004_missing_backlink.sh" \
    "$src_root"

run_case_plain "staticcheck-test-plan-duplicate-link" \
    sh "$src_root/tests/build/test-plan/0005_duplicate_link.sh" \
    "$src_root"

run_case_plain "staticcheck-test-plan-invalid-member" \
    sh "$src_root/tests/build/test-plan/0006_invalid_member.sh" \
    "$src_root"

run_case_plain "staticcheck-test-plan-scope-not-inferred" \
    sh "$src_root/tests/build/test-plan/0007_scope_not_inferred.sh" \
    "$src_root"

run_case_tap "staticcheck-test-plan-links" \
    "$src_root/tests/_static/sh/staticcheck-test-plan-links.sh" \
    "$src_root" || fail_and_exit $?

run_source_contract "staticcheck-psd-deferred-solid-overlay" || fail_and_exit $?

run_source_contract "staticcheck-psd-deferred-stroke-adjust" || fail_and_exit $?

run_source_contract "staticcheck-kcenter-auto-perceptual-preference" || fail_and_exit $?


run_case_tap "staticcheck-fuzz-cli-sources" \
    "$src_root/tests/_static/sh/staticcheck-fuzz-cli-sources.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-fuzz-loader-formats" \
    "$src_root/tests/_static/sh/staticcheck-fuzz-loader-formats.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-amalgamation-define-header" \
    "$src_root/tests/_static/sh/staticcheck-amalgamation-define-header.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-vm-result" \
    "$src_root/tests/_static/sh/staticcheck-ci-vm-result.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-infrastructure-retry" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-infrastructure-retry.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-sparc-vm-retry" \
    sh "$src_root/tests/_static/sh/staticcheck-sparc-vm-retry.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-vm-data-sync" \
    sh "$src_root/tests/_static/sh/staticcheck-vm-data-sync.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-vcpkg-bootstrap" \
    sh "$src_root/tests/_static/sh/staticcheck-vcpkg-bootstrap.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-source-root" \
    sh "$src_root/tests/_static/sh/staticcheck-test-source-root.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-amalgamation-generated-inputs" \
    sh "$src_root/tests/_static/sh/staticcheck-amalgamation-generated-inputs.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-cli-discard-output" \
    sh "$src_root/tests/_static/sh/staticcheck-cli-discard-output.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-emscripten-coverage" \
    sh "$src_root/tests/_static/sh/staticcheck-emscripten-coverage.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-macos-coverage-reader" \
    sh "$src_root/tests/_static/sh/staticcheck-macos-coverage-reader.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-cosmoar-selection" \
    sh "$src_root/tests/_static/sh/staticcheck-cosmoar-selection.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-cosmoar-response" \
    sh "$src_root/tests/_static/sh/staticcheck-cosmoar-response.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-cosmoar-failure" \
    sh "$src_root/tests/_static/sh/staticcheck-cosmoar-failure.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-openvms-libtool-object" \
    sh "$src_root/tests/_static/sh/staticcheck-openvms-libtool-object.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-test-crt" \
    sh "$src_root/tests/_static/sh/staticcheck-c-test-crt.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-test-stdio" \
    sh "$src_root/tests/_static/sh/staticcheck-c-test-stdio.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-assessment-fopen" \
    sh "$src_root/tests/_static/sh/staticcheck-assessment-fopen.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-palette-option-storage" \
    sh "$src_root/tests/_static/sh/staticcheck-palette-option-storage.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-source-isolation" \
    sh "$src_root/tests/_static/sh/staticcheck-test-source-isolation.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-float-lookup-unity" \
    sh "$src_root/tests/_static/sh/staticcheck-test-float-lookup-unity.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-libjpeg-link-probe" \
    sh "$src_root/tests/_static/sh/staticcheck-libjpeg-link-probe.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-tool-capabilities" \
    sh "$src_root/tests/_static/sh/staticcheck-test-tool-capabilities.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-comparator-search-order" \
    sh "$src_root/tests/_static/sh/staticcheck-comparator-search-order.sh" \
    "$src_root"

run_case_tap "staticcheck-comparator-absolute-probe" \
    sh "$src_root/tests/_static/sh/staticcheck-comparator-absolute-probe.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-assessment-getenv" \
    sh "$src_root/tests/_static/sh/staticcheck-assessment-getenv.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-msvc-shared-crt" \
    sh "$src_root/tests/_static/sh/staticcheck-msvc-shared-crt.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-tap-stderr-isolation" \
    sh "$src_root/tests/_static/sh/staticcheck-tap-stderr-isolation.sh" \
    "$src_root"

run_case_tap "staticcheck-tap-failure-status" \
    sh "$src_root/tests/_static/sh/staticcheck-tap-failure-status.sh" \
    "$src_root"

run_case_tap "staticcheck-tap-timing" \
    sh "$src_root/tests/_static/sh/staticcheck-tap-timing.sh" \
    "$src_root"

run_case_tap "staticcheck-test-timing" \
    sh "$src_root/tests/_static/sh/staticcheck-test-timing.sh" \
    "$src_root"

run_case_tap "staticcheck-tap-interpreter-skip" \
    sh "$src_root/tests/_static/sh/staticcheck-tap-interpreter-skip.sh" \
    "$src_root"

run_case_tap "staticcheck-pkg-config-search-path" \
    sh "$src_root/tests/_static/sh/staticcheck-pkg-config-search-path.sh" \
    "$src_root"

run_case_tap "staticcheck-assessment-stdio" \
    sh "$src_root/tests/_static/sh/staticcheck-assessment-stdio.sh" \
    "$src_root"

run_case_tap "staticcheck-lso2-gpu-coefficient-guard" \
    sh "$src_root/tests/_static/sh/staticcheck-lso2-gpu-coefficient-guard.sh" \
    "$src_root"

run_case_tap "staticcheck-msys-runtime-arguments" \
    sh "$src_root/tests/_static/sh/staticcheck-msys-runtime-arguments.sh" \
    "$src_root"

run_case_tap "staticcheck-platform-header-guards" \
    sh "$src_root/tests/_static/sh/staticcheck-platform-header-guards.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-c-configured-features" \
    sh "$src_root/tests/_static/sh/staticcheck-c-configured-features.sh" \
    "$src_root"

run_case_tap "staticcheck-hdr-exposure-rounding" \
    sh "$src_root/tests/_static/sh/staticcheck-hdr-exposure-rounding.sh" \
    "$src_root"

run_case_tap "staticcheck-amalgamation-metal-guards" \
    sh "$src_root/tests/_static/sh/staticcheck-amalgamation-metal-guards.sh" \
    "$src_root"

run_case_tap "staticcheck-pkg-config-package-name" \
    sh "$src_root/tests/_static/sh/staticcheck-pkg-config-package-name.sh" \
    "$src_root"

run_case_tap "staticcheck-decoder-neon-portability" \
    sh "$src_root/tests/_static/sh/staticcheck-decoder-neon-portability.sh" \
    "$src_root"

run_case_tap "staticcheck-configured-pkg-config" \
    sh "$src_root/tests/_static/sh/staticcheck-configured-pkg-config.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-pkg-config-unavailable" \
    sh "$src_root/tests/_static/sh/staticcheck-pkg-config-unavailable.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-metal-stream" \
    sh "$src_root/tests/_static/sh/staticcheck-metal-stream.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-metal-heckbert" \
    sh "$src_root/tests/_static/sh/staticcheck-metal-heckbert.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-metal-simd-widths" \
    sh "$src_root/tests/_static/sh/staticcheck-metal-simd-widths.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-metal-ward-simd" \
    sh "$src_root/tests/_static/sh/staticcheck-metal-ward-simd.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-gpu-default-lookup-tests" \
    sh "$src_root/tests/_static/sh/staticcheck-gpu-default-lookup-tests.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-nightly-msvc-archiver" \
    sh "$src_root/tests/_static/sh/staticcheck-nightly-msvc-archiver.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-checkout-eol" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-checkout-eol.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-configure-make" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-configure-make.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-apt-retry" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-apt-retry.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-cosmocc-meson-probes" \
    sh "$src_root/tests/_static/sh/staticcheck-cosmocc-meson-probes.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-install-path" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-install-path.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-compiler-link-boundary" \
    sh "$src_root/tests/_static/sh/staticcheck-compiler-link-boundary.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-colorspace-test-declarations" \
    sh "$src_root/tests/_static/sh/staticcheck-colorspace-test-declarations.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-vm-concurrency" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-vm-concurrency.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-tsan-shards" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-tsan-shards.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-msys-gcov" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-msys-gcov.sh" \
    "$src_root"

run_case_tap "staticcheck-cosmocc-cache-digest" \
    sh "$src_root/tests/_static/sh/staticcheck-cosmocc-cache-digest.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-haiku-test-deps" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-haiku-test-deps.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-configure-wic-scope" \
    sh "$src_root/tests/_static/sh/staticcheck-configure-wic-scope.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-unity-feature-namespace" \
    sh "$src_root/tests/_static/sh/staticcheck-test-unity-feature-namespace.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-decoder-unity-shadow" \
    sh "$src_root/tests/_static/sh/buildcheck-decoder-unity-shadow.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-amalgamation-header-scope" \
    sh "$src_root/tests/_static/sh/staticcheck-amalgamation-header-scope.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-dragonfly-feature-namespace" \
    sh "$src_root/tests/_static/sh/staticcheck-dragonfly-feature-namespace.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-pty-open-flags" \
    sh "$src_root/tests/_static/sh/staticcheck-pty-open-flags.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-pty-bsd-namespace" \
    sh "$src_root/tests/_static/sh/buildcheck-pty-bsd-namespace.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "buildcheck-pty-coverage-exec" \
    sh "$src_root/tests/_static/sh/buildcheck-pty-coverage-exec.sh" \
    "$src_root" "$build_root" || fail_and_exit $?

run_case_tap "staticcheck-test-common-header-guards" \
    sh "$src_root/tests/_static/sh/staticcheck-test-common-header-guards.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-pgo-study-training" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-pgo-study-training.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-clang-pgo-input-list" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-clang-pgo-input-list.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-prepare-ahead-capability" \
    sh "$src_root/tests/_static/sh/staticcheck-prepare-ahead-capability.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-msvc-lib-response" \
    sh "$src_root/tests/_static/sh/staticcheck-msvc-lib-response.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-ci-msvc-complete-build" \
    sh "$src_root/tests/_static/sh/staticcheck-ci-msvc-complete-build.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-gperf-source-location" \
    sh "$src_root/tests/_static/sh/staticcheck-gperf-source-location.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-emscripten-node-stdio" \
    "$src_root/tests/_static/sh/staticcheck-emscripten-node-stdio.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-lookup-intrinsics-target" \
    "$src_root/tests/_static/sh/staticcheck-lookup-intrinsics-target.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-emscripten-thread-runtime" \
    "$src_root/tests/_static/sh/staticcheck-emscripten-thread-runtime.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-thread-flags" \
    "$src_root/tests/_static/sh/staticcheck-test-thread-flags.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0001_existing" \
    "$src_root/tests/build/image-size/0001_existing.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0002_new_caller" \
    "$src_root/tests/build/image-size/0002_new_caller.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0003_larger" \
    "$src_root/tests/build/image-size/0003_larger.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0004_duplicate" \
    "$src_root/tests/build/image-size/0004_duplicate.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0005_changed_operand" \
    "$src_root/tests/build/image-size/0005_changed_operand.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0006_small_header" \
    "$src_root/tests/build/image-size/0006_small_header.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0007_large_header" \
    "$src_root/tests/build/image-size/0007_large_header.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-image-size-0008_misleading_name" \
    "$src_root/tests/build/image-size/0008_misleading_name.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-image-size" \
    "$src_root/tests/_static/sh/staticcheck-test-image-size.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-fixture-distribution" \
    "$src_root/tests/_static/sh/staticcheck-test-fixture-distribution.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-test-distribution" \
    "$src_root/tests/_static/sh/staticcheck-test-distribution.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-shell-field-delimiters" \
    "$src_root/tests/_static/sh/staticcheck-shell-field-delimiters.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-fuzz-triage-registration" \
    "$src_root/tests/_static/sh/staticcheck-fuzz-triage-registration.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-fuzz-triage-artifacts" \
    "$src_root/tests/_static/sh/staticcheck-fuzz-triage-artifacts.sh" \
    "$src_root" || fail_and_exit $?

run_case_tap "staticcheck-source-inventory" \
    "$src_root/tests/_static/sh/staticcheck-source-inventory.sh" \
    "$src_root" || fail_and_exit $?

# Dispatch all registered cases, then replay complete logs in registry order.
# Worker failures are data, not scheduler failures: an early failed case must not
# prevent another scheduled case from being accounted for in the summary.
test -z "$worker_index" || {
    echo "FAIL $stage worker did not find registration $worker_index"
    exit 1
}
test "$index" -eq "$total" || {
    echo "FAIL $stage registration count differs from declared total"
    exit 1
}
STATICCHECK_TOTAL=$total
STATICCHECK_OUTPUT_DIR=$tmpdir
export STATICCHECK_TOTAL STATICCHECK_OUTPUT_DIR
# Start the long lint batches early so other checks can share their slots.
# Completion order never changes the canonical reporting order below.
awk '
    $2 == "staticcheck-shellcheck" || $2 == "staticcheck-codespell" {
        printf "%d%c%s%c", $1, 0, $2, 0
        next
    }
    { pending[++count]=$0 }
    END { for (i=1; i<=count; i++) {
        split(pending[i], fields)
        printf "%d%c%s%c", fields[1], 0, fields[2], 0
    } }
' "$tmpdir/registrations" > "$tmpdir/queue"
scheduler_status=0
# shellcheck disable=SC2016
sh "$src_root/tests/_static/sh/run-check-batches.sh" 2 "$tmpdir/queue" sh -c '
    item_name=
    for argument do item_index=$item_name; item_name=$argument; done
    item_log="$STATICCHECK_OUTPUT_DIR/$item_index.worker.log"
    item_status=0
    # Progress bypasses captured diagnostics without borrowing a descriptor
    # that may belong to the Make jobserver. Each event is one short write.
    printf "[${item_name%%-*}] START %s\n" "$item_name" >&2
    sh "$@" > "$item_log" 2>&1 || item_status=$?
    case "$item_status" in 0) verdict=PASS ;; 77) verdict=SKIP ;; *) verdict=FAIL ;; esac
    printf "[${item_name%%-*}] %s %s\n" "$verdict" "$item_name" >&2
    printf "%s\n" "$item_status" > "$STATICCHECK_OUTPUT_DIR/$item_index.status"
' sh "$0" "$stage" "$src_root" "$build_root" "$actionlint_bin" \
    "$shellcheck_driver" "$shellcheck_bin" "$codespell_bin" \
    "$python_bin" "$have_tree_sitter_c" "$tmpdir" \
    || scheduler_status=$?

index=0
while test "$index" -lt "$total"; do
    index=$((index + 1))
    case_status=missing
    if test -f "$tmpdir/$index.worker.log"; then
        cat "$tmpdir/$index.worker.log"
    fi
    if test -f "$tmpdir/$index.status"; then
        read -r case_status < "$tmpdir/$index.status" || case_status=missing
    fi
    case "$case_status" in
        0) pass_count=$((pass_count + 1)) ;;
        77) skip_count=$((skip_count + 1)) ;;
        *)
            fail_count=$((fail_count + 1))
            printf 'FAIL %s worker %d (status %s)\n' "$stage" \
                "$index" "$case_status"
            ;;
    esac
done
printf '%s summary: total=%d pass=%d skip=%d fail=%d\n' "$stage" \
    "$index" "$pass_count" "$skip_count" "$fail_count"
test "$scheduler_status" -eq 0 && test "$fail_count" -eq 0
