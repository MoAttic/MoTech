#!/usr/bin/env python3
"""MoTech clean-code analyzer and pluggable rule registry for tools/guard.py.

Pure Python 3 standard library. A C source is parsed once into functions and aggregates,
then every registered CleanRule judges that one parse. A new rule is one function plus one
register_rule call. No rule knows another rule exists.

Modes:
  python3 tools/guard_clean.py --measure DIR   Print measured telemetry for a C tree as JSON.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

C_EXTENSIONS = (".c", ".h")
SKIP_DIRS = {"third_party", "vendor", "extern", "external", "node_modules", "transcripts"}
FIXTURE_DIRS = {"tests", "test", "fixtures", "fixture"}

# Hard limits, mirrored from the house Go checker policy (funlen, gocognit, argument-limit,
# max-control-nesting) and applied to C.
MAX_FUNCTION_LINES = 60
MAX_FUNCTION_STATEMENTS = 40
MAX_COMPLEXITY = 15
MAX_PARAMETERS = 5
MAX_NESTING = 4
MIN_REPEAT_LITERAL_LEN = 4
MAX_LITERAL_REPEATS = 2

_STRING_RE = re.compile(r'"(?:\\.|[^"\\\n])*"')
_CHAR_RE = re.compile(r"(?<![0-9A-Za-z_])'(?:\\.|[^'\\\n])+'")
_DECISION_RE = re.compile(r"\b(?:if|for|while|case)\b|&&|\|\||\?")
_DO_RE = re.compile(r"\bdo\b")
_IDENT_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
_AGGREGATE_RE = re.compile(r"\b(struct|union|enum)\b\s*([A-Za-z_]\w*)?\s*$")
_TRAILING_NAME_RE = re.compile(r"^\s*(?:[*\s]*)([A-Za-z_]\w*)")
_NUMBER_RE = re.compile(r"(?<![\w.])(?:0[xX][0-9a-fA-F]+|\d+(?:\.\d+)?)[fFuUlL]*(?![\w.])")
_STATEMENT_RE =re.compile(r";")
_KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "alignof", "defined"}


def strip_c_comments(text: str) -> str:
    """Replace comments with spaces while preserving line numbers and literals."""
    out: list[str] = []
    i = 0
    n = len(text)
    quote = ""
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if quote:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == quote:
                quote = ""
            i += 1
        elif ch in ('"', "'"):
            quote = ch
            out.append(ch)
            i += 1
        elif ch == "/" and nxt == "/":
            while i < n and text[i] != "\n":
                out.append(" ")
                i += 1
        elif ch == "/" and nxt == "*":
            out.append("  ")
            i += 2
            while i < n:
                if text[i] == "*" and i + 1 < n and text[i + 1] == "/":
                    out.append("  ")
                    i += 2
                    break
                out.append("\n" if text[i] == "\n" else " ")
                i += 1
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def blank_literals(code: str) -> str:
    """Empty the contents of string and char literals, keeping the length and the lines."""
    code = _STRING_RE.sub(lambda m: '"' + " " * (len(m.group(0)) - 2) + '"', code)
    return _CHAR_RE.sub(lambda m: "'" + " " * (len(m.group(0)) - 2) + "'", code)


def blank_preprocessor(code: str) -> str:
    """Blank preprocessor directives, including continued lines, keeping the lines."""
    out: list[str] = []
    continued = False
    for line in code.split("\n"):
        directive = continued or line.lstrip().startswith("#")
        continued = directive and line.rstrip().endswith("\\")
        out.append(" " * len(line) if directive else line)
    return "\n".join(out)


@dataclass
class Violation:
    rule: str
    path: str
    line: int
    message: str


@dataclass
class CFunction:
    name: str
    line: int
    end_line: int
    params: int
    complexity: int
    nesting: int
    statements: int
    documented: bool
    static: bool

    @property
    def length(self) -> int:
        return self.end_line - self.line + 1


@dataclass
class CAggregate:
    name: str
    kind: str
    line: int
    documented: bool


@dataclass
class CFile:
    rel: str
    raw: str
    code: str
    functions: list[CFunction] = field(default_factory=list)
    aggregates: list[CAggregate] = field(default_factory=list)
    declared_docs: set[str] = field(default_factory=set)


def count_params(header: str) -> int:
    """Count the top level parameters of a function header; void and empty are zero."""
    start = header.index("(")
    depth = 0
    commas = 0
    body = ""
    for ch in header[start:]:
        if ch == "(":
            depth += 1
            if depth == 1:
                continue
        elif ch == ")":
            depth -= 1
            if depth == 0:
                break
        elif ch == "," and depth == 1:
            commas += 1
        body += ch
    stripped = body.strip()
    if stripped in ("", "void"):
        return 0
    return commas + 1


def function_name(header: str) -> str:
    """Name a function from the identifier directly before its first parenthesis."""
    before = header[: header.index("(")]
    names = _IDENT_RE.findall(before)
    return names[-1] if names else ""


def has_docblock(raw: str, offset: int) -> bool:
    """True when a slash star star block ends right before the offset, whitespace aside."""
    head = raw[:offset].rstrip()
    if not head.endswith("*/"):
        return False
    start = head.rfind("/*")
    return start >= 0 and head.startswith("/**", start)


def body_metrics(body: str) -> tuple[int, int, int]:
    """Return cyclomatic complexity, max brace nesting and statement count for a body."""
    complexity = 1 + len(_DECISION_RE.findall(body)) - len(_DO_RE.findall(body))
    depth = 0
    deepest = 0
    for ch in body:
        if ch == "{":
            depth += 1
            deepest = max(deepest, depth)
        elif ch == "}":
            depth -= 1
    return complexity, max(deepest - 1, 0), len(_STATEMENT_RE.findall(body))


def classify_header(header: str) -> tuple[str, str] | None:
    """Return (kind, name) when a depth zero brace header opens an aggregate, else None."""
    flat = " ".join(header.split())
    m = _AGGREGATE_RE.search(flat)
    if m:
        return m.group(1), m.group(2) or ""
    return None


def parse_c(rel: str, raw: str) -> CFile:
    """Parse a C file into function definitions and aggregate definitions."""
    code = blank_preprocessor(blank_literals(strip_c_comments(raw)))
    parsed = CFile(rel, raw, code)
    depth = 0
    seg_start = 0
    body_start = -1
    header = ""
    header_off = 0
    for i, ch in enumerate(code):
        if ch == "{":
            if depth == 0:
                header = code[seg_start:i]
                header_off = seg_start + (len(header) - len(header.lstrip()))
                body_start = i
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                _close_top_level(parsed, header.strip(), header_off, body_start, i)
                seg_start = i + 1
        elif ch == ";" and depth == 0:
            seg_start = i + 1
    return parsed


def _close_top_level(parsed: CFile, header: str, off: int, open_i: int, close_i: int) -> None:
    """Record the top level brace block that just closed as a function or an aggregate."""
    code = parsed.code
    line = code.count("\n", 0, off) + 1
    kind = classify_header(header)
    if kind and "(" not in header:
        parsed.aggregates.append(CAggregate(kind[1], kind[0], line, has_docblock(parsed.raw, off)))
        return
    if "(" not in header or "=" in header.split("(")[0]:
        return
    name = function_name(header)
    if not name or name in _KEYWORDS:
        return
    body = code[open_i : close_i + 1]
    cx, nest, stmts = body_metrics(body)
    parsed.functions.append(
        CFunction(
            name=name,
            line=line,
            end_line=code.count("\n", 0, close_i) + 1,
            params=count_params(header),
            complexity=cx,
            nesting=nest,
            statements=stmts,
            documented=has_docblock(parsed.raw, off),
            static=bool(re.match(r"\s*(?:\w+\s+)*static\b", header.split("(")[0])),
        )
    )


@dataclass
class CleanRule:
    """One pluggable guardrail: a stable id, a judge over a parsed file, and its advice."""

    rule: str
    judge: Callable[[CFile], list[Violation]]


REGISTRY: list[CleanRule] = []


def register_rule(rule: str, judge: Callable[[CFile], list[Violation]]) -> None:
    """Add a rule to the registry; a duplicate id is a programming error and fails fast."""
    if any(r.rule == rule for r in REGISTRY):
        raise ValueError(f"duplicate clean rule {rule}")
    REGISTRY.append(CleanRule(rule, judge))


def judge_function_size(cf: CFile) -> list[Violation]:
    """Single responsibility: a function stays under the line and statement caps."""
    found: list[Violation] = []
    for fn in cf.functions:
        if fn.length > MAX_FUNCTION_LINES:
            found.append(Violation("clean.function-length", cf.rel, fn.line,
                                   f'"{fn.name}" is {fn.length} lines, limit {MAX_FUNCTION_LINES}; split it'))
        elif fn.statements > MAX_FUNCTION_STATEMENTS:
            found.append(Violation("clean.function-length", cf.rel, fn.line,
                                   f'"{fn.name}" has {fn.statements} statements, limit {MAX_FUNCTION_STATEMENTS}; split it'))
    return found


def judge_function_complexity(cf: CFile) -> list[Violation]:
    """Cyclomatic complexity and block nesting stay under their caps."""
    found: list[Violation] = []
    for fn in cf.functions:
        if fn.complexity > MAX_COMPLEXITY:
            found.append(Violation("clean.complexity", cf.rel, fn.line,
                                   f'"{fn.name}" has complexity {fn.complexity}, limit {MAX_COMPLEXITY}; extract branches'))
        if fn.nesting > MAX_NESTING:
            found.append(Violation("clean.nesting", cf.rel, fn.line,
                                   f'"{fn.name}" nests {fn.nesting} deep, limit {MAX_NESTING}; use early returns'))
    return found


def judge_parameters(cf: CFile) -> list[Violation]:
    """A function takes at most the parameter cap; more belongs in a struct."""
    return [
        Violation("clean.parameters", cf.rel, fn.line,
                  f'"{fn.name}" takes {fn.params} parameters, limit {MAX_PARAMETERS}; pass a struct')
        for fn in cf.functions
        if fn.params > MAX_PARAMETERS
    ]


def judge_repeated_literals(cf: CFile) -> list[Violation]:
    """A string literal repeated past the cap in one file must become a named constant."""
    text = blank_preprocessor(strip_c_comments(cf.raw))
    counts = Counter(m.group(0) for m in _STRING_RE.finditer(text))
    first: dict[str, int] = {}
    for m in _STRING_RE.finditer(text):
        first.setdefault(m.group(0), text.count("\n", 0, m.start()) + 1)
    return [
        Violation("clean.repeated-literal", cf.rel, first[lit],
                  f"string {lit} repeats {n} times, limit {MAX_LITERAL_REPEATS}; name it once")
        for lit, n in counts.items()
        if len(lit) - 2 >= MIN_REPEAT_LITERAL_LEN and n > MAX_LITERAL_REPEATS
    ]


def judge_docblocks(cf: CFile) -> list[Violation]:
    """Every function and every struct, union or enum definition carries a docblock."""
    found = [
        Violation("clean.undocumented", cf.rel, fn.line, f'function "{fn.name}" has no docblock')
        for fn in cf.functions
        if not fn.documented and fn.name not in cf.declared_docs
    ]
    found.extend(
        Violation("clean.undocumented", cf.rel, ag.line, f'{ag.kind} "{ag.name or "(anonymous)"}" has no docblock')
        for ag in cf.aggregates
        if not ag.documented
    )
    return found


register_rule("clean.function-size", judge_function_size)
register_rule("clean.undocumented", judge_docblocks)
register_rule("clean.function-complexity", judge_function_complexity)
register_rule("clean.parameters", judge_parameters)
register_rule("clean.repeated-literal", judge_repeated_literals)


def is_fixture(rel: Path) -> bool:
    """Test fixtures and test files are measured but never judged."""
    return (
        any(part in FIXTURE_DIRS for part in rel.parts[:-1])
        or rel.name.startswith("test_")
        or rel.stem.endswith(("_test", "_tests"))
    )


def c_files(root: Path) -> list[Path]:
    """List C sources and headers under root in a stable order."""
    found: list[Path] = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d for d in dirnames if not d.startswith(".") and not d.startswith(("build", "cmake-build")) and d not in SKIP_DIRS
        )
        found.extend(Path(dirpath) / n for n in sorted(filenames) if n.endswith(C_EXTENSIONS))
    return found


def documented_prototypes(root: Path) -> set[str]:
    """Names of functions whose public header prototype carries a docblock."""
    names: set[str] = set()
    for path in c_files(root / "include"):
        raw = path.read_text(encoding="utf-8", errors="ignore")
        for block in re.finditer(r"/\*\*.*?\*/", raw, re.S):
            rest = raw[block.end() :]
            end = min((i for i in (rest.find(";"), rest.find("{")) if i >= 0), default=-1)
            decl = rest[:end] if end >= 0 else ""
            if "(" in decl and not decl.lstrip().startswith(("typedef", "#")):
                names.add(function_name(decl))
    names.discard("")
    return names


def check_clean_code(root: Path) -> tuple[list[Violation], int]:
    """Run every registered rule over the library sources under root/src.

    Returns the violations and the number of functions judged."""
    found: list[Violation] = []
    judged = 0
    declared = documented_prototypes(root)
    for path in c_files(root / "src"):
        rel = path.relative_to(root)
        if is_fixture(rel):
            continue
        parsed = parse_c(rel.as_posix(), path.read_text(encoding="utf-8", errors="ignore"))
        parsed.declared_docs = declared
        judged += len(parsed.functions)
        for rule in REGISTRY:
            found.extend(rule.judge(parsed))
    return found, judged


BASELINE_FILE = "tools/guard_clean.baseline"


def load_baseline(root: Path) -> dict[tuple[str, str], int]:
    """Read the shrink only ratchet: one `rule path count` line per known group."""
    path = root / BASELINE_FILE
    if not path.is_file():
        return {}
    allowed: dict[tuple[str, str], int] = {}
    for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip():
            continue
        parts = line.split()
        if len(parts) != 3 or not parts[2].isdigit():
            raise ValueError(f"{BASELINE_FILE}:{lineno}: expected `rule path count`")
        allowed[(parts[0], parts[1])] = int(parts[2])
    return allowed


def group_counts(found: list[Violation]) -> dict[tuple[str, str], int]:
    """Count violations per rule and file."""
    return dict(Counter((v.rule, v.path) for v in found))


def apply_baseline(found: list[Violation], allowed: dict[tuple[str, str], int]) -> list[Violation]:
    """Fail a group that grew and a baseline line that no longer matches, so debt only shrinks."""
    counts = group_counts(found)
    failures = [v for v in found if counts[(v.rule, v.path)] > allowed.get((v.rule, v.path), 0)]
    for (rule, path), limit in sorted(allowed.items()):
        have = counts.get((rule, path), 0)
        if have < limit:
            failures.append(
                Violation(
                    "clean.baseline-stale",
                    BASELINE_FILE,
                    0,
                    f"{rule} {path} now has {have}, baseline says {limit}; lower the baseline line",
                )
            )
    return failures


def render_baseline(found: list[Violation]) -> str:
    """Render the baseline text for the current violations."""
    return "".join(f"{r} {p} {n}\n" for (r, p), n in sorted(group_counts(found).items()))


def measure(root: Path) -> dict[str, object]:
    """Measure functions, aggregates, complexity, docblocks and literals for a C tree."""
    funcs: list[tuple[str, CFunction]] = []
    aggs: list[CAggregate] = []
    strings = 0
    numbers = 0
    repeated = 0
    files = 0
    for path in c_files(root):
        rel = path.relative_to(root)
        if is_fixture(rel):
            continue
        raw = path.read_text(encoding="utf-8", errors="ignore")
        parsed = parse_c(rel.as_posix(), raw)
        files += 1
        funcs.extend((parsed.rel, f) for f in parsed.functions)
        aggs.extend(parsed.aggregates)
        text = blank_preprocessor(strip_c_comments(raw))
        counts = Counter(m.group(0) for m in _STRING_RE.finditer(text))
        strings += sum(counts.values())
        bare = blank_preprocessor(blank_literals(strip_c_comments(raw)))
        numbers += sum(1 for m in _NUMBER_RE.findall(bare) if m not in ("0", "1", "2"))
        repeated += sum(
            n for lit, n in counts.items() if len(lit) - 2 >= MIN_REPEAT_LITERAL_LEN and n > MAX_LITERAL_REPEATS
        )
    n = max(len(funcs), 1)
    return {
        "files": files,
        "functions": len(funcs),
        "structs": len(aggs),
        "functions_over_60_lines": sum(1 for _, f in funcs if f.length > MAX_FUNCTION_LINES),
        "functions_over_40_statements": sum(1 for _, f in funcs if f.statements > MAX_FUNCTION_STATEMENTS),
        "functions_over_15_complexity": sum(1 for _, f in funcs if f.complexity > MAX_COMPLEXITY),
        "functions_over_4_nesting": sum(1 for _, f in funcs if f.nesting > MAX_NESTING),
        "functions_over_5_params": sum(1 for _, f in funcs if f.params > MAX_PARAMETERS),
        "max_function_lines": max((f.length for _, f in funcs), default=0),
        "max_complexity": max((f.complexity for _, f in funcs), default=0),
        "mean_function_lines": round(sum(f.length for _, f in funcs) / n, 1),
        "mean_complexity": round(sum(f.complexity for _, f in funcs) / n, 2),
        "functions_documented": sum(1 for _, f in funcs if f.documented),
        "structs_documented": sum(1 for a in aggs if a.documented),
        "string_literals": strings,
        "numeric_literals_not_0_1_2": numbers,
        "string_literals_in_repeats": repeated,
        "worst_functions": [
            {"file": r, "name": f.name, "lines": f.length, "complexity": f.complexity}
            for r, f in sorted(funcs, key=lambda x: (-x[1].complexity, -x[1].length))[:8]
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="MoTech clean-code analyzer")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--measure", metavar="DIR")
    group.add_argument("--baseline", metavar="DIR", help="Print the ratchet baseline for DIR")
    args = parser.parse_args()
    root = Path(args.measure or args.baseline).resolve()
    if not root.is_dir():
        print(f"guard_clean: {root} is not a directory", file=sys.stderr)
        return 2
    if args.baseline:
        print(render_baseline(check_clean_code(root)[0]), end="")
        return 0
    print(json.dumps(measure(root), indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
