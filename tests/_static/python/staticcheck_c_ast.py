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


class OpenVmsReadonlyRule(Rule):
    """VSI C parses readonly as a storage class modifier, even in parameters."""

    name = "openvms-readonly"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        if b"readonly" not in unit.source:
            return
        for node in walk(unit.tree.root_node):
            if node.type in ("identifier", "field_identifier", "type_identifier",
                             "statement_identifier") and unit.text(node) == "readonly":
                yield Finding(unit.path, unit.line(node),
                              "VSI C reserves 'readonly' on OpenVMS; use 'read_only'")


def check_openvms_readonly_fixtures(src_root: Path, parser) -> None:
    source = b"""struct options { int readonly; };
int f(int readonly) {
    return readonly;
}
int apply_readonly(int read_only) {
    log_text("readonly"); /* readonly */
    return read_only;
}"""
    unit = SourceUnit(src_root, src_root / "src/staticcheck-fixture.c",
                      parser, source)
    actual = [finding.line for finding in OpenVmsReadonlyRule().check(unit)]
    if unit.tree.root_node.has_error or actual != [1, 2, 3]:
        raise RuntimeError(f"OpenVMS readonly fixture: unexpected lines {actual}")


class SignedCharLiteralRule(Rule):
    """MSVC C4310 also affects SIMD paths inactive on the checking host."""

    name = "signed-char-literal"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        # A byte mask like (char)0xff truncates a constant on MSVC. Match
        # only direct integer literals, never an intentional runtime cast.
        if not re.search(rb"\bchar\s*\)", unit.source):
            return
        for node in walk(unit.tree.root_node):
            if node.type != "cast_expression":
                continue
            target = node.child_by_field_name("type")
            if target is None or unit.text(target).split() not in (
                    ["char"], ["signed", "char"]):
                continue
            value = node.child_by_field_name("value")
            while value is not None and value.type == "parenthesized_expression":
                value = value.named_child(0)
            if value is None or value.type != "number_literal":
                continue
            literal = unit.text(value).rstrip("uUlL")
            if not re.fullmatch(r"0[xX][0-9a-fA-F]+|0[0-7]*|[1-9][0-9]*", literal):
                continue
            if int(literal, 8 if re.fullmatch(r"0[0-7]+", literal) else 0) > 127:
                yield Finding(unit.path, unit.line(node),
                              "constant exceeds signed char range (MSVC C4310)")


def check_signed_char_fixtures(src_root: Path, parser) -> None:
    source = b"""void f(void) {
#if SIXEL_SIMD_SSE2
    broadcast((char)0xff);
#endif
    broadcast((signed char)(128u));
    broadcast((char)0377);
    broadcast((unsigned char)255);
    broadcast((char)127);
    broadcast((char)-1);
    broadcast((char)value);
    log_text("(char)255"); /* (char)255 */
}"""
    unit = SourceUnit(src_root, src_root / "src/staticcheck-fixture.c",
                      parser, source)
    actual = [finding.line for finding in SignedCharLiteralRule().check(unit)]
    if unit.tree.root_node.has_error or actual != [3, 5, 6]:
        raise RuntimeError(f"signed char fixture: unexpected lines {actual}")


class DiscardedIoRule(Rule):
    name = "discarded-io"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes
    operations = {"fgets", "fread", "read", "write", "pread", "pwrite"}
    candidates = re.compile(rb"\b(?:" + b"|".join(
        name.encode() for name in sorted(operations)) + rb")\b")

    @staticmethod
    def operand(node):
        # Comments are named children, even inside parentheses. A broken
        # expression during an edit may have no operand at all.
        return next((c for c in node.named_children if c.type != "comment"),
                    None)

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        # Fortified libc can mark these functions warn_unused_result. GCC
        # diagnoses even an explicit void cast, unlike some host compilers.
        if not self.candidates.search(unit.source):
            return
        for node in walk(unit.tree.root_node):
            if node.type != "expression_statement":
                continue
            expr = self.operand(node)
            while expr is not None and expr.type in (
                    "cast_expression", "parenthesized_expression"):
                expr = (expr.child_by_field_name("value")
                        if expr.type == "cast_expression" else self.operand(expr))
            if expr is None or expr.type != "call_expression":
                continue
            callee = expr.child_by_field_name("function")
            while callee is not None and callee.type == "parenthesized_expression":
                callee = self.operand(callee)
            if callee is None or callee.type != "identifier":
                continue
            name = unit.text(callee)
            if name in self.operations:
                yield Finding(unit.path, unit.line(callee),
                              f"discarded {name} result; check or retain it "
                              "for fortified libc builds")


