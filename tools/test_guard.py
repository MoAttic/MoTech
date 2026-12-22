#!/usr/bin/env python3
"""Unit tests for the generic timing and resolution lint of tools/guard.py.

Run with: python3 -I tools/test_guard.py
"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import guard  # noqa: E402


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


class MotechItself(unittest.TestCase):
    def test_repository_is_clean(self) -> None:
        findings: list[guard.Finding] = []
        scanned = guard.check_timing_and_resolution(guard.ROOT, findings)
        self.assertEqual([f.format() for f in findings], [])
        self.assertGreater(scanned, 0)


if __name__ == "__main__":
    unittest.main()
