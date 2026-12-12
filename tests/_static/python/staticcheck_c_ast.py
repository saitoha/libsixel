#!/usr/bin/env python3
"""Run tree-sitter-c based static checks for C source contracts."""

from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path
from typing import Iterable, Iterator, List, Sequence


class Finding:
    def __init__(self, path: Path, line: int, message: str) -> None:
        self.path = path
        self.line = line
        self.message = message

    def format(self, src_root: Path) -> str:
        relpath = self.path.relative_to(src_root)
        return f"{relpath}:{self.line}: {self.message}"


class SourceUnit:
    def __init__(self, src_root: Path, path: Path, parser,
                 source=None) -> None:
        self.src_root = src_root
        self.path = path
        self.source = path.read_bytes() if source is None else source
        self.tree = parser.parse(self.source)

    def text(self, node) -> str:
        return self.source[node.start_byte:node.end_byte].decode(
            "utf-8",
            errors="replace",
        )

    def line(self, node) -> int:
        point = node.start_point
        row = getattr(point, "row", None)
        if row is None:
            row = point[0]
        return int(row) + 1


class Rule:
    name = "rule"
    path_prefixes: Sequence[str] = ()

    def should_check(self, relpath: str) -> bool:
        return any(relpath.startswith(prefix) for prefix in self.path_prefixes)

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        raise NotImplementedError


def walk(node) -> Iterator:
    stack = [node]
    while stack:
        current = stack.pop()
        yield current
        stack.extend(reversed(current.children))


class DeclarationPlacementRule(Rule):
    name = "declaration-placement"
    declarations = {
        "declaration", "type_definition", "struct_specifier",
        "union_specifier", "enum_specifier",
    }
    conditionals = {"preproc_if", "preproc_ifdef", "preproc_elif",
                    "preproc_elifdef", "preproc_else"}

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        for node in walk(unit.tree.root_node):
            if node.type in ("compound_statement", "case_statement"):
                yield from self.check_block(unit, node, False)
            elif node.type == "for_statement":
                initializer = node.child_by_field_name("initializer")
                if initializer is not None and initializer.type == "declaration":
                    yield Finding(unit.path, unit.line(initializer),
                                  "declaration in a for-loop initializer")

    def check_block(self, unit: SourceUnit, node, saw_statement: bool):
        condition = node.child_by_field_name("condition")
        name = node.child_by_field_name("name")
        alternative = node.child_by_field_name("alternative")
        case_value = node.child_by_field_name("value")

        for child in node.named_children:
            if child in (condition, name, alternative, case_value):
                continue
            if child.type in self.conditionals:
                saw_statement = yield from self.check_branch(
                    unit, child, saw_statement,
                )
            elif (child.type in self.declarations or
                  self.is_stb_declaration(unit, child)):
                if saw_statement:
                    yield Finding(unit.path, unit.line(child),
                                  "declaration after a statement")
            elif child.type.endswith("_statement"):
                saw_statement = True
        return saw_statement

    def is_stb_declaration(self, unit: SourceUnit, node) -> bool:
        # This macro declares an aligned array in stb's SIMD implementations.
        if (node.type != "expression_statement" or
                unit.path.name != "stb_image.h" or
                not node.named_children):
            return False
        expression = node.named_children[0]
        return (expression.type == "call_expression" and
                call_name(unit, expression) == "STBI_SIMD_ALIGN")

    def check_branch(self, unit: SourceUnit, node, saw_statement: bool):
        # Sibling alternatives start with the same state. A statement on
        # any branch can precede a declaration after the conditional group.
        after_branch = yield from self.check_block(unit, node, saw_statement)
        alternative = node.child_by_field_name("alternative")
        if alternative is not None:
            after_alternative = yield from self.check_branch(
                unit, alternative, saw_statement,
            )
            return after_branch or after_alternative
        return after_branch