def check_discarded_io_fixtures(src_root: Path, parser) -> None:
    source = b"""void f(void) {
    (void) (fgets(buf, n, fp) /* ignored */);
    (write)(fd, data, n);
    if (fread(buf, 1, n, fp) != n) return;
    count = read(fd, buf, n);
    stream->write(data);
    /* write(fd, data, n); */
}"""
    unit = SourceUnit(src_root, src_root / "src/fixture.c", parser, source)
    actual = [finding.line for finding in DiscardedIoRule().check(unit)]
    if unit.tree.root_node.has_error or actual != [2, 3]:
        raise RuntimeError(f"I/O result fixtures: expected [2, 3], got {actual}")


def function_definitions(unit: SourceUnit) -> Iterator:
    pending = [unit.tree.root_node]
    while pending:
        node = pending.pop()
        if node.type != "function_definition":
            # Follow feature branches, without walking function bodies.
            pending.extend(reversed(node.named_children))
            continue
        # Follow the declarator to the identifier. For a function
        # returning a function pointer the inner list owns its arguments.
        decl = node.child_by_field_name("declarator")
        params = None
        while decl is not None and decl.type != "identifier":
            if decl.type == "function_declarator":
                params = decl.child_by_field_name("parameters")
            if decl.type == "parenthesized_declarator":
                decl = next((c for c in decl.named_children
                             if c.type != "comment"), None)
            else:
                decl = decl.child_by_field_name("declarator")
        if decl is not None and params is not None:
            yield decl, params, node.child_by_field_name("body")


class PccParameterRule(Rule):
    name = "pcc-debug-parameters"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes

    # PCC can corrupt its debug argument table above 16 parameters and
    # diagnose the *next* function. Existing long signatures do not all
    # trigger the crash. Pin each one individually so a new definition in
    # the same file, or growth of an old one, still gets checked.
    legacy = {
        ("src/encoder.c", "sixel_encoder_run_palette_metal_float32"): 19,
        ("src/frompsd.c", "sixel_builtin_psd_apply_deferred_inner_effect_with_clip"): 24,
        ("src/loader-builtin.c", "sixel_builtin_load_nonpng_single_frame"): 20,
        ("src/loader-libpng.c", "load_png"): 18,
        ("src/lookup-fhedt-8bit.c", "sixel_lookup_fhedt_8bit_configure"): 18,
        ("src/lookup-fhedt-float32.c", "sixel_lookup_fhedt_float32_configure"): 17,
        ("src/palette-heckbert.c", "sixel_palette_heckbert_split_attempt"): 20,
        ("src/palette-kcenter.c", "sixel_kcenter_collect_points"): 20,
        ("src/palette-kmeans-assign.c", "sixel_kmeans_assign_samples_yinyang"): 18,
        ("src/palette-kmeans-build.c", "sixel_kmeans_apply_histogram_feedback"): 17,
        ("src/palette-kmedoids.c", "sixel_kmedoids_clarans_evaluate_candidate_slots"): 36,
        ("src/palette-kmedoids.c", "sixel_kmedoids_build_clarans_guided_sets"): 17,
        ("src/palette-kmedoids.c", "sixel_kmedoids_clarans_guided_full_refresh"): 20,
        ("src/palette-kmedoids.c", "sixel_kmedoids_clarans_guided_apply_delta"): 23,
        ("src/palette-kmedoids.c", "sixel_kmedoids_collect_samples"): 21,
        ("src/palette-kmedoids.c", "sixel_kmedoids_update_assignments_after_swap_ex"): 17,
        ("src/palette-kmedoids.c", "sixel_kmedoids_test_apply_clarans_guided_delta"): 20,
        ("src/palette-kmedoids.c", "sixel_kmedoids_bandit_prune_candidates"): 23,
        ("src/palette-kmedoids.c", "build_palette_kmedoids"): 20,
        ("tests/_support/quant/palette/0003_kcenter_constraints.c",
         "test_build_kcenter_palette_with_options_format"): 37,
    }

    def __init__(self):
        self.remaining = self.legacy.copy()

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        relative = unit.path.relative_to(unit.src_root).as_posix()
        for decl, params, _ in function_definitions(unit):
            if params.has_error:
                continue
            # A callback counts once regardless of its own parameters.
            count = sum(c.type == "parameter_declaration"
                        for c in params.named_children)
            if count <= 16:
                continue
            name = unit.text(decl)
            if self.remaining.pop((relative, name), None) == count:
                continue
            yield Finding(unit.path, unit.line(decl),
                          f"{name} has {count} parameters (PCC debug limit 16); "
                          "group related arguments in a request structure")


