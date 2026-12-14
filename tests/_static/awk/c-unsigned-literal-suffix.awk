# Match complete preprocessing tokens before checking the integer suffix.
function suffix_violation(line,    token, suffix, violation) {
    # Skip the lexer on ordinary lines and canonical numeric tables.
    if (!comment && line !~ candidate) return ""
    while (line != "") {
        if (comment) {
            if (!match(line, /\*\//)) break
            line = substr(line, RSTART + RLENGTH)
            comment = 0
        } else if (match(line, lexer)) {
            token = substr(line, RSTART, RLENGTH)
            line = substr(line, RSTART + RLENGTH)
            if (token == "//") break
            if (token == "/*") comment = 1
            if (violation != "" || token !~ /^[0-9]/) continue
            suffix = token
            sub(/^(0[xX][[:xdigit:]]+|0[bB][01]+|[0-9]+)/, "", suffix)
            if (suffix ~ unsigned_suffix && suffix !~ /^u(L|LL)?$/)
                violation = token
        } else break
    }
    return violation
}
function consume(line) {
    # Splice physical lines before recognizing comments or numeric tokens.
    line = pending line
    if (sub(/\\\r?$/, "", line)) {
        pending = line
        return ""
    }
    pending = ""
    return suffix_violation(line)
}
BEGIN {
    # Consume exponents and identifiers as whole tokens. Header-name tokens
    # are opaque, as are comments, strings and character constants.
    lexer = "^[[:space:]]*#[[:space:]]*(include(_next)?|import)[[:space:]]*<[^>]*>|" \
        "\"([^\"\\\\]|\\\\.)*\"|'([^'\\\\]|\\\\.)*'|/\\*|//|" \
        "[[:alpha:]_][[:alnum:]_]*|" \
        "([0-9]|\\.[0-9])([eEpP][+-]|[[:alnum:]_.]|Ｕ|ｕ)*"
    unsigned_suffix = "^((u|U|Ｕ|ｕ)(L|l|LL|ll)?|(L|l|LL|ll)(u|U|Ｕ|ｕ))$"
    candidate = "/\\*|[[:xdigit:]]((U|Ｕ|ｕ)([Ll][Ll]?)?|ul[lL]?|" \
        "[Ll][Ll]?(U|u|Ｕ|ｕ))([^[:alnum:]_]|$)"

    if (consume("0U 0u") != "0U" ||
        consume("0xAFU") != "0xAFU" ||
        consume("077UL") != "077UL" ||
        consume("0b1Lu") != "0b1Lu" ||
        consume("2ull") != "2ull" ||
        consume("0Ｕ") != "0Ｕ" || consume("0ｕLL") != "0ｕLL" ||
        consume("#define ZERO 0\\") != "" || consume("U") != "0U" ||
        consume("/* 2U") != "" || consume("3U */ 4U") != "4U" ||
        consume("// 0U \\") != "" || consume("1U") != "" ||
        consume("#include <0U.h>") != "" ||
        consume("0u 0xAFu 077uL 2uLL 1LL 0x1p-2f .0f") != "" ||
        consume("value0U \"\\\" 0U\" '0U' /* 1ULL */ // 2U") != "") {
        print "unsigned integer suffix scanner controls failed"
        failed = 1
        exit 1
    }
}
FNR == 1 { comment = 0; pending = "" }
{
    token = consume($0)
    if (token != "") {
        print FILENAME ":" FNR ": use u, uL or uLL for " token
        failed = 1
    }
}
END { if (failed) exit 1 }
