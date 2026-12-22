#!/usr/bin/env python3
"""Unit tests for the generic timing and resolution lint of tools/guard.py.

Run with: python3 -I tools/test_guard.py
"""

from __future__ import annotations

import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import guard  # noqa: E402
import guard_clean  # noqa: E402


def lint(files: dict[str, str]) -> list[guard.Finding]:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for rel, text in files.items():
            path = root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        findings: list[guard.Finding] = []
        guard.check_timing_and_resolution(root, findings)
        return findings


def rules(code: str, name: str = "src/game.c") -> list[str]:
    return [f.rule for f in lint({name: code})]


class RejectsBareNumbers(unittest.TestCase):
    def test_hz_and_tick_numbers(self) -> None:
        for snippet in (
            "double hz = 30.0;",
            "double hz = 60.0;",
            "float dt = 1.0f / 60.0f;",
            "double ms = 1000.0 / 60;",
            "double ms = 1000.0/60.0;",
            "double ms = 16.66;",
            "double ms = 16.666667;",
            "double ms = 33.33;",
        ):
            with self.subTest(snippet=snippet):
                self.assertEqual(rules(snippet), ["magic.hz"])

    def test_vi_retrace_floor_clamp(self) -> None:
        for snippet in (
            "n = max(retrace_count, 2);",
            "n = MAX(vi_retraces, 1);",
            "if (retrace_count < 2) n = 2;",
            "n = fmaxf(2, retrace);",
            "int vi_floor = 2;",
        ):
            with self.subTest(snippet=snippet):
                self.assertEqual(rules(snippet), ["magic.hz"])

    def test_resolution_numbers(self) -> None:
        for number in ("284", "222", "320", "240", "480", "360", "640", "1920", "1080"):
            with self.subTest(number=number):
                self.assertEqual(rules(f"int w = {number};"), ["magic.resolution"])

    def test_aspect_numbers(self) -> None:
        for snippet in ("float a = 1.333;", "float a = 1.7777f;", "double a = 2.666;"):
            with self.subTest(snippet=snippet):
                self.assertEqual(rules(snippet), ["magic.aspect"])

    def test_reports_path_and_line(self) -> None:
        found = lint({"src/a.c": "int ok = 1;\nint w = 1920;\n"})
        self.assertEqual(len(found), 1)
        self.assertEqual((found[0].path, found[0].line), ("src/a.c", 2))

    def test_header_and_cpp_files_are_linted(self) -> None:
        self.assertEqual(rules("#define W 640", "include/g.h"), ["magic.resolution"])
        self.assertEqual(rules("int w = 640;", "src/g.cpp"), ["magic.resolution"])


class AcceptsClean(unittest.TestCase):
    def test_lookalikes_pass(self) -> None:
        for snippet in (
            "int a = 3200;",
            "int a = 1920000;",
            "float a = 0.240f;",
            "float a = 160.0f;",
            "float a = 600.0f;",
            "float a = 30.5f;",
            "double a = 60.25;",
            "unsigned a = 0x240;",
            "int a = x1080;",
            "float a = 11.333f;",
            "int retrace_count = 0;",
        ):
            with self.subTest(snippet=snippet):
                self.assertEqual(rules(snippet), [])

    def test_comments_and_strings_are_ignored(self) -> None:
        self.assertEqual(rules("// 60.0 and 1920\nint a = 1;"), [])
        self.assertEqual(rules("/* 1080 */ int a = 1;"), [])
        self.assertEqual(rules('const char *s = "1920x1080 at 60.0";'), [])
        self.assertEqual(rules("char c = '6';"), [])

    def test_engine_driven_code_passes(self) -> None:
        code = (
            "double dt = motech_engine_fixed_dt(e);\n"
            "float a = motech_viewport_aspect(w, h, &out);\n"
        )
        self.assertEqual(rules(code), [])


class Exemptions(unittest.TestCase):
    def test_declared_boundary_file_is_skipped(self) -> None:
        code = "/* motech:cartridge-boundary */\nint w = 320;\ndouble hz = 60.0;\n"
        self.assertEqual(rules(code, "src/cart.c"), [])

    def test_marker_only_exempts_its_own_file(self) -> None:
        found = lint(
            {
                "src/cart.c": "/* motech:cartridge-boundary */\nint w = 320;\n",
                "src/game.c": "int w = 320;\n",
            }
        )
        self.assertEqual([f.path for f in found], ["src/game.c"])

    def test_test_fixtures_are_skipped(self) -> None:
        for name in (
            "tests/a.c",
            "test/a.c",
            "fixtures/a.c",
            "src/test_a.c",
            "src/a_test.c",
            "src/deep/tests/a.c",
        ):
            with self.subTest(name=name):
                self.assertEqual(rules("int w = 1920;", name), [])

    def test_hidden_and_build_dirs_are_skipped(self) -> None:
        for name in (".git/a.c", "build/a.c", "build-asan/a.c", "third_party/a.c"):
            with self.subTest(name=name):
                self.assertEqual(rules("int w = 1920;", name), [])

    def test_non_c_files_are_skipped(self) -> None:
        self.assertEqual(rules("1920 60.0", "docs/readme.md"), [])