def check_pcc_parameter_fixtures(src_root: Path, parser) -> None:
    prefix = ", ".join(f"int a{i}" for i in range(15))
    params = prefix + ", int a15"
    source = f"""void prototype({params}, int extra);
void boundary({params}) {{}}
void callback({prefix}, void (*fn)(int, int)) {{}}
#ifdef OPTIONAL
static int *over({params}, /* last */ int extra) {{ return 0; }}
#else
void (*factory({params}, int extra))(int, int) {{ return 0; }}
#endif"""
    unit = SourceUnit(src_root, src_root / "src/fixture.c", parser,
                      source.encode())
    rule = PccParameterRule()
    actual = [finding.line for finding in rule.check(unit)]
    if unit.tree.root_node.has_error or actual != [5, 7]:
        raise RuntimeError(f"PCC parameter fixtures: expected [5, 7], got {actual}")


class PccLocalShadowRule(Rule):
    name = "pcc-local-shadow"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes

    def should_check(self, relpath: str) -> bool:
        # Objective-C messages can look like declarations to a C parser.
        return super().should_check(relpath) and is_c_declaration_source(relpath)

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        for _, args, body in function_definitions(unit):
            if body is None:
                continue
            parameters = {}
            for param in args.named_children:
                name = self.identifier(param.child_by_field_name("declarator"))
                if name is not None:
                    parameters[unit.text(name)] = unit.line(name)
            yield from self.check_scope(unit, body, parameters)

    @staticmethod
    def identifier(decl):
        # Follow only the declared name, never an initializer, array bound
        # or the nested argument names in a callback prototype.
        while decl is not None and decl.type != "identifier":
            if decl.type == "parenthesized_declarator":
                decl = next((c for c in decl.named_children
                             if c.type != "comment"), None)
            else:
                decl = decl.child_by_field_name("declarator")
        return decl

    def check_scope(self, unit: SourceUnit, node, outer):
        # A branch sees preceding declarations, never those from a sibling
        # branch. Do not infer which declarations survive a later #endif.
        visible = outer.copy()
        pending = list(reversed(node.named_children))
        while pending:
            child = pending.pop()
            if child.type == "declaration":
                for decl in child.children_by_field_name("declarator"):
                    decl = self.identifier(decl)
                    if decl is None:
                        continue
                    name = unit.text(decl)
                    if name in outer:
                        yield Finding(unit.path, unit.line(decl),
                                      f"{name} shadows local at line {outer[name]} (PCC)")
                    visible[name] = unit.line(decl)
            elif child.type in ("preproc_elif", "preproc_elifdef", "preproc_else"):
                yield from self.check_scope(unit, child, outer)
            elif child.type in ("compound_statement", "preproc_if", "preproc_ifdef"):
                yield from self.check_scope(unit, child, visible)
            elif child.type.endswith("_statement"):
                pending.extend(reversed(child.named_children))