def call_name(unit: SourceUnit, node) -> str:
    callee = node.child_by_field_name("function")
    if callee is None:
        return ""
    text = unit.text(callee).strip()
    if "->" in text:
        return text.rsplit("->", 1)[-1].strip()
    if "." in text:
        return text.rsplit(".", 1)[-1].strip()
    return text


def call_arguments(unit: SourceUnit, node) -> str:
    arguments = node.child_by_field_name("arguments")
    if arguments is None:
        return ""
    return unit.text(arguments).strip()


class TimelineLogPathRule(Rule):
    name = "timeline-log-path-copy"
    path_prefixes = ("tests/frame/timeline/",)

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        findings: List[Finding] = []
        for node in walk(unit.tree.root_node):
            if node.type == "declaration":
                text = unit.text(node)
                if re.search(r"\bchar\s+const\s*\*\s*log_path\b", text):
                    findings.append(Finding(
                        unit.path,
                        unit.line(node),
                        "timeline tests must copy SIXEL_LOG_PATH",
                    ))
                if re.search(r"\bconst\s+char\s*\*\s*log_path\b", text):
                    findings.append(Finding(
                        unit.path,
                        unit.line(node),
                        "timeline tests must copy SIXEL_LOG_PATH",
                    ))
            if node.type == "call_expression":
                name = call_name(unit, node)
                if name == "sixel_sleep":
                    findings.append(Finding(
                        unit.path,
                        unit.line(node),
                        "timeline tests must not link internal sleep helper",
                    ))
        findings.extend(self._check_getenv_copy(unit))
        return findings

    def _check_getenv_copy(self, unit: SourceUnit) -> Iterable[Finding]:
        findings: List[Finding] = []
        for node in walk(unit.tree.root_node):
            if node.type != "function_definition":
                continue
            saw_log_path_getenv = False
            saw_log_path_copy = False
            getenv_line = unit.line(node)
            for child in walk(node):
                if child.type != "call_expression":
                    continue
                name = call_name(unit, child)
                arguments = call_arguments(unit, child)
                if (name == "sixel_compat_getenv" and
                        '"SIXEL_LOG_PATH"' in arguments):
                    saw_log_path_getenv = True
                    getenv_line = unit.line(child)
                if (name == "sixel_compat_strcpy" and
                        re.match(r"\(\s*log_path\s*,", arguments)):
                    saw_log_path_copy = True
            if saw_log_path_getenv and not saw_log_path_copy:
                findings.append(Finding(
                    unit.path,
                    getenv_line,
                    "SIXEL_LOG_PATH must be copied before writer use",
                ))
        return findings


class StatusAdditionalMessageStorageRule(Rule):
    name = "status-additional-message-storage"
    path_prefixes = ("src/status.c",)

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        findings: List[Finding] = []
        text = unit.source.decode("utf-8", errors="replace")
        tls_pattern = (
            r"static\s+SIXEL_STATUS_TLS\s+"
            r"sixel_status_message_store_t\s+status_message_store\s*;"
        )

        if not re.search(tls_pattern, text):
            findings.append(Finding(
                unit.path,
                1,
                "additional message store must be thread-local",
            ))

        for node in walk(unit.tree.root_node):
            if node.type != "declaration":
                continue
            declaration = unit.text(node)
            if re.search(r"\bstatic\s+char\s+status_markup_storage\b",
                         declaration):
                findings.append(Finding(
                    unit.path,
                    unit.line(node),
                    "status markup storage must not be process-global",
                ))
            if re.search(r"\bstatic\s+char\s+status_render_storage\b",
                         declaration):
                findings.append(Finding(
                    unit.path,
                    unit.line(node),
                    "status render storage must not be process-global",
                ))
        return findings


