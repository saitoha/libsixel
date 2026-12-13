#!/bin/sh
# Check that Metal SIMD geometry admits 8, 16, and 32 lanes.
set -eux
echo '1..1'
set -v

awk '
# Width equality is valid for fast-path selection, which belongs in shaders.
# A host pipeline check must admit the whole supported range.
function rejects_width(code, width, excluded) {
    excluded = "((==|!=) *(8|16|32)|< *(16|32)|<= *(8|16)" \
        "|> *(8|16)|>= *(16|32))"
    return code ~ (width " *" excluded "[uUlL]*([^[:alnum:]_]|$)")
}

function host_violation(code, alias, rest) {
    if (rejects_width(code, "threadExecutionWidth *\\]?")) return 1
    rest = code
    while (match(rest, /[[:alpha:]_][[:alnum:]_]* *= *[^;]*threadExecutionWidth[^;]*;/)) {
        alias = substr(rest, RSTART, RLENGTH)
        sub(/ *=.*/, "", alias)
        rest = substr(rest, RSTART + RLENGTH)
        if (rejects_width(code, "(^|[^[:alnum:]_])" alias)) return 1
    }
    return 0
}

function shader_violation(code, layout, native_ops, width, lanes, fields, lane) {
    layout = "threads_per_simdgroup|simdgroups_per_threadgroup|simd_sum *\\( *1[uU]? *\\)"
    native_ops = "simdgroup_(load|store|multiply|multiply_accumulate) *\\("
    if (code ~ native_ops &&
            (code !~ /#if SIXEL_NATIVE_MATRIX/ ||
             code !~ /if *\( *simd_width *== *32u *\)/ ||
             code !~ /matrix_lookup_rgb8 *\(/)) {
        return "native matrix instructions need a checked 32-lane path and portable scores"
    }
    if (code ~ /threadgroup uchar candidates *\[ *(4|8) *\] *\[ *256 *\]/) {
        return "candidate storage must reserve one list per possible 8-lane group"
    }

    # Collectives with no lane addressing, such as a histogram reduction,
    # do not need a width. Check layout wherever a kernel names SIMD lanes.
    if (code ~ /thread_index_in_simdgroup|simdgroup_index_in_threadgroup|simd_shuffle/ &&
            code !~ layout &&
            code !~ /BLOCKCULL_FP32_(DIFFUSION|POSITIONAL)_GROUPS/ &&
            code !~ /simd_broadcast_first/) {
        return "lane addressing needs actual SIMD geometry"
    }
    lanes = code
    while (match(lanes, /[[:alpha:]_][[:alnum:]_]* *\[\[ *thread_index_in_simdgroup *\]\]/)) {
        split(substr(lanes, RSTART, RLENGTH), fields, /[ \[]/)
        lane = "(^|[^[:alnum:]_])" fields[1]
        lanes = substr(lanes, RSTART + RLENGTH)
        if (code ~ (lane " *== *(15|31)[uUlL]*([^[:alnum:]_]|$)")) {
            return "last-lane selection must use the actual SIMD width"
        }
        if (code ~ ("for *\\([^;]*= *" fields[1] " *;[^;]*;" \
                "[^)]*\\+= *(8|16|32)[uUlL]* *\\)")) {
            return "SIMD lane loops must stride by the actual width"
        }
    }
    width = code
    while (match(width, /[[:alpha:]_][[:alnum:]_]* *\[\[ *threads_per_simdgroup *\]\]/)) {
        split(substr(width, RSTART, RLENGTH), fields, /[ \[]/)
        width = substr(width, RSTART + RLENGTH)
        if (code ~ ("if *\\( *" fields[1] " *(< *16|< *32|!= *(8|16|32))[uUlL]* *\\)" \
                " *\\{? *return([^[:alnum:]_]|$)")) {
            return "shader cannot return solely because the SIMD width is 8, 16, or 32"
        }
    }
    return ""
}

function check(path, code, reason) {
    if (path ~ /\.metal$/) {
        reason = shader_violation(code)
    } else if (host_violation(code)) {
        reason = "dispatch cannot require a fixed SIMD width"
    } else if (path ~ /lookup-policy-(none|blockcull)-metal-8bit-host\.inc\.h$/ &&
            (code !~ /pipeline = native \? gpu_metal_lookup_pipeline\(/ ||
             code !~ /pipeline = gpu_metal_lookup_pipeline\((none|blockcull)_matrix_chunks,/)) {
        reason = "8-bit matrix dispatch must offer an ordinary Metal matrix pipeline"
    }
    if (reason != "") {
        print path ": " reason > "/dev/stderr"
        failed = 1
    }
}

BEGIN {
    if (!host_violation("if ([pipe threadExecutionWidth] != 32U) return;") ||
        !host_violation("width = pipe.threadExecutionWidth; if (width < 16) return;") ||
        host_violation("width = pipe.threadExecutionWidth; if (width < 8) return;") ||
        shader_violation("uint lane [[thread_index_in_simdgroup]]; f(lane);") == "" ||
        shader_violation("uint w [[threads_per_simdgroup]]; if (w != 32u) return;") == "" ||
        shader_violation("simdgroup_multiply(c, a, b);") == "" ||
        shader_violation("threadgroup uchar candidates[4][256];") == "" ||
        shader_violation("uint lane [[thread_index_in_simdgroup]]; " \
            "uint n [[threads_per_simdgroup]]; if (lane == 31u) f();") == "" ||
        shader_violation("uint lane [[thread_index_in_simdgroup]]; " \
            "uint n [[threads_per_simdgroup]]; for (i = lane; i < m; i += 32u) f();") == "" ||
        shader_violation("uint lane [[thread_index_in_simdgroup]]; " \
            "uint n [[threads_per_simdgroup]]; for (i = lane; i < m; i += n) f();") != "") {
        print "Metal SIMD width checker failed its controls" > "/dev/stderr"
        failed = 1
    }
}

FNR == 1 {
    if (NR != 1) check(path, source)
    path = FILENAME
    source = ""
    comment = 0
}

{
    line = $0
    # Remove comments before examining joined declarations and conditions.
    while (length(line) != 0) {
        if (comment) {
            end = index(line, "*/")
            if (!end) break
            comment = 0
            line = substr(line, end + 2)
        } else if (match(line, /\/\*|\/\//)) {
            source = source substr(line, 1, RSTART - 1) " "
            if (substr(line, RSTART, 2) == "//") break
            comment = 1
            line = substr(line, RSTART + 2)
        } else {
            source = source line
            break
        }
    }
    source = source " "
}

END {
    if (NR != 0) check(path, source)
    exit (failed || NR == 0)
}
' "$1"/src/*.metal "$1"/src/*.m "$1"/src/*.inc.h || {
    echo 'not ok 1 - Metal SIMD supports 8, 16, and 32 lanes'
    exit 0
}
echo 'ok 1 - Metal SIMD supports 8, 16, and 32 lanes'
exit 0