def check_pcc_shadow_fixtures(src_root: Path, parser) -> None:
    source = b"""void decode(int marker) {
    int q, i;
    while (next()) {
        int q = read_byte(), *p, i;
    }
    { int *marker; }
    { int p; }
#if FEATURE
    int table[8];
    { int table; }
#else
    int table[16];
#endif
}"""
    unit = SourceUnit(src_root, src_root / "src/fixture.c", parser, source)
    actual = [f.line for f in PccLocalShadowRule().check(unit)]
    if unit.tree.root_node.has_error or actual != [4, 4, 6, 10]:
        raise RuntimeError(f"PCC shadow fixtures: expected [4, 4, 6, 10], got {actual}")


class MatrixRowAddressRule(Rule):
    name = "matrix-row-address"
    path_prefixes = NonfiniteStaticInitializerRule.path_prefixes

    @staticmethod
    def matrix_parameter(unit: SourceUnit, param) -> bool:
        # The first bracket is the innermost declarator. An omitted row
        # count, a single row or a pointer to the whole array is distinct
        # from the multi-row parameter that triggered GCC's size warning.
        decl = param.child_by_field_name("declarator")
        if decl is None or decl.type != "array_declarator":
            return False
        first = decl.child_by_field_name("declarator")
        if first is None or first.type != "array_declarator":
            return False
        name = first.child_by_field_name("declarator")
        rows = first.child_by_field_name("size")
        if name is None or name.type != "identifier" or rows is None:
            return False
        return (rows.type == "identifier" or
                re.fullmatch(r"(?:[2-9]|[1-9][0-9]+)[uUlL]*", unit.text(rows)) is not None)

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        if b"&" not in unit.source or b"[" not in unit.source:
            return
        # Match the argument position of direct calls within this file.
        # A normal &array[0] passed to a scalar pointer is unaffected.
        positions = {}
        for name, params, _ in function_definitions(unit):
            if params.has_error:
                continue
            args = (c for c in params.named_children if c.type == "parameter_declaration")
            for i, param in enumerate(args):
                if self.matrix_parameter(unit, param):
                    positions.setdefault(unit.text(name), set()).add(i)
        if not positions:
            return
        for node in walk(unit.tree.root_node):
            if node.type != "call_expression":
                continue
            callee = node.child_by_field_name("function")
            if callee is None or callee.type != "identifier":
                continue
            name = unit.text(callee)
            if name not in positions:
                continue
            args = node.child_by_field_name("arguments")
            values = (c for c in args.named_children if c.type != "comment")
            for i, arg in enumerate(values):
                if i not in positions[name] or arg.type != "pointer_expression":
                    continue
                row = arg.child_by_field_name("argument")
                if row is None or row.type != "subscript_expression":
                    continue
                index = row.child_by_field_name("index")
                if (arg.children[0].type == "&" and index is not None and
                        re.fullmatch(r"0[uUlL]*", unit.text(index))):
                    yield Finding(unit.path, unit.line(arg),
                                  f"{name} argument {i + 1}: GCC can see only "
                                  "the first row; pass a pointer to the whole matrix")


def check_matrix_row_fixtures(src_root: Path, parser) -> None:
    source = b"""void fill(int *p, int out[ROWS][COLS]) {}
void invert(double out[3][3]) {}
void whole(double (*out)[3][3]) {}
void row(int out[1][3]) {}
void open_rows(int out[][3]) {}
void run(void) {
    fill(&data[0], /* destination */ &matrix[0]);
    invert(&values[0u]);
    whole(&values);
    row(&matrix[0]);
    open_rows(&matrix[0]);
    fill(&data[0], matrix);
    other(&matrix[0]);
}"""
    unit = SourceUnit(src_root, src_root / "src/fixture.c", parser, source)
    actual = [f.line for f in MatrixRowAddressRule().check(unit)]
    if unit.tree.root_node.has_error or actual != [7, 8]:
        raise RuntimeError(f"Matrix row fixtures: expected [7, 8], got {actual}")