class NonfiniteStaticInitializerRule(Rule):
    name = "nonfinite-static-initializer"
    path_prefixes = (
        "src/", "include/", "converters/", "assessment/", "tests/",
        "tools/", "examples/", "fuzz/", "gdk-pixbuf-loader/", "wic/",
        "quicklook-extension/",
    )

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        for node in walk(unit.tree.root_node):
            if node.type != "declaration":
                continue
            storage = {
                unit.text(child) for child in node.named_children
                if child.type == "storage_class_specifier"
            }
            # File-scope objects have static storage even without `static`.
            # Preprocessor conditionals do not introduce a C block scope.
            ancestor = node.parent
            while ancestor is not None and ancestor.type not in (
                    "compound_statement", "function_definition"):
                ancestor = ancestor.parent
            if ancestor is not None and not storage.intersection({
                    "static", "extern", "_Thread_local", "thread_local"}):
                continue
            for declarator in node.named_children:
                if declarator.type != "init_declarator":
                    continue
                value = declarator.child_by_field_name("value")
                pending = [value] if value is not None else []
                while pending:
                    child = pending.pop()
                    # These operators do not evaluate the floating operand.
                    if child.type in ("sizeof_expression", "alignof_expression"):
                        continue
                    if (child.type == "identifier" and
                            unit.text(child) in ("NAN", "INFINITY")):
                        yield Finding(
                            unit.path, unit.line(child),
                            f"{unit.text(child)} in a static-storage initializer "
                            "is not portable to OpenVMS; initialize at runtime",
                        )
                    pending.extend(reversed(child.named_children))


class ConditionalBracedInitializerRule(Rule):
    name = "conditional-braced-initializer"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes

    def should_check(self, relpath: str) -> bool:
        # Bundled stb headers follow upstream source conventions.
        return (relpath not in ("src/stb_image.h", "src/stb_image_write.h") and
                super().should_check(relpath))

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        for node in walk(unit.tree.root_node):
            if node.type != "conditional_expression":
                continue
            value = node
            parent = value.parent
            while parent is not None and parent.type in (
                    "parenthesized_expression", "cast_expression",
                    "initializer_pair"):
                if (parent.type == "initializer_pair" and
                        parent.child_by_field_name("value") != value):
                    break
                value = parent
                parent = value.parent
            # The C grammar can read embedded script macro bodies as malformed
            # initializers. Only inspect syntactically valid initializer lists.
            if (parent is not None and parent.type == "initializer_list" and
                    not parent.has_error):
                yield Finding(
                    unit.path, unit.line(node),
                    "evaluate a conditional initializer in a separate local "
                    "before the braced initializer (PCC portability)",
                )


def check_conditional_initializer_fixtures(src_root: Path, parser) -> None:
    fixtures = (
        ("compound literal", b"void f(void) { use(&(req){c ? a : b}); }", [1]),
        ("named aggregate", b"void f(void) { req r = {c ? a : b}; }", [1]),
        ("nested designated cast", b"""void f(void) {
req r = {.members = {{.data = (void *)(c ? a : b)}}};
}""", [2]),
        ("separate local", b"""void f(void) {
void *data = c ? a : b;
use(&(req){data});
}""", []),
        ("ordinary assignment", b"void f(void) { r.data = c ? a : b; }", []),
        ("conditional call argument",
         b"void f(void) { req r = {pick(c ? a : b)}; }", []),
        ("text only", b'char const *s = "{c ? a : b}"; /* {c ? a : b} */', []),
    )
    rule = ConditionalBracedInitializerRule()
    for name, source, expected in fixtures:
        unit = SourceUnit(src_root, src_root / "src/staticcheck-fixture.c",
                          parser, source)
        actual = [finding.line for finding in rule.check(unit)]
        if unit.tree.root_node.has_error or actual != expected:
            raise RuntimeError(
                f"conditional initializer fixture {name}: "
                f"expected lines {expected}, got {actual}"
            )


