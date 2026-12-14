# Paths in the first input record existing migration debt individually.
FILENAME == inventory {
    if ($0 !~ /^#/ && NF) legacy[$0] = 1
    next
}

function report(path, line) {
    if (!legacy[path]) {
        print "tests/" path line ": Python is reserved for Python binding tests"
        failed = 1
    }
}

# Read the source inventory independently of Git, including untracked files
# and source distributions. Read shell bodies only after their path or
# interpreter identifies them as shell, so binary fixtures are inexpensive.
{
    file = $0
    path = substr(file, length(root) + 2)
    if (path ~ /^bindings\/python\//) next
    if (tolower(path) ~ /\.py[wc]?$/) {
        report(path, "")
        next
    }
    if (path !~ /(^|\/)[^.\/]+$|\.(t|sh|in|bash|zsh|ksh|command)$/) next
    status = (getline line < file)
    if (status < 0) {
        print file ": cannot inspect test source"
        failed = 1
    }
    if (status > 0 && line ~ /^#!.*(^|[^[:alnum:]_])python([0-9.]*)?([[:space:]]|$)/)
        report(path, ":1")
    if (status > 0 && !legacy[path] &&
        (path ~ /\.(t|sh|bash|zsh|ksh|command)(\.in)?$/ ||
         line ~ /^#!.*(^|[^[:alnum:]_])(sh|bash|dash|zsh|ksh)([[:space:]]|$)/)) {
        number = 1
        while (status > 0) {
            # This quoted path names the bindings source directory.
            gsub(/"\$src_root\/python"/, "", line)
            if (line !~ /^[[:space:]]*#/ &&
                line ~ /(^|[^[:alnum:]_.-])(python([0-9]+(\.[0-9]+)*|w)?(\.exe)?|py\.exe)([^[:alnum:]_.-]|$)|\.pyw?([^[:alnum:]_.-]|$)|\$\{?[[:alnum:]_]*PYTHON[[:alnum:]_]*/)
                report(path, ":" number)
            status = (getline line < file)
            number++
        }
        if (status < 0) {
            print file ": cannot read test source"
            failed = 1
        }
    }
    close(file)
}

END { exit failed }
