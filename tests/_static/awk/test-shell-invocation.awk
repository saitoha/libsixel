# Shell completion and TAP checker controls exercise shell code as their
# subject. Permit only their shell entry points and known script operands.
BEGIN {
    split("0043_trace_valid_background 0044_trace_background_engine " \
          "0045_trace_background_missing 0046_trace_background_event " \
          "0047_trace_background_path 0048_trace_background_source " \
          "0049_trace_background_destination 0050_trace_background_failure " \
          "0051_trace_background_extra_field", background)
    for (i in background)
        chrm["loader-png/chrm-background/" background[i] ".t"] = \
            "chrm-source-selection/0051_lcms2_16_file_bg_zero_icc_chrm_samples.t"
    chrm["loader-png/chrm-validation/0027_trace_valid_image.t"] = \
        "chrm-source-selection/0002_builtin_8_rgb_zero_icc_chrm_samples.t"
    chrm["loader-png/chrm-validation/0028_trace_extra_apply.t"] = \
        "chrm-source-selection/0002_builtin_8_rgb_zero_icc_chrm_samples.t"
    chrm["loader-png/chrm-validation/0029_trace_direct_extra_apply.t"] = \
        "chrm-matrix/0003_builtin_8_rgb_zero_gama_chrm_samples.t"
    chrm["loader-png/chrm-validation/0030_trace_none_extra_apply.t"] = \
        "chrm-matrix/0037_none_8_rgb_zero_gama_chrm_samples.t"
    chrm["loader-png/chrm-validation/0031_trace_grid_no_feature_skip.t"] = \
        "chrm-validation/0001_integer_grid_roundtrip.t"

    file = "example/0001_normal.t"
    shell_control("if test -n value; then echo yes; fi", "if")
    shell_control("  if\ttest 1 = 1; then :; fi", "if")
    shell_control("validate2 () { :; }", "validate2()")
    shell_control("function validate { :; }", "function")
    shell_control("printf '%s' 'if test; then' # validate()", "")
    shell_control("cat <<'EOF'\nif test -n abc; then :; fi\nEOF", "")
    shell_control("test -n value || { echo fail; exit 0; }", "")
    shell_control(". \"${TOP_SRCDIR}/helper.sh\"", ".")
    shell_control("source helper", "source")
    shell_control("./helper.sh", "./helper.sh")
    shell_control("trace=$(FLAG=1 sh helper.t)", "sh")
    shell_control("trace=\"$(/bin/dash helper)\"", "/bin/dash")
    shell_control("value=`sh helper`", "sh")
    shell_control("exec env FLAG=1 \"${SHELL-sh}\" helper", "${SHELL-sh}")
    shell_control("SIXEL_RUNTIME=sh \"${TEST_RUNNER_PATH}\"", "SIXEL_RUNTIME=sh")
    shell_control("export SIXEL_RUNTIME=/bin/sh", "SIXEL_RUNTIME=/bin/sh")
    shell_control("command -v bash", "")
    shell_control("printf '%s' 'source helper.sh' # sh helper.t", "")
    shell_control("printf '%s' '$(sh helper)'", "")
    shell_control("printf '%s' \"\\$(sh helper)\"", "")
    shell_control("cat <<'EOF'\nsh helper\nEOF", "")
    shell_control("value=$(test_runner --describe)", "")

    file = "tools/metal/0001_literal_escaping.t"
    shell_control("sh \"$TOP_SRCDIR/tools/embed-metal.sh\" - -", "")
    shell_control("sh \"$TOP_SRCDIR/tools/unrelated.sh\"", "sh")
    shell_control(". \"$TOP_SRCDIR/tools/embed-metal.sh\"", ".")
}

function allowed_shell(command, arg, second, third) {
    if (command == "bash" && arg == "--noprofile" && second == "--norc" &&
            third == "-c") {
        return file == "cli/completion/0019_completion_bash_icc_wordbreak.t" ||
               file == "cli/completion/0020_bash_colorspace_candidates.t"
    }
    if (command == "zsh" && arg == "-f" && second == "-c")
        return file == "cli/completion/0021_zsh_colorspace_candidates.t"
    if (file ~ /^tools\/tap\/00(0[1-9]|1[0-2])_(awk|shell)_(skip|todo)_(reason|word_boundary|end)\.t$/ &&
            command == "${SIXEL_TEST_CONFIG_SHELL}") {
        return arg == "$TOP_SRCDIR/tests/_support/tools/tap-directive.sh"
    }
    if (command == "sh" && arg == "$TOP_SRCDIR/tools/embed-metal.sh")
        return file == "tools/metal/0001_literal_escaping.t" ||
               file == "tools/metal/0002_literal_chunk_boundary.t"
    return command == "sh" && file in chrm &&
           arg == ("${TOP_SRCDIR}/tests/loader-png/" chrm[file])
}

