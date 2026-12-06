#!/bin/sh
# Generate amalgamated sixel.c that stitches together all primary C sources.
# Usage: gen-amalgamation.sh OUTPUT [SOURCE_ROOT] [BUILD_ROOT] [UNITS...]
# SOURCE_ROOT defaults to the repository root relative to this script.
# BUILD_ROOT defaults to SOURCE_ROOT. All comment strings must stay in English.
# UNITS may be provided to override the default source ordering. Each entry is
# treated as relative to SOURCE_ROOT unless an absolute path is specified.

set -eu

if [ "$#" -lt 1 ]; then
    echo "Usage: $0 OUTPUT [SOURCE_ROOT] [BUILD_ROOT] [UNITS...]" >&2
    exit 1
fi

output=$1
shift
script_dir=$(cd "$(dirname "$0")" && pwd)
default_root=$(cd "${script_dir}/.." && pwd)
src_root_arg=${1:-${default_root}}
build_root_arg=${2:-${src_root_arg}}
src_root=$(cd "${src_root_arg}" && pwd)
build_root=$(cd "${build_root_arg}" && pwd)
shift 2 || true

mkdir -p "$(dirname "${output}")"

# Standalone invocations also materialize shader fragments. Make and Meson
# normally provide them first; do not rewrite an up-to-date build product.
for metal in "${src_root}"/src/*.metal "${src_root}"/src/*.wgsl; do
    test -f "$metal" || continue
    metal_name=${metal##*/}
    metal_header=${build_root}/src/generated-metal/${metal_name%.metal}-shader.inc.h
    case $metal_name in
        *.wgsl) metal_header=${build_root}/src/${metal_name%.wgsl}-wgsl.inc.h ;;
    esac
    if test ! -f "$metal_header" || test "$metal" -nt "$metal_header" ||
            test "${default_root}/tools/embed-metal.awk" -nt "$metal_header" ||
            test "${default_root}/tools/embed-metal.sh" -nt "$metal_header"; then
        sh "${default_root}/tools/embed-metal.sh" "$metal" "$metal_header"
    fi
done

collect_units_from_dirs() {
    search_dirs=$1
    shift

    # Discovery rules:
    # - Use repository paths so downstream logic can resolve paths uniformly.
    # - Keep output deterministic via LC_ALL=C sort.
    # - Each directory group is appended in order to preserve a stable
    #   translation-unit layout.
    for dir in ${search_dirs}; do
        if [ ! -d "${src_root}/${dir}" ]; then
            continue
        fi
        sh "${default_root}/build-aux/list-tree-files.sh" \
            "${src_root}/${dir}" "$@" | \
            LC_ALL=C sort | sed "s#^${src_root}/##"
    done
}

