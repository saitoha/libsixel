#!/bin/sh
# Verify the source-level OpenVMS compatibility boundaries.
# Policy: docs/misc/platforms/openvms.md
# Coverage: OV-01 OV-02 OV-03 OV-04 OV-05 OV-07 OV-08 OV-09 OV-10 OV-11 OV-12 OV-14 OV-17
# Coverage: OV-20 OV-22

# Named tests form the OpenVMS compatibility ledger: each records a specific
# RMS record, native exit-status, or GNV I/O workaround, not suite coverage.

set -eu
source_files_helper=$(CDPATH='' cd -- "${0%/*}" && pwd -P)/list-source-files.sh

src_root=$1
record_fixture_ledger="$src_root/tests/_static/data/openvms-record-fixtures.tsv"
failed=0

fail()
{
    echo "# $*" >&2
    failed=1
}

require_fixed()
{
    pattern=$1
    path=$2

    test -f "$src_root/$path" || {
        fail "missing compatibility file: $path"
        return
    }
    grep -F -- "$pattern" "$src_root/$path" >/dev/null 2>&1 ||
        fail "$path is missing: $pattern"
}

echo "1..1"

# The converter preflight runs before the guest has built test_runner.
# Check the same revision's list here, before paying for a VM build.
awk -v root="$src_root/tests/" '
    !/^([[:alnum:]_-]+\/)+[[:alnum:]_-]+\.t$/ || seen[$0]++ {
        print "# invalid or duplicate OpenVMS preflight path: " $0
        failed = 1
        next
    }
    {
        path = root $0
        count = 0
        while ((status = (getline line < path)) > 0) {
            count++
            if (line !~ /^[[:space:]]*#/ && line ~ /TEST_RUNNER_PATH/) {
                print "# OpenVMS preflight requires test_runner: " $0
                failed = 1
                break
            }
        }
        close(path)
        if (status < 0 || !count) {
            print "# missing or empty OpenVMS preflight test: " $0
            failed = 1
        }
    }
    END { exit (failed || !NR) }
' "$src_root/tests/_static/data/openvms-preflight.txt" ||
    fail "OpenVMS preflight requires a nonempty list of converter tests"

# Inspect maintained sources, including TAP, Make and Meson inputs. The
# scanner joins continued lines and ignores comments, but does not attempt
# data-flow analysis of dynamically constructed filenames.
stream_scanner="$src_root/tests/_static/awk/native-stream-paths.awk"
awk -v selftest=1 -f "$stream_scanner" </dev/null ||
    fail "native stream path scanner self-test failed"
sh "$source_files_helper" "$src_root/src" "$src_root/include" "$src_root/converters" "$src_root/assessment" "$src_root/tools" "$src_root/tests" "$src_root/build-aux" "$src_root/examples" "$src_root/openvms" --name '*.c' --name '*.h' --name '*.cc' --name '*.cpp' --name '*.m' --name '*.t' --name '*.sh' --name '*.bash' --name '*.am' --name '*.mk' --name '*.in' --name 'meson.build' --name 'Makefile' --exec awk -f "$stream_scanner"||
    fail "native file paths must not depend on Unix stream aliases"
awk -f "$stream_scanner" "$src_root/Makefile.am" \
    "$src_root/meson.build" "$src_root/configure.ac" ||
    fail "top-level build inputs use a native stream alias"

openvms_detect_line=$(awk '/^sixel_openvms_mode=no$/ { print NR; exit }' \
    "$src_root/configure.ac")
canonical_host_line=$(awk '/^AC_CANONICAL_HOST$/ { print NR; exit }' \
    "$src_root/configure.ac")
test -n "$openvms_detect_line" && test -n "$canonical_host_line" &&
    test "$openvms_detect_line" -lt "$canonical_host_line" ||
    fail "configure must detect OpenVMS before AC_CANONICAL_HOST"

# A newly allocated memo is private until configure completes. An atomic
# store here takes one fallback mutex per slot on the VSI C compiler.
require_fixed 'sixel_atomic_init_i32(&tree->memo[index],' \
    src/lookup-vptree-8bit.c