class PccRowPointerRule(Rule):
    name = "pcc-row-pointer"
    path_prefixes = ("src/",)
    # PCC diagnoses the implicit adjustment of these array typedefs at
    # the call site. Check both table initializers, including calls in
    # disabled branches, without depending on their owning file names.
    helpers = ("lso2_prepare_terms_8bit", "lso2_cost_prepare_terms")

    def check(self, unit: SourceUnit) -> Iterable[Finding]:
        if not any(name.encode() in unit.source for name in self.helpers):
            return
        for node in walk(unit.tree.root_node):
            if node.type != "call_expression":
                continue
            callee = node.child_by_field_name("function")
            if callee is None or callee.type != "identifier":
                continue
            name = unit.text(callee)
            if name not in self.helpers:
                continue
            arg = node.child_by_field_name("arguments")
            while arg and arg.type in ("argument_list", "parenthesized_expression"):
                arg = next((c for c in arg.named_children if c.type != "comment"), None)
            if arg and arg.type == "cast_expression":
                target = arg.child_by_field_name("type")
                if target and re.sub(r"\s+", "", unit.text(target)) == "int32_t(*)[6]":
                    continue
            yield Finding(unit.path, unit.line(node),
                          f"{name} requires an explicit (int32_t (*)[6]) row "
                          "pointer for PCC")


def check_pcc_call_fixtures(src_root: Path, parser) -> None:
    source = b"""void prepare(void) {
    lso2_prepare_terms_8bit(terms);
    lso2_cost_prepare_terms((int32_t (*)[6])terms);
#if OTHER
    lso2_cost_prepare_terms((int32_t (*)[5])terms);
    lso2_prepare_terms_8bit(/* table */ ((int32_t (* )[ 6 ])terms));
#endif
    other(terms);
}"""
    unit = SourceUnit(src_root, src_root / "src/fixture.c", parser, source)
    actual = [finding.line for finding in PccRowPointerRule().check(unit)]
    if unit.tree.root_node.has_error or actual != [2, 5]:
        raise RuntimeError(f"PCC row pointer fixtures: expected [2, 5], got {actual}")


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
    check_openvms_readonly_fixtures(src_root, parser)
    check_conditional_initializer_fixtures(src_root, parser)
    check_pcc_parameter_fixtures(src_root, parser)
    check_pcc_shadow_fixtures(src_root, parser)
    check_pcc_call_fixtures(src_root, parser)
    check_matrix_row_fixtures(src_root, parser)
    check_discarded_io_fixtures(src_root, parser)
    check_signed_char_fixtures(src_root, parser)
    parameters = PccParameterRule()
    rules: Sequence[Rule] = (
        parameters,
        PccLocalShadowRule(),
        PccRowPointerRule(),
        MatrixRowAddressRule(),
        DiscardedIoRule(),
        SignedCharLiteralRule(),
        TimelineLogPathRule(),
        StatusAdditionalMessageStorageRule(),
        NonfiniteStaticInitializerRule(),
        OpenVmsReadonlyRule(),
        ConditionalBracedInitializerRule(),
    )
    findings: List[Finding] = []

    for path in collect_files(src_root, rules):
        relpath = path.relative_to(src_root).as_posix()
        unit = SourceUnit(src_root, path, parser)
        for rule in rules:
            if rule.should_check(relpath):
                findings.extend(rule.check(unit))

    for path, name in parameters.remaining:
        findings.append(Finding(src_root / path, 1,
                                f"remove stale PCC parameter exception for {name}"))
    for finding in findings:
        print(finding.format(src_root))

    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