def check_nonfinite_initializer_fixtures(src_root: Path, parser) -> None:
    # Exercise the production rule without compiling C or writing fixtures.
    # Keep both the original nested-array failure and implicit file storage.
    fixtures = (
        ("nested static array", b"""void f(void) {
static double const invalid[3][3] = {
    {NAN, 0, 0}, {0, INFINITY, 0}, {1e300, 0, 0}
};
}""", [3, 3]),
        ("implicit file storage", b"float value = NAN;", [1]),
        ("conditional file storage", b"#if ENABLED\nfloat value = INFINITY;\n#endif", [2]),
        ("multiple declarators", b"static float a = 0, b = -INFINITY;", [1]),
        ("header inline body", b"static inline void f(void) { static float x = NAN; }", [1]),
        ("qualified local", b"void f(void) { const static float x = (float)NAN; }", [1]),
        ("automatic array", b"void f(void) { const double x[] = {NAN, INFINITY}; }", []),
        ("automatic conditional", b"void f(void) {\n#if X\nfloat x = NAN;\n#endif\n}", []),
        ("runtime assignment", b"static float x; void f(void) { x = NAN; }", []),
        ("finite initializer", b"static double x[] = {0.0, 1e300};", []),
        ("comment and string", b'static const char *s = "NAN INFINITY"; /* NAN */', []),
        ("unevaluated operand", b"static unsigned n = sizeof(NAN) + sizeof(INFINITY);", []),
    )
    rule = NonfiniteStaticInitializerRule()
    for name, source, expected in fixtures:
        unit = SourceUnit(src_root, src_root / "src/staticcheck-fixture.c",
                          parser, source)
        actual = [finding.line for finding in rule.check(unit)]
        if unit.tree.root_node.has_error or actual != expected:
            raise RuntimeError(
                f"nonfinite initializer fixture {name}: "
                f"expected lines {expected}, got {actual}"
            )


def make_parser():
    from tree_sitter import Language, Parser
    import tree_sitter_c

    raw_language = tree_sitter_c.language()
    try:
        language = Language(raw_language)
    except TypeError:
        language = raw_language
    try:
        return Parser(language)
    except TypeError:
        parser = Parser()
        try:
            parser.set_language(language)
        except AttributeError:
            parser.language = language
        return parser


def probe() -> int:
    try:
        make_parser()
    except Exception as exc:
        print(f"tree-sitter-c probe failed: {exc}", file=sys.stderr)
        return 1
    return 0


def collect_files(src_root: Path, rules: Sequence[Rule]) -> List[Path]:
    prefixes = tuple(prefix for rule in rules for prefix in rule.path_prefixes)
    files: List[Path] = []
    for suffix in ("*.c", "*.h", "*.inc.c"):
        for path in src_root.rglob(suffix):
            relpath = path.relative_to(src_root).as_posix()
            if prefixes and relpath.startswith(prefixes):
                files.append(path)
    return sorted(set(files))


def declaration_source(source: bytes) -> bytes:
    # Macro replacement lists and Emscripten JavaScript bodies are not C
    # statements. Mask them before parsing so error recovery cannot attach
    # their contents to a C block. Preserve the original source line numbers.
    pattern = rb'''
        /\*[\s\S]*?\*/ | // (?: \\\r?\n | [^\n] )*
        | " (?: [^"\\] | \\[\s\S] )* "
        | ' (?: [^'\\] | \\[\s\S] )* '
        | ^ (?P<mask> [ \t]* (?:
            [#][ \t]*define\b (?: [^\r\n]*\\\r?\n )* [^\r\n]*
            | EM_ (?: (?:ASYNC_)?JS\( [\s\S]*? ^\}\) [ \t]* ;?
                    | JS_DEPS\( [^\r\n]* \) ) [ \t]* (?=\r?$)
        ) )
    '''
    return re.sub(
        pattern,
        lambda match: (re.sub(rb"[^\r\n]", b" ", match[0])
                       if match["mask"] is not None else match[0]),
        source,
        flags=re.MULTILINE | re.VERBOSE,
    )