require_fixed \
    "ac_executable_extensions=\".exe \$ac_executable_extensions\"" configure.ac
require_fixed 'ac_check_headers_parallel_max=1' configure.ac
require_fixed 'ac_check_funcs_parallel_max=1' configure.ac
require_fixed 'CPU_COUNT=1' configure.ac
require_fixed 'ac_config_status_jobs=""' configure.ac
require_fixed 'enable_dependency_tracking=no' configure.ac
require_fixed 'openvms/gnv-ar.sh' configure.ac
require_fixed 'openvms/gnv-cc.sh' configure.ac
require_fixed 'openvms/gnv-rm.sh' configure.ac
require_fixed 'if ($[0] !~ /\\$/)' configure.ac

require_fixed 'LS_OPENVMS_BUILD_MAKEFLAGS = -j1 V=1' Makefile.am
require_fixed 'OPENVMS_TEST_JOBS ?= 1' tests/Makefile.am
require_fixed "for obj in \$(libsixel_la_OBJECTS); do" src/Makefile.am

openvms_link_count=$(grep -hF \
    "gnv-link-program.sh -o \$@" \
    "$src_root/converters/Makefile.am" \
    "$src_root/assessment/Makefile.am" \
    "$src_root/tools/Makefile.am" \
    "$src_root/tests/Makefile.am" | awk 'END { print NR }')
test "$openvms_link_count" -eq 7 ||
    fail "expected 7 native OpenVMS program-link overrides, found $openvms_link_count"
# The developer measurement tool must use the same native linker path.
# shellcheck disable=SC2016
require_fixed 'progressive_study_LINK = $(SHELL) $(top_srcdir)/openvms/gnv-link-program.sh -o $@' \
    tools/Makefile.am

/bin/sh "$src_root/openvms/gnv-ar.sh" /bin/sh -c \
    'printf "%s\n" "%LIBRAR-W-COMCOD, warning"; exit 3' >/dev/null ||
    fail "gnv-ar.sh did not accept a warning-only condition"
if /bin/sh "$src_root/openvms/gnv-ar.sh" /bin/sh -c \
    'printf "%s\n" "%LIBRAR-E-FAILED, error"; exit 2' >/dev/null 2>&1; then
    fail "gnv-ar.sh accepted an error condition"
fi

/bin/sh "$src_root/openvms/gnv-cc.sh" /bin/sh -c \
    'printf "%s\n" "%CC-W-WARN, warning"; exit 3' >/dev/null ||
    fail "gnv-cc.sh did not accept a warning-only condition"
if /bin/sh "$src_root/openvms/gnv-cc.sh" /bin/sh -c \
    'printf "%s\n" "error: rejected"; exit 2' >/dev/null 2>&1; then
    fail "gnv-cc.sh accepted an error condition"
fi

missing_path="$src_root/tests/_static/openvms-rm-missing"
false_bin=$(command -v false)
test ! -e "$missing_path" || fail "static-check sentinel unexpectedly exists"
GNV_RM="$false_bin" /bin/sh "$src_root/openvms/gnv-rm.sh" -f \
    "$missing_path" ||
    fail "gnv-rm.sh did not ignore a missing forced-removal operand"

require_fixed '%ILINK-W-NUDFSYMS' openvms/gnv-link-program.sh
require_fixed '%ILINK-W-USEUNDEF' openvms/gnv-link-program.sh
require_fixed "if test -f \"\$out\"; then" openvms/gnv-link-program.sh
require_fixed "die \"unsupported link argument: \$arg\"" \
    openvms/gnv-link-program.sh
if TMPDIR="${TMPDIR:-/tmp}" /bin/sh \
        "$src_root/openvms/gnv-link-program.sh" \
        -o libsixel-openvms-staticcheck.exe unsupported-link-input \
        >/dev/null 2>&1; then
    fail "gnv-link-program.sh accepted an unsupported argument"
fi
if TMPDIR="${TMPDIR:-/tmp}" /bin/sh \
        "$src_root/openvms/gnv-link-program.sh" -o \
        libsixel-openvms-staticcheck.exe >/dev/null 2>&1; then
    fail "gnv-link-program.sh accepted a link with no inputs"
fi

