# Test results must follow events or controlled clocks. Review real clocks
# at their source, including CPU timers used to compare two implementations.
# Keep exceptions local to the operation, never to a whole test directory.
function rule(path, s, native) {
    if (native) {
        # WIC prints setup and teardown metrics after observing COM state.
        if (path ~ /\/extension\/wic-installed\/lifetime-probe\.c$/ &&
            s ~ /^ *QueryPerformanceCounter\(&(start|setup|observation|end)\); *$/)
            return ""
        # Only these existing PTY watchdogs observe the system clock.
        if (s ~ /(^|[^[:alnum:]_])(clock|clock_gettime|gettimeofday|timespec_get|sixel_timer_monotonic|QueryPerformanceCounter|GetTickCount(64)?|mach_absolute_time)[ \t]*(\(|$)/ &&
            !(path ~ /\/(cli\/img2sixel\/0033_stdin_interrupt|_support\/cli\/0038_cli_color_tty|_support\/cli\/0039_cli_color_auto)\.c$/ &&
              s ~ /^ *(if \()?clock_gettime\(CLOCK_MONOTONIC, &now\)(;| != 0\) \{) *$/))
            return "real clock in test"
        if (s ~ /(^|[^[:alnum:]_])time[ \t]*\([ \t]*(NULL|0)[ \t]*\)/ ||
            s ~ /(steady_clock|high_resolution_clock|system_clock)::now[ \t]*\(/)
            return "real clock in test"
        # Ignoring a timed wait turns the condition into a polling delay.
        if (s ~ /(^[ \t]*|\(void\)[ \t]*)(sixel|pthread)_cond_timedwait[ \t]*(\(|$)/)
            return "discarded timed wait"
        # Queue polling observes FIONREAD. The runner also provides delay
        # primitives for external callers. Ban their use in tests below.
        if (path ~ /\/cli\/img2sixel\/0033_stdin_interrupt\.c$/ &&
            s ~ /^ *\(void\)select\(0, NULL, NULL, NULL, &timeout\); *$/)
            return ""
        if (path ~ /(^|\/)tests\/test_runner\.c$/ &&
            s ~ /^ *(Sleep\(\(DWORD\)parsed_delay\)|sleep_status = nanosleep\(&delay, &remain\)); *$/)
            return ""
        if (s ~ /(^|[^[:alnum:]_])(p?select|poll)[ \t]*\([ \t]*(0|NULL)[ \t]*,/)
            return "delay without a readiness event"
    } else {
        # Marker polling and a diagnostic sampler never decide pass/fail
        # from the delay. No other sleep in those files is exempt.
        if (path ~ /(^|\/)tests\/meson-python-tap-wrapper\.sh$/ && s ~ /^ *sleep 0\.05 *$/)
            return ""
        if (path ~ /\/encoder\/indexed\/0184_core_gpu_body\.t$/ && s ~ /^ *sleep 60 & *$/)
            return ""
        # AWK regular expressions can name the options as data.
        if (path !~ /\.awk$/ && s ~ /--(sigint-run|win32-ctrl-break-run)([^-[:alnum:]_]|$)/)
            return "fixed-delay signal delivery"
        if (s ~ /(^|[;|&({]|(then|do|command|exec|if|while|until)[ \t]+)[ \t]*(\/[[:alnum:]_.\/-]+\/)?(sleep|usleep|Start-Sleep)[ \t]/)
            return "fixed delay"
    }
    if (s ~ /(^|[^[:alnum:]_])(sleep|usleep|nanosleep|clock_nanosleep|sixel_sleep|sleep_ms|sleep_for|sleep_until|Sleep|SleepEx|setTimeout)[ \t]*(\(|$)/)
        return "fixed delay"
    if (s ~ /(^|[^[:alnum:]_])(elapsed(_[a-z]+)?|duration_(ms|us|ns|seconds))(\[[^]]+\])?[ \t]*(<=?|>=?|-lt|-gt|-le|-ge)[ \t]*[.0-9]/ ||
        s ~ /(^|[^[:alnum:]_])(end|finish|stop)[ \t]*-[ \t]*start(ed)?[ \t]*[)]?[ \t]*[<>]/ ||
        s ~ /(now|monotonic|perf_counter|time)\(\)[ \t]*-[ \t]*[[:alnum:]_]+[ \t]*[<>]/)
        return "elapsed-time assertion"
    return ""
}

# Skip C strings and comments, including block comments across source lines.
function code(s,    out) {
    while (length(s)) {
        if (block) {
            if (!match(s, /\*\//)) return out
            block = 0
        } else {
            if (!match(s, /\/[*\/]|"([^"\\]|\\.)*"|'([^'\\]|\\.)*'/)) return out s
            out = out substr(s, 1, RSTART - 1) " "
            if (substr(s, RSTART, 2) == "//") return out
            block = (substr(s, RSTART, 2) == "/*")
        }
        s = substr(s, RSTART + RLENGTH)
    }
    return out
}

function inspect(path, s,    native) {
    native = (path ~ /\.(c|h|cc|cpp|hpp|m|mm)$/)
    if (native && (block || index(s, "/") || index(s, "\""))) s = code(s)
    if (s !~ /[sS]leep|clock|[tT]ime|elapsed|duration_|now\(|select|poll|monotonic|perf_counter|sigint-run|ctrl-break-run|GetTickCount|QueryPerformanceCounter|start/) return ""
    if (!native) {
        sub(/(^|[ \t])#.*/, "", s)
        # Keep common quoted shell operands before discarding diagnostics.
        gsub(/["']--sigint-run["']/, "--sigint-run", s)
        gsub(/["']--win32-ctrl-break-run["']/, "--win32-ctrl-break-run", s)
        gsub(/"\$\{?(elapsed(_[a-z]+)?|duration_(ms|us|ns|seconds))\}?"/, "elapsed", s)
        gsub(/"([^"\\]|\\.)*"|'[^']*'/, " ", s)
    }
    return rule(path, s, native)
}

function fixture(file, line, reject) {
    if ((inspect("/tests/" file, line) != "") != reject) {
        print "test timing self-check failed: " line
        bad = 1
    }
}
BEGIN {
    if (selftest) {
        fixture("probe.t", "run & sleep 0.1", 1)
        fixture("probe.py", "time.sleep(0.25)", 1)
        fixture("probe.c", "start = clock();", 1)
        fixture("probe.c", "start = sixel_timer_monotonic();", 1)
        fixture("probe.c", "start = time(NULL);", 1)
        fixture("probe.py", "assert duration_ms < 100", 1)
        fixture("probe.c", "if (color_tty_now() - started > 0.25)", 1)
        fixture("probe.c", "Sleep(50);", 1)
        fixture("probe.c", "select(0, NULL, NULL, NULL, &delay);", 1)
        fixture("probe.t", "test_runner --sigint-run 50", 1)
        fixture("probe.t", "test_runner --sigint-run-until token", 0)
        fixture("probe.c", "/* sleep(1); */ wait_for_event();", 0)
        fixture("probe.c", "sixel_cond_timedwait(&cond, &mutex, 1);", 1)
        fixture("probe.c", "(void)sixel_cond_timedwait(&cond, &mutex, 1);", 1)
        fixture("probe.c", "if (sixel_cond_timedwait(&cond, &mutex, 5000))", 0)
        fixture("probe.py", "ready.wait(timeout=5)", 0)
        fixture("probe.t", "test \"$elapsed_ms\" -lt 250", 1)
        fixture("probe.t", "echo 'sleep 1' # sleep 1", 0)
        fixture("probe.c", "if ((finish - start) < 0.25)", 1)
        fixture("probe.c", "printf(\"sleep(1)\");", 0)
        exit
    }
}
FNR == 1 { block = 0 }
{
    reason = inspect(FILENAME, $0)
    if (reason != "") {
        print FILENAME ":" FNR ": " reason ". Synchronize on an event or inject a clock."
        bad = 1
    }
}
END { exit bad + 0 }