order_headers_by_includes() {
    awk -v src_root="${src_root}" -v build_root="${build_root}" '
function add_dep(parent, child) {
    key = parent SUBSEP child;
    if (!(key in deps)) {
        deps[key] = 1;
        indeg[child]++;
    }
}
function pick_file(path,    candidate) {
    candidate = src_root "/" path;
    if ((getline line < candidate) >= 0) {
        close(candidate);
        return candidate;
    }
    close(candidate);
    candidate = build_root "/" path;
    if ((getline line < candidate) >= 0) {
        close(candidate);
        return candidate;
    }
    close(candidate);
    return "";
}
BEGIN {
    count = 0;
}
NF {
    count++;
    paths[count] = $0;
    path_index[$0] = count;
    dirs[count] = $0;
    sub(/\/[^\/]+$/, "", dirs[count]);
    if (dirs[count] == paths[count]) {
        dirs[count] = "";
    }
    bases[count] = $0;
    sub(/^.*\//, "", bases[count]);
    base_count[bases[count]]++;
    base_path[bases[count]] = paths[count];
}
END {
    for (i = 1; i <= count; i++) {
        file = pick_file(paths[i]);
        if (file == "") {
            continue;
        }
        while ((getline line < file) > 0) {
            if (line ~ /^[ \t]*#[ \t]*include[ \t]*["<][^">]+[">]/) {
                inc = line;
                sub(/^[ \t]*#[ \t]*include[ \t]*["<]/, "", inc);
                sub(/[">].*$/, "", inc);
                dep = "";
                if (index(inc, "/") > 0 && (inc in path_index)) {
                    dep = inc;
                } else if (dirs[i] != "" &&
                           ((dirs[i] "/" inc) in path_index)) {
                    dep = dirs[i] "/" inc;
                } else if (("include/" inc) in path_index) {
                    dep = "include/" inc;
                } else if (base_count[inc] == 1 &&
                           (base_path[inc] in path_index)) {
                    dep = base_path[inc];
                }
                if (dep != "" && dep != paths[i]) {
                    add_dep(dep, paths[i]);
                }
            }
        }
        close(file);
    }

    processed_count = 0;
    while (processed_count < count) {
        candidate = "";
        for (i = 1; i <= count; i++) {
            path = paths[i];
            if (!(path in processed) && indeg[path] == 0) {
                if (candidate == "" || path < candidate) {
                    candidate = path;
                }
            }
        }
        if (candidate == "") {
            for (i = 1; i <= count; i++) {
                path = paths[i];
                if (!(path in processed)) {
                    if (candidate == "" || path < candidate) {
                        candidate = path;
                    }
                }
            }
        }
        processed[candidate] = 1;
        print candidate;
        for (key in deps) {
            split(key, parts, SUBSEP);
            if (parts[1] == candidate) {
                indeg[parts[2]]--;
            }
        }
        processed_count++;
    }
}
'
}

# Keep a single amalgamation contract for every consumer:
# include production units, test units, and private headers in one file.
# BUILD_* compile guards decide which entry points are materialized.
default_source_dirs="src tests converters assessment gdk-pixbuf-loader"
default_header_dirs="include src converters tests assessment"

# Persist header names to a temporary file so portable awk can read them
# without depending on vendor-specific split() behavior.
header_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-headers.XXXXXX")
header_units_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-header-units.XXXXXX")
header_filter_units_temp=$(mktemp \
    "${TMPDIR:-/tmp}/sixel-header-filter-units.XXXXXX")
existing_headers_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-existing-headers.XXXXXX")
missing_headers_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-missing-headers.XXXXXX")
user_units_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-user-units.XXXXXX")
header_guards_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-header-guards.XXXXXX")
unit_guards_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-unit-guards.XXXXXX")
license_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-licenses.XXXXXX")
license_units_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-license-units.XXXXXX")
inline_state_temp=$(mktemp "${TMPDIR:-/tmp}/sixel-inline-once.XXXXXX")
trap 'rm -f "${header_temp}" "${header_units_temp}" \
    "${header_filter_units_temp}" "${existing_headers_temp}" \
    "${missing_headers_temp}" "${user_units_temp}" "${unit_guards_temp}" \
    "${license_temp}" "${license_units_temp}" "${inline_state_temp}" \
    "${header_guards_temp}"' EXIT

# Header discovery follows the same default scope as source discovery.  Keep
# large path lists in temporary files because GNV shell variables can corrupt
# very long newline-separated values on OpenVMS.
{
    printf "%s\n" "include/sixel.h"
    collect_units_from_dirs "${default_header_dirs}" '*.h'
    printf "%s\n" "converters/completion_embed.h"
} | awk 'NF && !seen[$0]++' >"${header_units_temp}"

: >"${existing_headers_temp}"
: >"${missing_headers_temp}"
while IFS= read -r header; do
    [ -z "${header}" ] && continue
    if [ -f "${src_root}/${header}" ] || [ -f "${build_root}/${header}" ]; then
        printf "%s\n" "${header}" >>"${existing_headers_temp}"
    else
        printf "%s\n" "${header}" >>"${missing_headers_temp}"
    fi
done <"${header_units_temp}"

{
    printf "%s\n" "include/sixel.h"
    printf "%s\n" "include/6cells.h"
    order_headers_by_includes <"${existing_headers_temp}"
    cat "${missing_headers_temp}"
} | awk 'NF && !seen[$0]++' >"${header_filter_units_temp}"

awk '$0 != "src/stb_image.h" && $0 != "src/stb_image_write.h"' \
    "${header_filter_units_temp}" >"${header_units_temp}"

# Use the dynamically collected header list to build a basename registry for
# local-include filtering. The filter logic relies on filename matches rather
# than paths; retain the full path for headers expanded at their include site.
awk -F/ 'NF { print $NF "\t" $0 }' "${header_filter_units_temp}" | \
    {
        printf "config.h\tconfig.h\n"
        cat
    } | LC_ALL=C sort -u >"${header_temp}"

# Headers are concatenated upfront so that the generated translation unit does
# not rely on project-local includes at compile time.

if [ "$#" -gt 0 ]; then
    : >"${user_units_temp}"
    for unit_arg in "$@"; do
        printf "%s\n" "${unit_arg}" >>"${user_units_temp}"
    done
else
    collect_units_from_dirs "${default_source_dirs}" \
        '*.c' '*.m' >"${user_units_temp}"
fi

# Generate guards in one process instead of running command substitutions
# and sed/tr pipelines for every test source. GNV can lose command lookup
# state during that long subprocess loop. Keep the parallel list in a file,
# since the source list itself can exceed GNV shell variable limits.
LC_ALL=C awk '
{
    guard = $0;
    sub(/^.*\//, "", guard);
    sub(/\.[cm]$/, "", guard);
    guard = toupper(guard);
    gsub(/[^A-Z0-9_]/, "_", guard);
    if (guard ~ /^[0-9]/) {
        guard = "TEST_" guard;
    }
    print guard;
}
' "${user_units_temp}" >"${unit_guards_temp}"

config_path="${build_root}/config.h"
keep_local_includes=${SIXEL_AMALGAMATION_KEEP_LOCAL_INCLUDES:-0}

append_unique_unit() {
    candidate=$1

    if grep -Fx "${candidate}" "${user_units_temp}" >/dev/null 2>&1; then
        return
    fi
    printf "%s\n" "${candidate}" >>"${user_units_temp}"
}

# Set the result in the caller shell. Command substitution in per-file loops
# can exhaust GNV Bash memory when many shell functions are defined.
resolve_unit() {
    case "$1" in
        /*)
            unit_path=$1
            ;;
        *)
            unit_path="${src_root}/$1"
            ;;
    esac
}

collect_license_blocks() {
    # Keep the ordered paths in a file rather than an argument vector or a
    # shell variable: the complete test suite exceeds GNV size limits.
    : >"${license_units_temp}"
    while IFS= read -r unit; do
        [ -z "${unit}" ] && continue
        resolve_unit "${unit}"
        if [ "${unit}" = include/sixel.h ] &&
           [ -f "${build_root}/include/sixel.h" ]; then
            unit_path="${build_root}/include/sixel.h"
        fi
        [ -f "${unit_path}" ] || continue
        printf '%s\n' "${unit_path}" >>"${license_units_temp}"
    done <"${header_filter_units_temp}"

    while IFS= read -r unit; do
        [ -z "${unit}" ] && continue
        resolve_unit "${unit}"
        [ -f "${unit_path}" ] || continue
        printf '%s\n' "${unit_path}" >>"${license_units_temp}"
    done <"${user_units_temp}"

    # Extract all leading license blocks in one process. Compare their full
    # text so distinct licenses cannot be lost through a checksum collision.
    # Close each input promptly; only unique license texts remain in memory.
    LC_ALL=C awk '
{
    path = $0;
    block = "";
    in_block = 0;
    line_number = 0;
    while ((getline line < path) > 0) {
        if (++line_number == 1) {
            # Use octal escapes for the UTF-8 BOM on BSD awk as well.
            sub(/^\357\273\277/, "", line);
        }
        if (!in_block) {
            if (line ~ /^[ \t]*$/) {
                continue;
            }
            if (line !~ /^[ \t]*\/\*/) {
                break;
            }
            in_block = 1;
        }
        block = block line "\n";
        if (line ~ /\*\//) {
            break;
        }
    }
    close(path);
    # Match shell command substitution: remove trailing newlines only.
    sub(/\n+$/, "", block);
    if (block != "" && !(block in seen)) {
        seen[block] = 1;
        printf "/* ==== LICENSE from %s ==== */\n%s\n\n", path, block;
    }
}
' "${license_units_temp}" >"${license_temp}"
}

# Remove project-local includes so the generated translation unit can compile
# without the original header files present. stb headers are inlined once at
# the first include site so that implementation guards remain effective.
filter_local_includes() {
    unit_path=$1
    header_file=$2
    src_root=$3
    inline_state=$4

    awk -v header_file="${header_file}" -v src_root="${src_root}" \
        -v build_root="${build_root}" \
        -v keep_local_includes="${keep_local_includes}" \
        -v inline_state="${inline_state}" -v unit_path="${unit_path}" '
# Generated fragments stay inside their owning array, including arrays
# nested in legacy include fragments. Their bytes come from the build tree.
function emit_metal_include(text,    name, path, value, result) {
    if (text !~ /^[ \t]*#[ \t]*include[ \t]+["<](generated-metal\/[^"> ]+|[^"> ]+-wgsl\.inc\.h)[">]/)
        return 0;
    if (keep_local_includes == "1") {
        print text;
        return 1;
    }
    name = text;
    sub(/^[^"<]*["<]/, "", name);
    sub(/[">].*/, "", name);
    path = build_root "/src/" name;
    result = getline value < path;
    if (result < 0) {
        print "Missing Metal fragment: " path > "/dev/stderr";
        exit 1;
    }
    while (result > 0) {
        print value;
        result = getline value < path;
    }
    close(path);
    return 1;
}
# These bodies must retain their original conditional include scope. Do not
# mark them emitted in the generator: an earlier include can be compiled out.
# C guards select the first active include, independently of source ordering.
# Private .inc.h fragments also expand recursively here, after the owner
# declarations they need, rather than relying on a list of known filenames.
function deferred(name) {
    return name ~ /\.inc\.h$/ ||
        name == "cms-curv.h" || name == "loader-libpng-chrm.h" ||
        name == "loader-libpng-chrm-area.h";
}
function emit_deferred(name,    path, guard, line, included, number, next_line) {
    path = src_root "/" header[name];
    if (expanding[path]) return;
    expanding[path] = 1;
    guard = "SIXEL_AMALGAMATION_HEADER_" toupper(header[name]);
    gsub(/[^A-Z0-9_]/, "_", guard);
    print "#ifndef " guard "\n#define " guard " 1";
    print "#line 1 \"" path "\"";
    number = 0;
    while ((getline line < path) > 0) {
        number++;
        # Resolve continued includes inside private fragments as in their owner.
        # Read from the same fragment and count every physical line for #line.
        while (line ~ /^[ \t]*#[ \t]*include[ \t]+.*\\$/) {
            if ((getline next_line < path) <= 0) break;
            line = substr(line, 1, length(line) - 1) next_line;
            number++;
        }
        if (emit_metal_include(line)) continue;
        if (line ~ /^[ \t]*#pragma[ \t]+once[ \t]*$/) continue;
        if (line ~ /^[ \t]*#[ \t]*include[ \t]*["<][^">]+[">]/) {
            included = line;
            sub(/^[^"<]*["<]/, "", included);
            sub(/[">].*/, "", included);
            sub(/^.*\//, "", included);
            if (included in header) {
                if (deferred(included)) emit_deferred(included);
                print "#line " (number + 1) " \"" path "\"";
                continue;
            }
        }
        print line;
    }
    close(path);
    print "#endif /* " guard " */";
    delete expanding[path];
}
BEGIN {
    while ((getline line < header_file) > 0) {
        gsub(/^[ \t]+|[ \t]+$/, "", line);
        if (length(line) > 0) {
            split(line, entry, "\t");
            header[entry[1]] = entry[2];
        }
    }
    close(header_file);

    while ((getline line < inline_state) > 0) {
        gsub(/^[ \t]+|[ \t]+$/, "", line);
        if (length(line) > 0) {
            emitted[line] = 1;
        }
    }
    close(inline_state);

    inline_once["stb_image.h"] = 1;
    inline_once["stb_image_write.h"] = 1;
}
{
    # Match a continued include as the C preprocessor sees it. The long
    # generated shader paths can span two physical lines in their C owner.
    while ($0 ~ /^[ \t]*#[ \t]*include[ \t]+.*\\$/) {
        if (getline continuation <= 0) break;
        $0 = substr($0, 1, length($0) - 1) continuation;
    }
    if (emit_metal_include($0)) next;
    if ($0 ~ /^[ \t]*#pragma[ \t]+once[ \t]*$/) {
        print "/* #pragma once */";
        next;
    }
    if ($0 ~ /^[ \t]*#[ \t]*include[ \t]*["<][^">]+[">]/) {
        name = $0;
        sub(/^[ \t]*#[ \t]*include[ \t]*["<]/, "", name);
        sub(/[">].*/, "", name);
        # The registry contains basenames, including for qualified includes
        # in test subdirectories. Those headers are already in the preamble.
        local_name = name;
        sub(/^.*\//, "", local_name);
        if (local_name in header) {
            if (keep_local_includes == "1") {
                print $0;
                next;
            }
            name = local_name;
            if (deferred(name)) {
                emit_deferred(name);
                print "#line " (NR + 1) " \"" unit_path "\"";
                next;
            }
            if (name in inline_once && !(name in emitted)) {
                emitted[name] = 1;
                print name >> inline_state;
                close(inline_state);
                path = src_root "/src/" name;
                if ((getline line < path) > 0) {
                    print "#line 1 \"" path "\"";
                    if (line ~ /^[ \t]*#pragma[ \t]+once[ \t]*$/) {
                        print "/* #pragma once */";
                    } else {
                        print line;
                    }
                    while ((getline line < path) > 0) {
                        if (emit_metal_include(line)) continue;
                        if (line ~ /^[ \t]*#pragma[ \t]+once[ \t]*$/) {
                            print "/* #pragma once */";
                            continue;
                        }
                        print line;
                    }
                    close(path);
                }
                print "#line " (NR + 1) " \"" unit_path "\"";
                print "";
                next;
            }
            print "";
            next;
        }
    }
    print $0;
}
' "${unit_path}"
}

emit_unit() {
    resolve_unit "$1"
    guard_expr=$2

    if [ ! -f "${unit_path}" ]; then
        echo "Skip missing unit: ${unit_path}" >&2
        return
    fi

    if [ -n "${guard_expr}" ]; then
        printf "\n#if %s\n" "${guard_expr}" >>"${output}"
    fi

    printf "\n/* ==== %s ==== */\n" "$1" >>"${output}"
    printf "#line 1 \"%s\"\n" "${unit_path}" >>"${output}"
    filter_local_includes "${unit_path}" "${header_temp}" \
        "${src_root}" "${inline_state_temp}" >>"${output}"
    printf "\n" >>"${output}"

    if [ -n "${guard_expr}" ]; then
        printf "#endif /* %s */\n" "${guard_expr}" >>"${output}"
    fi
}

emit_header_unit() {
    resolve_unit "$1"
    guard_expr=$2

    if [ ! -f "${unit_path}" ]; then
        echo "Skip missing header: ${unit_path}" >&2
        return
    fi

    if [ -n "${guard_expr}" ]; then
        printf "\n#if %s\n" "${guard_expr}" >>"${output}"
    fi

    printf "\n/* ==== %s ==== */\n" "$1" >>"${output}"
    printf "#line 1 \"%s\"\n" "${unit_path}" >>"${output}"
    filter_local_includes "${unit_path}" "${header_temp}" \
        "${src_root}" "${inline_state_temp}" >>"${output}"
    printf "\n" >>"${output}"

    if [ -n "${guard_expr}" ]; then
        printf "#endif /* %s */\n" "${guard_expr}" >>"${output}"
    fi
}

emit_all_headers() {
    while IFS= read -r unit && IFS= read -r header_guard <&3; do
        [ -z "${unit}" ] && continue
        case "${unit}" in
            tests/_support/bindings/perl-attach-gnu.h|tests/_support/bindings/perl-attach-declspec.h)
                # Parser fixtures are input text, not compilable library headers.
                continue
                ;;
            tests/test-runner-amalgamation-defines.h)
                # Build products must not select test bodies in the library.
                continue
                ;;
            *.inc.h)
                # Include fragments are expanded inside their owning source.
                continue
                ;;
        esac

        case "${unit}" in
            converters/completion_embed.h)
                embedded_header="${build_root}/converters/completion_embed.h"
                if [ ! -f "${embedded_header}" ]; then
                    embedded_header="${build_root}/amalgamation/completion_embed.h"
                fi
                if [ -f "${embedded_header}" ]; then
                    emit_header_unit "${embedded_header}" \
                        "defined(BUILD_IMG2SIXEL)"
                fi
                ;;
            # Keep converter helper headers gated by the same feature macros
            # as their implementation units so partial builds (for example
            # BUILD_CLI in test_runner amalgamation) keep typedef contracts.
            converters/terminal-color.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_TERMINAL_COLOR) || defined(BUILD_TEST_0040_CLI_COLOR_JOB)"
                ;;
            converters/terminal-color-tty.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_TERMINAL_COLOR_TTY) || defined(BUILD_TEST_0040_CLI_COLOR_JOB)"
                ;;
            converters/terminal-color-job.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_TEST_0040_CLI_COLOR_JOB)"
                ;;
            converters/cli.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA) || defined(BUILD_CLI)"
                ;;
            converters/completion_utils.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA) || defined(BUILD_COMPLETION_UTILS)"
                ;;
            converters/path.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA) || defined(BUILD_PATH)"
                ;;
            converters/malloc_stub.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA) || defined(BUILD_MALLOC_STUB)"
                ;;
            converters/aborttrace.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA) || defined(BUILD_ABORTTRACE)"
                ;;
            converters/getopt_stub.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA)"
                ;;
            assessment/video.h)
                emit_header_unit "${unit}" "defined(BUILD_LSQA)"
                ;;
            assessment/assessment.h)
                emit_unit "${unit}" \
                    "defined(BUILD_LSQA) || defined(BUILD_ASSESSMENT)"
                ;;
            assessment/environment.h)
                emit_header_unit "${unit}" \
                    "defined(BUILD_LSQA) || defined(BUILD_ASSESSMENT)"
                ;;
            src/cms-curv.h|src/loader-libpng-chrm.h|src/loader-libpng-chrm-area.h)
                # Implementation helpers belong inside their consuming unit,
                # not in the unconditional production-library preamble.
                continue
                ;;
            tests/*.h)
                # Selection macros are derived from the actual include graph.
                # Emit the body once even when many selected tests share it.
                emit_header_unit "${unit}" "defined(${header_guard})"
                ;;
            include/sixel.h)
                public_header="${build_root}/include/sixel.h"
                if [ -f "${public_header}" ]; then
                    emit_header_unit "${public_header}" ""
                else
                    emit_header_unit "${unit}" ""
                fi
                ;;
            include/sixel_vulkan.h)
                # The public Vulkan header depends on the optional SDK.
                emit_header_unit "${unit}" \
                    "defined(HAVE_VULKAN) && !defined(HAVE_METAL)"
                ;;
            *)
                emit_header_unit "${unit}" ""
                ;;
        esac
    done <"${header_units_temp}" 3<"${header_guards_temp}"
}

emit_all_units() {
    while IFS= read -r unit && IFS= read -r guard <&3; do
        [ -z "${unit}" ] && continue

        case "${unit}" in
            tests/test-runner-amalgamation.c)
                # This wrapper includes the output we are generating.
                continue
                ;;
            gdk-pixbuf-loader/*.[cm]|tests/*.[cm])
                case "${unit}" in
                    *.inc.c)
                        # Include fragments are pulled by their parent C files.
                        continue
                        ;;
                esac
                emit_unit "${unit}" "defined(BUILD_${guard})"
                ;;
            converters/terminal-color.c)
                emit_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_TERMINAL_COLOR)"
                ;;
            converters/terminal-color-tty.c)
                emit_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_TERMINAL_COLOR_TTY)"
                ;;
            converters/terminal-color-job.c)
                emit_unit "${unit}" "defined(BUILD_IMG2SIXEL)"
                ;;
            src/threadpool.c)
                # The service registry also needs the serial implementation.
                # Only the worker pool is conditional inside this source.
                emit_unit "${unit}" ""
                ;;
            converters/cli.c|converters/completion_utils.c|converters/path.c|converters/malloc_stub.c|converters/aborttrace.c|converters/compat.c)
                emit_unit "${unit}" \
                    "defined(BUILD_IMG2SIXEL) || defined(BUILD_SIXEL2PNG) || defined(BUILD_LSQA) || defined(BUILD_${guard})"
                ;;
            assessment/video.c)
                emit_unit "${unit}" "defined(BUILD_LSQA)"
                ;;
            assessment/scielab.c|assessment/persistence.c)
                emit_unit "${unit}" \
                    "defined(BUILD_LSQA) || defined(BUILD_ASSESSMENT)"
                ;;
            assessment/color.c)
                emit_unit "${unit}" \
                    "defined(BUILD_LSQA) || defined(BUILD_ASSESSMENT) || defined(BUILD_COLOR)"
                ;;
            assessment/assessment.c)
                emit_unit "${unit}" "defined(BUILD_LSQA) || defined(BUILD_${guard})"
                ;;
            converters/img2sixel.c|converters/sixel2png.c|tools/jpegref.c|assessment/lsqa.c)
                emit_unit "${unit}" "defined(BUILD_${guard})"
                ;;
            src/dither.c)
                # libsixel.amalgamation may split this unit into a dedicated
                # object file to avoid compiler ICEs on very large sources.
                emit_unit "${unit}" \
                    "!defined(SIXEL_AMALGAMATION_SPLIT_DITHER)"
                ;;
            *)
                emit_unit "${unit}" ""
                ;;
        esac
    done <"${user_units_temp}" 3<"${unit_guards_temp}"
}

# Resolve test-header consumers transitively. The C preprocessor, rather than
# the generator, decides which selected tests are active. Keep bodies unique:
# repeating a shared fixture for every test greatly inflates OpenVMS input.
emit_test_header_selection() {
    awk -v root="${src_root}" -v headers="${header_temp}" \
        -v units="${user_units_temp}" -v guards="${unit_guards_temp}" \
        -v header_guards="${header_guards_temp}" '
function symbol(path) {
    return "SIXEL_AMALGAMATION_USE_HEADER_" header_id[path];
}
function scan(path,    file, line, name) {
    file = root "/" path;
    while ((getline line < file) > 0) {
        if (line !~ /^[ \t]*#[ \t]*include[ \t]*["<][^">]+[">]/)
            continue;
        name = line;
        sub(/^[^"<]*["<]/, "", name);
        sub(/[">].*/, "", name);
        sub(/^.*\//, "", name);
        if (name in paths) edge[path, ++count[path]] = paths[name];
    }
    close(file);
}
function select_header(path,    i) {
    if (seen[path] == owner) return;
    seen[path] = owner;
    if (path ~ /^tests\// && path !~ /\.inc\.h$/)
        print "#define " symbol(path) " 1 /* " path " */";
    for (i = 1; i <= count[path]; i++) select_header(edge[path, i]);
}
BEGIN {
    # Numeric identifiers avoid long common path prefixes exceeding the C99
    # significant-identifier limit. Generated runner inputs do not shift IDs.
    while ((getline line < ARGV[1]) > 0) {
        if (line != "tests/test-runner-amalgamation-defines.h")
            header_id[line] = ++header_count;
    }
    close(ARGV[1]);
    while ((getline line < headers) > 0) {
        split(line, fields, "\t");
        paths[fields[1]] = fields[2];
    }
    close(headers);
    for (name in paths) scan(paths[name]);
    while ((getline unit < units) > 0 && (getline guard < guards) > 0) {
        if (unit !~ /^tests\/.*\.[cm]$/ || unit ~ /\.inc\.c$/ ||
            unit == "tests/test-runner-amalgamation.c") continue;
        owner++;
        scan(unit);
        print "#if defined(BUILD_" guard ")";
        for (i = 1; i <= count[unit]; i++) select_header(edge[unit, i]);
        print "#endif";
    }
    close(units);
    close(guards);
}
{ print symbol($0) > header_guards }
' "${header_units_temp}" >>"${output}"
}