def is_c_declaration_source(path: str) -> bool:
    # These .h files belong to Objective-C translation units exclusively.
    return not (
        (path.startswith("quicklook-extension/Sources/") and
         path.endswith(".h")) or
        path in ("tests/extension/quicklook-lifecycle/private-mutations.inc.h",
                 "tests/extension/quicklook-lifecycle/private-user.inc.h") or
        (path.startswith("src/lookup-policy-") and
         path.endswith("-metal-8bit-host.inc.h")) or
        path == "src/gpu-palette-metal-program.inc.h"
    )


def check_declarations(src_root: Path) -> int:
    tracked = subprocess.check_output([
        "git", "-C", str(src_root), "ls-files", "--cached", "-z", "--",
        "*.c", "*.h", ":(exclude)docs/",
    ])
    parser = make_parser()
    rule = DeclarationPlacementRule()
    fixtures = (
        (b"""void f(void) {
use();
#ifdef FEATURE
    widget_t first;
#elif OTHER_FEATURE
    widget_t second;
#else
    typedef int third;
#endif
}""", [4, 6, 8]),
        (b"""void f(void) {
#if FEATURE
    use();
#else
    widget_t local;
#endif
    widget_t later;
}""", [7]),
        (b"""void f(void) {
#if FEATURE
#if OTHER_FEATURE
    use();
#endif
    widget_t later;
#endif
    { widget_t first; use(); }
}""", [6]),
        (b"""static inline void f(void) {
    widget_t item;
    for (item = first; item != last; advance(&item)) { }
#if FEATURE
    for (widget_t i = first; i != last; advance(&i)) { }
#endif
}""", [5]),
        (b"""void f(void) {
#define FEATURE 1
    /* for (int i = 0; i < 1; ++i) {} */
    const char *text = "for (int i = 0; i < 1; ++i) {}";
    use(text);
}""", []),
        (b"""void f(void) {
/*
#define NOT_A_DIRECTIVE */
use();
widget_t later;
}""", [5]),
        (b"""#if FEATURE
EM_JS(void, bridge, (void), {
    use();
    const value = HEAPU8[ptr >>> 0];
})
void f(void) { use(); widget_t later; }
#endif""", [6]),
    )
    for source, expected in fixtures:
        unit = SourceUnit(src_root, src_root / "declarations-fixture.h",
                          parser, declaration_source(source))
        actual = [finding.line for finding in rule.check(unit)]
        if unit.tree.root_node.has_error or actual != expected:
            raise RuntimeError(
                f"declaration placement fixture: expected lines {expected}, "
                f"got {actual} for {source!r}"
            )

    failed = False
    for name in sorted(set(tracked.split(b"\0")) - {b""}):
        relative_path = os.fsdecode(name)
        path = src_root / relative_path
        if not is_c_declaration_source(relative_path) or not path.is_file():
            continue
        source = declaration_source(path.read_bytes())
        for finding in rule.check(SourceUnit(src_root, path, parser, source)):
            print(finding.format(src_root))
            failed = True
    return int(failed)


def main(argv: Sequence[str]) -> int:
    if len(argv) == 2 and argv[1] == "--probe":
        return probe()

    if len(argv) == 3 and argv[1] == "--declarations":
        return check_declarations(Path(argv[2]).resolve())

    if len(argv) != 2:
        print("usage: staticcheck_c_ast.py [--declarations] <src_root>|--probe",
              file=sys.stderr)
        return 2

    src_root = Path(argv[1]).resolve()
    parser = make_parser()
    check_nonfinite_initializer_fixtures(src_root, parser)
    check_conditional_initializer_fixtures(src_root, parser)
    rules: Sequence[Rule] = (
        TimelineLogPathRule(),
        StatusAdditionalMessageStorageRule(),
        NonfiniteStaticInitializerRule(),
        ConditionalBracedInitializerRule(),
    )
    findings: List[Finding] = []

    for path in collect_files(src_root, rules):
        relpath = path.relative_to(src_root).as_posix()
        unit = SourceUnit(src_root, path, parser)
        for rule in rules:
            if rule.should_check(relpath):
                findings.extend(rule.check(unit))

    for finding in findings:
        print(finding.format(src_root))

    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