function shell_command(word) {
    return word ~ /(^|\/)(sh|ash|bash|dash|ksh|mksh|zsh|fish|csh|tcsh|cmd|powershell|pwsh)(\.exe)?$/ ||
           word ~ /^\$(\{(SHELL|CONFIG_SHELL|SIXEL_TEST_CONFIG_SHELL|BASH)(:?[-+?=][^}]*)?\}|SHELL|CONFIG_SHELL|SIXEL_TEST_CONFIG_SHELL|BASH)$/
}

# Unquoted substitutions are split at parentheses by shell_words().
# Quoted substitutions and backticks can remain inside one token.
function scan_substitutions(raw,    i, ch, quote, rest, fragment, nested,
                             args, starts, ends, n, width) {
    if (raw !~ /\$\(|`/) return ""
    for (i = 1; i <= length(raw); i++) {
        ch = substr(raw, i, 1)
        if (ch == "\\" && quote != "\047") { i++; continue }
        if (quote == "\047") {
            if (ch == quote) quote = ""
            continue
        }
        if (ch == "\"" || ch == "\047") {
            if (quote == "") quote = ch
            else if (quote == ch) quote = ""
            continue
        }
        rest = substr(raw, i)
        if (match(rest, /^(\$\([^()]*\)|`[^`]*`)/)) {
            width = RLENGTH
            fragment = ch == "`" ? substr(rest, 2, width - 2) : \
                                   substr(rest, 3, width - 3)
            n = shell_words(fragment, args, starts, ends)
            nested = scan_words(args, n)
            if (nested != "") return nested
            i += width - 1
        }
    }
    return ""
}

function scan_words(words, count,    i, raw, word, nested, runtime,
                    command, wrapper, redirects) {
    command = 1
    for (i = 1; i <= count; i++) {
        raw = words[i]
        nested = scan_substitutions(raw)
        if (nested != "") return nested
        # Check shell structure even when the optional ShellCheck binary
        # is absent. Match only command positions, never quoted operands,
        # heredoc bodies or the text of diagnostics.
        if (command && raw ~ /^(if|elif|function)$/) return raw
        if (command && raw ~ /^[A-Za-z_][A-Za-z_0-9]*$/ && i + 2 <= count &&
                words[i + 1] == "(" && words[i + 2] == ")")
            return raw "()"
        if (raw ~ /^(;|;;|\||\|\||&|&&|\(|\)|\{|if|elif|then|else|do|while|until|!)$/) {
            command = 1
            wrapper = ""
            redirects = 0
            continue
        }
        if (raw ~ /^[<>]+$/) { redirects = 1; continue }
        if (redirects) { redirects = 0; continue }
        if (!command) continue
        word = unquote(raw)
        if (word ~ /^SIXEL_RUNTIME=/) {
            runtime = substr(word, length("SIXEL_RUNTIME=") + 1)
            if (shell_command(runtime) && !(runtime == "sh" && file in chrm))
                return word
        }
        if (word ~ /^[A-Za-z_][A-Za-z0-9_]*=/ ||
            (raw ~ /^[0-9]+$/ && words[i + 1] ~ /^[<>]/)) continue
        if (wrapper == "command" && word ~ /^-(v|V)$/) {
            command = 0
            continue
        }
        if (word ~ /^(exec|command|env|time|xargs|sudo|busybox|export|readonly)$/) {
            wrapper = word
            continue
        }
        if (wrapper != "" && word ~ /^-/) continue
        if ((word ~ /^(\.|source)$/ || shell_command(word) ||
             word ~ /\.(sh|t|bat|cmd|ps1)$/) &&
                !allowed_shell(word, unquote(words[i + 1]),
                               unquote(words[i + 2]), unquote(words[i + 3]))) {
            return word
        }
        command = 0
    }
    return ""
}

function inspect_tokens(logical, raw, number, words, starts, ends, count,
                        violation) {
    violation = scan_words(words, count)
    if (control) {
        if (violation != "") control_result = violation
        return
    }
    if (violation != "") {
        print FILENAME ":" number ": forbidden shell construct in TAP test: " violation
        failed = 1
    }
}

function shell_control(source, expected,    count, i, lines) {
    control = 1
    control_result = ""
    reset_shell()
    count = split(source, lines, "\n")
    for (i = 1; i <= count; i++)
        shell_line(lines[i] "\n", i)
    if (control_result != expected) {
        print "shell invocation control failed: " source
        failed = 1
    }
    control = 0
}

FNR == 1 {
    reset_shell()
    file = substr(FILENAME, length(root) + 2)
}

{ shell_line($0 "\n", FNR) }

END { exit failed }