collect_license_blocks

emit_config_header() {
    config_path="${build_root}/config.h"

    if [ ! -f "${config_path}" ]; then
        echo "config.h is missing at ${config_path}" >&2
        echo "Run configure to generate config.h before building amalgamation." \
            >&2
        exit 1
    fi

    printf "\n/* ==== config.h ==== */\n" >>"${output}"
    printf "#line 1 \"%s\"\n" "${config_path}" >>"${output}"
    awk '
        /^[ \t]*#pragma[ \t]+once[ \t]*$/ {
            print "/* #pragma once */";
            next;
        }
        { print; }
    ' "${config_path}" >>"${output}"
    printf "\n" >>"${output}"
}

cat >"${output}" <<EOF_HEADER
/*
 * SPDX-License-Identifier: MIT
 *
 * This file is generated by tools/gen-amalgamation.sh.
 * Do not edit manually. Enable the amalgamation option to rebuild it.
 */
EOF_HEADER

if [ -s "${license_temp}" ]; then
    {
        printf "/* ==== Combined licenses ==== */\n"
        cat "${license_temp}"
    } >>"${output}"
fi

cat >>"${output}" <<'EOF_MACROS'

#if !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif
#if !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
/* DragonFly exposes its CPU-count query only in the default BSD namespace.
 * Do not introduce strict feature modes; preserve caller-selected modes. */
#if !defined(_POSIX_C_SOURCE) && !defined(__DragonFly__)
#define _POSIX_C_SOURCE 200809L
#endif
#if !defined(_XOPEN_SOURCE) && !defined(__DragonFly__)
#define _XOPEN_SOURCE 700
#endif
/* Read OpenVMS time types before the common preamble, then restore the
 * namespace so X/Open network declarations do not depend on hidden BSD types.
 * Preserve an extension mode explicitly selected by the caller. */
#if defined(__VMS) && !defined(_XOPEN_SOURCE_EXTENDED)
#define _XOPEN_SOURCE_EXTENDED 1
#include <time.h>
#undef _XOPEN_SOURCE_EXTENDED
#endif

#define SIXEL_AMALGAMATION 1
EOF_MACROS
printf '\n' >>"${output}"
emit_config_header
emit_test_header_selection
emit_all_headers
emit_all_units
rm -f "${header_temp}" "${header_units_temp}" \
    "${header_filter_units_temp}" "${existing_headers_temp}" \
    "${missing_headers_temp}" "${user_units_temp}" "${unit_guards_temp}" \
    "${license_temp}" "${license_units_temp}" "${inline_state_temp}" \
    "${header_guards_temp}"