require_fixed '0x10000000' converters/img2sixel.c
require_fixed 'IMG2SIXEL_OPENVMS_INHIBIT_MSG | 2' converters/img2sixel.c
require_fixed 'IMG2SIXEL_OPENVMS_INHIBIT_MSG | 4' converters/img2sixel.c
require_fixed '0x10000000' converters/sixel2png.c
require_fixed 'SIXEL2PNG_OPENVMS_INHIBIT_MSG | 2' converters/sixel2png.c
require_fixed 'SIXEL2PNG_OPENVMS_INHIBIT_MSG | 4' converters/sixel2png.c
require_fixed 'SIXEL_TEST_MAX_MAPPED_ERROR_STATUS=4' \
    build-aux/lso-tap-driver.sh.in

# Exercise the actual emitted wrapper, including GNV's native-image exec
# behavior: exec can run the image and return to the remaining shell source.
# A comparison must run exactly once and preserve all three cmp outcomes.
cmp_wrapper=$(awk '
    $0 == "top_builddir=${TOP_BUILDDIR-}" { copying = 1 }
    copying && $0 == "EOF" { exit }
    copying {
        gsub(/exec "\$real_cmp"/, "gnv_exec \"$real_cmp\"")
        print
    }
' "$src_root/build-aux/lso-tap-driver.sh.in")
test -n "$cmp_wrapper" || fail "OpenVMS cmp wrapper body is missing"

check_cmp_wrapper()
{
    cmp_expected=$1
    cmp_expected_status=$2
    shift 2
    cmp_status=0
    cmp_actual=$(TOP_BUILDDIR="$src_root" \
        CMP_PROBE_STATUS="$cmp_expected_status" /bin/sh -c '
        gnv_exec() { "$@"; }
        probe_cmp() {
            printf "%s\n" "$PWD" "$@"
            return "$CMP_PROBE_STATUS"
        }
        real_cmp=probe_cmp
    '"$cmp_wrapper" sh "$@") || cmp_status=$?
    test "$cmp_status" -eq "$cmp_expected_status" ||
        fail "OpenVMS cmp wrapper changed status $cmp_expected_status"
    test "$cmp_actual" = "$cmp_expected" ||
        fail "OpenVMS cmp wrapper repeated a comparison or changed operands"
}

# Autotools can retain /build/.. in abs_top_srcdir.  cd normalizes PWD, so
# resolve the expected directory while still probing the original operands.
cmp_absolute_dir=$(CDPATH='' cd "$src_root/tests" && pwd)
for cmp_probe_status in 0 1 2; do
    cmp_relative=$(printf '%s\n' "$PWD" -s 'first file' 'second file')
    check_cmp_wrapper "$cmp_relative" "$cmp_probe_status" \
        -s 'first file' 'second file'
    cmp_absolute=$(printf '%s\n' "$cmp_absolute_dir" \
        -s 'first file' '../second file')
    check_cmp_wrapper "$cmp_absolute" "$cmp_probe_status" \
        -s "$src_root/tests/first file" "$src_root/second file"
done

# GNV can add a record newline when cat reads a binary fixture or a converter
# writes through redirected stdout. These tests compare actual file bytes.
for output_test in \
    "$src_root"/tests/cli/img2sixel/003[89]_outfile_*.t \
    "$src_root"/tests/cli/img2sixel/004[0-4]_outfile_*.t \
    "$src_root"/tests/cli/img2sixel/0054_png_outfile_reject_stdin_file.t \
    "$src_root"/tests/cli/progressive/001[56]_*.t
do
    test_path=${output_test#"$src_root/"}
    # shellcheck disable=SC2016
    require_fixed 'dd if="$fixture" of=' "$test_path"
    # shellcheck disable=SC2016
    require_fixed '"$SIXEL_TEST_COMPARE" -s ' "$test_path"
    if grep -E '^[[:space:]]*cat[[:space:]].*>' "$output_test" >/dev/null; then
        fail "$test_path must seed its file without GNV text conversion"
    fi
done

progressive_override=tests/cli/progressive/0017_icc_overrides_keep_outfile.t
progressive_named=tests/cli/progressive/0018_progressive_named_outfile.t
# shellcheck disable=SC2016
require_fixed '-o "${ARTIFACT_LOCAL_DIR}/expected"' "$progressive_override"
# shellcheck disable=SC2016
require_fixed '-o "$expected"' "$progressive_named"
for test_path in "$progressive_override" "$progressive_named"; do
    # shellcheck disable=SC2016
    require_fixed '"$SIXEL_TEST_COMPARE" -s ' "$test_path"
    if grep -E '>[[:space:]]*"[^"]*expected"' \
            "$src_root/$test_path" >/dev/null; then
        fail "$test_path must capture its reference through a named output"
    fi
done

# RMS can deny a writer open while redirected stdin holds the same file.
# Keep both the pre-open alias check and the opened-descriptor check.
awk '
    /^sixel_encoder_open_sixel_outfile\(/ { output = 1 }
    output && /^}/ { exit }
    output && /^#if defined\(LIBSIXEL_OPENVMS\)/ { vms = 1 }
    output && /^#endif/ { vms = 0 }
    vms && /sixel_encoder_check_outfile_inputs\(encoder, -1, path\)/ &&
        !opened { precheck = 1 }
    vms && precheck && /if \(SIXEL_FAILED\(status\)\)/ { reject = 1 }
    vms && reject && /return status;/ { rejected = 1 }
    output && /fd = sixel_compat_open\(/ { opened = rejected ? 1 : -1 }
    opened == 1 &&
        /sixel_encoder_check_outfile_inputs\(encoder, fd, path\)/ {
        descriptor = 1
    }
    descriptor && /SIXEL_SUCCEEDED\(status\).*sixel_compat_truncate_output/ {
        guarded = 1
    }
    END { exit !guarded }
' "$src_root/src/encoder.c" ||
    fail "OpenVMS output must reject aliases before open and recheck before truncation"

# A GNV mailbox can report bytes and EOF together. Preserve those bytes and
# leave the loop without asking the C runtime to read again.
awk '
    /^sixel_chunk_from_file\(/ { chunk = 1 }
    chunk && /^}/ { exit }
    chunk && /n = fread\(/ { read_bytes = 1 }
    read_bytes && /at_eof = feof\(f\);/ { eof = 1 }
    eof && /pchunk->size \+= n;/ { saved = 1 }
    saved && /if \(n == 0 \|\| at_eof\)/ { finished = 1 }
    finished && /^[[:space:]]*break;/ { stopped = 1 }
    END { exit !stopped }
' "$src_root/src/chunk.c" ||
    fail "image input must save the final bytes and stop once fread reports EOF"

require_fixed 'extern void __posix_exit(int);' \
    tests/test_runner.c
require_fixed '__posix_exit(status);' \
    tests/test_runner.c
main_unmapped_return_count=$(awk '
    /^main\(int argc, char \*\*argv\)$/ { in_main = 1 }
    in_main && /^[[:space:]]*return / &&
        $0 !~ /test_runner_process_exit_status/ { count++ }
    END { print count + 0 }
' "$src_root/tests/test_runner.c")
test "$main_unmapped_return_count" -eq 0 ||
    fail "test_runner main retains an unmapped OpenVMS process return"
require_fixed "tr -d '\\n' <\"\${out_file}\" | \"\${CKSUM:-cksum}\"" \
    tests/encoder/planning/0013_pipeline_gpu_force_reject_no_dcs.t
require_fixed 'SIXEL_TEST_MAX_MAPPED_ERROR_STATUS-3' \
    tests/decoder/parser/0122_issue220_dcs_signed_integer_overflow.t
for retry_test in \
    tests/cli/palette-stage-options/0042_option_matching_palette_exact_float_retry_rejected.t \
    tests/cli/palette-stage-options/0044_option_matching_palette_kcenter_exact_retry_rejected.t
do
    require_fixed 'SIXEL_TEST_MAX_MAPPED_ERROR_STATUS-3' "$retry_test"
done
for palette_test in \
    tests/palette/dispatch/0002_palette_worker_init_fallback.t \
    tests/palette/dispatch/0003_palette_worker_sample_fallback.t \
    tests/palette/dispatch/0004_palette_worker_thread_fallback.t \
    tests/palette/dispatch/0005_palette_worker_conversion_fallback.t \
    tests/palette/dispatch/0006_palette_worker_build_fallback.t
do
    require_fixed 'tests/data/inputs/snake_64.png' "$palette_test"
    if grep -F 'images/snake.png' "$src_root/$palette_test" >/dev/null 2>&1; then
        fail "$palette_test uses an RMS-hostile full-size output fixture"
    fi
done

require_fixed 'tests/data/inputs/mapfile/* -text' .gitattributes
# Captures used by image assertions must retain every byte even when a
# SIXEL packet exceeds the GNV shell-created RMS record-size limit.
for capture_test in \
    tests/cli/lookup-options/0026_lookup_5bit_shared_instance_image_regression.t \
    tests/cli/lookup-options/0027_lookup_6bit_shared_instance_image_regression.t \
    tests/cli/option-syntax/0085_threading_load_image_regression.t \
    tests/cli/option-syntax/0088_threading_prepare_workers_image_regression.t
do
    # Match shell source, not values from this checker environment.
    # shellcheck disable=SC2016
    require_fixed '-o "${short_output}"' "$capture_test"
    # shellcheck disable=SC2016
    require_fixed '-o "${env_output}"' "$capture_test"
done
for capture_test in \
    tests/loader-jpeg/gray/0001_lsqa_format_grayscale.t \
    tests/loader-png/decode/0001_lsqa_format_rgb.t \
    tests/loader-jpeg/decode/0002_loader_builtin_jpeg_ycbcr_12bit_seq420_r0_expected_lsqa.t \
    tests/loader-jpeg/decode/0005_loader_builtin_jpeg_rgb_8bit_seq444_r0_expected_lsqa.t \
    tests/loader-jpeg/decode/0006_loader_builtin_jpeg_ycbcr_8bit_seq444_r0_expected_lsqa.t \
    tests/loader-jpeg/decode/0007_loader_builtin_jpeg_ycbcr_8bit_prog420_r0_expected_lsqa.t \
    tests/loader-jpeg/cmyk/0001_loader_builtin_jpeg_cmyk_8bit_seq444_r0_expected_lsqa.t \
    tests/loader-jpeg/cmyk/0002_loader_builtin_jpeg_ycck_8bit_seq444_r0_expected_lsqa.t \
    tests/loader-jpeg/decode/0008_loader_builtin_jpeg_embedded_esrgb_cms0_expected_lsqa.t \
    tests/loader-jpeg/decode/0009_loader_builtin_jpeg_embedded_esrgb_nolcms_cms1_expected_lsqa.t \
    tests/loader-jpeg/cmyk/0003_loader_builtin_jpeg_cmyk_12bit_seq444_r0_expected_lsqa.t \
    tests/loader-jpeg/cmyk/0005_loader_builtin_jpeg_ycck_12bit_seq444_r0_expected_lsqa.t
do
    # shellcheck disable=SC2016
    require_fixed '-o "${output_sixel}"' "$capture_test"
done
test -f "$record_fixture_ledger" ||
    fail "OpenVMS record-fixture ledger is missing"
tab=$(printf '\t')
while IFS="$tab" read -r fixture_path fixture_cksum fixture_size; do
    case "$fixture_path" in
        ''|'#'*) continue ;;
    esac
    test -f "$src_root/$fixture_path" || {
        fail "OpenVMS record fixture is missing: $fixture_path"
        continue
    }
    fixture_actual=$("${CKSUM:-cksum}" "$src_root/$fixture_path")
    read -r fixture_actual_cksum fixture_actual_size fixture_actual_path <<EOF
$fixture_actual
EOF
    : "$fixture_actual_path"
    test "$fixture_actual_cksum" = "$fixture_cksum" &&
        test "$fixture_actual_size" = "$fixture_size" ||
        fail "OpenVMS record fixture changed: $fixture_path"
    fixture_name=${fixture_path##*/}
    grep -R -F -- "$fixture_name" "$src_root/tests/palette/mapfile-io" \
        >/dev/null 2>&1 ||
        fail "OpenVMS record fixture is not owned by a mapfile test: $fixture_path"
done < "$record_fixture_ledger"

for mapfile_test in \
    tests/palette/mapfile-io/0016_mapfile_import_act_accepts_zero_color_count.t \
    tests/palette/mapfile-io/0080_mapfile_export_act_exact_layout.t \
    tests/palette/mapfile-io/0081_mapfile_import_act_768_exact.t \
    tests/palette/mapfile-io/0083_mapfile_import_jasc_lf.t \
    tests/palette/mapfile-io/0084_mapfile_import_jasc_cr.t \
    tests/palette/mapfile-io/0085_mapfile_import_jasc_crlf.t \
    tests/palette/mapfile-io/0086_mapfile_export_riff_exact_layout.t \
    tests/palette/mapfile-io/0087_mapfile_import_riff_exact_entries.t \
    tests/palette/mapfile-io/0089_mapfile_import_gpl_lf.t \
    tests/palette/mapfile-io/0090_mapfile_import_gpl_cr.t \
    tests/palette/mapfile-io/0091_mapfile_import_gpl_crlf.t \
    tests/palette/mapfile-io/0093_mapfile_import_pal_rejects_utf32_le_bom.t \
    tests/palette/mapfile-io/0094_mapfile_import_gpl_rejects_utf32_be_bom.t \
    tests/palette/mapfile-io/0097_mapfile_import_pal_trims_spaces_and_tabs.t \
    tests/palette/mapfile-io/0099_mapfile_import_gpl_trims_spaces_and_tabs.t \
    tests/palette/mapfile-io/0100_mapfile_import_pal_rejects_fourth_numeric_token.t \
    tests/palette/mapfile-io/0101_mapfile_import_riff_skips_padded_unknown_chunk.t \
    tests/palette/mapfile-io/0102_mapfile_import_pal_extension_detects_riff.t \
    tests/palette/mapfile-io/0103_mapfile_import_pal_prefix_detects_riff.t \
    tests/palette/mapfile-io/0119_mapfile_export_act_stdout_exact.t
do
    require_fixed 'tests/data/inputs/mapfile/' "$mapfile_test"
done
# This is a literal shell fragment asserted in the target test.
# shellcheck disable=SC2016
require_fixed '| cmp - "${expected_palette}"' \
    tests/palette/mapfile-io/0119_mapfile_export_act_stdout_exact.t
# shellcheck disable=SC2016
if grep -F '>"${actual_palette}"' \
        "$src_root/tests/palette/mapfile-io/0119_mapfile_export_act_stdout_exact.t" \
        >/dev/null 2>&1; then
    fail "ACT stdout test materializes an RMS-sensitive comparison file"
fi
# These are literal shell fragments asserted in the target tests.
# shellcheck disable=SC2016
require_fixed 'stat -c %s "${actual_palette}"' \
    tests/palette/mapfile-io/0107_mapfile_export_riff_256_color_fields.t
# shellcheck disable=SC2016
require_fixed 'od -An -tx1 -j20 -N4 "${actual_palette}"' \
    tests/palette/mapfile-io/0107_mapfile_export_riff_256_color_fields.t
# shellcheck disable=SC2016
require_fixed 'stat -c %s "${actual_palette}"' \
    tests/palette/mapfile-io/0109_mapfile_export_act_256_color_count.t
# shellcheck disable=SC2016
require_fixed 'od -An -tx1 -j768 -N4 "${actual_palette}"' \
    tests/palette/mapfile-io/0109_mapfile_export_act_256_color_count.t
# shellcheck disable=SC2016
require_fixed '-o/dev/null "${snake_gray_png}"' \
    tests/palette/mapfile-application/0100_grayscale_png_with_palette.t
if grep -F 'target_sixel=' \
        "$src_root/tests/palette/mapfile-application/0100_grayscale_png_with_palette.t" \
        >/dev/null 2>&1; then
    fail "grayscale palette smoke test retains an unobserved SIXEL artifact"
fi

test "$failed" -eq 0 || {
    echo "not ok 1 - OpenVMS compatibility boundaries are preserved"
    exit 1
}

echo "ok 1 - OpenVMS compatibility boundaries are preserved"
exit 0
