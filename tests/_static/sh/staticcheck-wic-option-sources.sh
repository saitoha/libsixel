#!/bin/sh
# Policy: docs/testing/staticcheck.md
# Emit TAP for specialized decoder dependency source synchronization.

set -eu

src_root=${1:-}
status=0

echo "1..1"

test -n "$src_root" || {
    echo "not ok 1 - specialized decoder sources stay synchronized"
    echo "# source root argument is required"
    exit 1
}

awk '
/^libwicsixel_la_CPPFLAGS =/ { cppflags = 1 }
/^libwicsixel_la_CFLAGS =/ { cppflags = 0 }
cppflags && /-I\$\(top_srcdir\)\/src\// { source_include = 1 }
/^if SIXEL_ENABLE_THREADS/ { conditional = 1 }
!conditional && /src\/threading\.c/ { threading = 1 }
!conditional && /src\/options-registry\.c/ { registry = 1 }
!conditional && /src\/options\.c/ { options = 1 }
END { exit threading && registry && options && source_include ? 0 : 1 }
' "$src_root/wic/Makefile.am" || {
    echo "# WIC Autotools must include option sources and their private headers"
    status=1
}

awk '
/^if conf\.get\(.SIXEL_ENABLE_THREADS./ { conditional = 1 }
!conditional && /src\/threading\.c/ { threading = 1 }
!conditional && /src\/options-registry\.c/ { registry = 1 }
!conditional && /src\/options\.c/ { options = 1 }
END { exit threading && registry && options ? 0 : 1 }
' "$src_root/wic/meson.build" || {
    echo "# wic/meson.build must include threading.c, options.c and options-registry.c unconditionally"
    status=1
}

awk '
/^libsixelquicklookcore_a_SOURCES =/ { core = 1 }
core && /Sources\/SixelQuickLookStub\.c/ { stub = 1 }
core && /src\/options\.c/ { options = 1 }
END { exit stub && options ? 0 : 1 }
' "$src_root/quicklook-extension/Makefile.am" || {
    echo "# Quick Look Autotools core must include option parsing and trace hooks"
    status=1
}

awk '
/^srcs = files\(/ { core = 1 }
core && /Sources\/SixelQuickLookStub\.c/ { stub = 1 }
core && /src\/options\.c/ { options = 1 }
END { exit stub && options ? 0 : 1 }
' "$src_root/quicklook-extension/meson.build" || {
    echo "# Quick Look Meson core must include option parsing and trace hooks"
    status=1
}

awk '
/^sixel_test_environment_decoder_parallel_failure\(void\)/ {
    found = 1
}
END { exit found ? 0 : 1 }
' "$src_root/src/options.c" || {
    echo "# Quick Look option parser must provide the decoder failure hook"
    status=1
}

# Both standalone Quick Look builds must exclude the GPU decoder call.
for build_file in Makefile.am meson.build; do
    grep -Fq -- '-DSIXEL_DECODE_PIXELS_NO_GPU=1' \
        "$src_root/quicklook-extension/$build_file" || {
        echo "# Quick Look $build_file must select the CPU decoder"
        status=1
    }
done
awk '
/^#if/ {
    ++depth
    if ($0 == "#if defined(SIXEL_HAVE_DECODER_BAND_GPU)") guarded = depth
}
/^#endif/ {
    if (guarded == depth) guarded = 0
    --depth
}
/sixel_decoder_gpu_parse_columns\(/ { found = 1; missing = !guarded }
END { exit !found || missing }
' "$src_root/src/decoder-parallel.c" || {
    echo '# Parallel decoder must guard the call to the GPU implementation'
    status=1
}

test "$status" -eq 0 || {
    echo "not ok 1 - specialized decoder sources stay synchronized"
    exit 1
}

echo "ok 1 - specialized decoder sources stay synchronized"
exit 0