def clean(code: str, header: str = "") -> list[str]:
    parsed = guard_clean.parse_c("src/a.c", code)
    parsed.declared_docs = {m.group(1) for m in re.finditer(r"(\w+)\(", header)}
    found: list[guard_clean.Violation] = []
    for rule in guard_clean.REGISTRY:
        found.extend(rule.judge(parsed))
    return sorted(v.rule for v in found)


DOC = "/** Does a thing. */\n"


class CleanCodeRules(unittest.TestCase):
    def test_small_documented_function_is_clean(self) -> None:
        self.assertEqual(clean(DOC + "int f(int a) {\n    return a;\n}\n"), [])

    def test_undocumented_function_and_struct(self) -> None:
        self.assertEqual(clean("int f(void) {\n    return 1;\n}\n"), ["clean.undocumented"])
        self.assertEqual(clean("struct S {\n    int a;\n};\n"), ["clean.undocumented"])
        self.assertEqual(clean(DOC + "struct S {\n    int a;\n};\n"), [])

    def test_prototype_docblock_in_a_header_counts(self) -> None:
        code = "int f(void) {\n    return 1;\n}\n"
        self.assertEqual(clean(code, "int f(void);"), [])

    def test_parameter_limit(self) -> None:
        self.assertEqual(clean(DOC + "void f(int a, int b, int c, int d, int e) {\n}\n"), [])
        self.assertEqual(clean(DOC + "void f(int a, int b, int c, int d, int e, int g) {\n}\n"), ["clean.parameters"])

    def test_function_length_limit(self) -> None:
        body = "    a++;\n" * 59
        self.assertEqual(clean(DOC + "void f(int a) {\n" + body + "}\n"), ["clean.function-length"])

    def test_complexity_and_nesting_limits(self) -> None:
        branches = "".join(f"    if (a == {i}) {{\n        a++;\n    }}\n" for i in range(15))
        self.assertEqual(clean(DOC + "void f(int a) {\n" + branches + "}\n"), ["clean.complexity"])
        deep = "if (a) {\n" * 5 + "a++;\n" + "}\n" * 5
        self.assertEqual(clean(DOC + "void f(int a) {\n" + deep + "}\n"), ["clean.nesting"])

    def test_repeated_literals(self) -> None:
        code = DOC + 'void f(void) {\n    g("hello");\n    g("hello");\n    g("hello");\n}\n'
        self.assertEqual(clean(code), ["clean.repeated-literal"])
        self.assertEqual(clean(DOC + 'void f(void) {\n    g("hello");\n    g("hello");\n}\n'), [])

    def test_comments_and_literals_do_not_count(self) -> None:
        code = DOC + 'void f(void) {\n    g("if (a) { while && ||");\n    /* if for while */\n}\n'
        self.assertEqual(clean(code), [])

    def test_duplicate_rule_id_fails_fast(self) -> None:
        with self.assertRaises(ValueError):
            guard_clean.register_rule("clean.function-size", lambda cf: [])

    def test_baseline_only_shrinks(self) -> None:
        v = guard_clean.Violation("clean.complexity", "src/a.c", 1, "x")
        self.assertEqual(guard_clean.apply_baseline([v], {("clean.complexity", "src/a.c"): 1}), [])
        self.assertEqual(len(guard_clean.apply_baseline([v], {})), 1)
        stale = guard_clean.apply_baseline([], {("clean.complexity", "src/a.c"): 1})
        self.assertEqual([s.rule for s in stale], ["clean.baseline-stale"])


class MotechItself(unittest.TestCase):
    def test_repository_is_clean(self) -> None:
        findings: list[guard.Finding] = []
        scanned = guard.check_timing_and_resolution(guard.ROOT, findings)
        self.assertEqual([f.format() for f in findings], [])
        self.assertGreater(scanned, 0)


if __name__ == "__main__":
    unittest.main()
