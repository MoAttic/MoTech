#!/usr/bin/env python3
"""MoTech standalone architectural, C23 safety, hygiene, and 1:1 docs guardrail.

Pure Python 3 standard library. Zero external dependencies. Zero waivers.

Modes:
  python3 tools/guard.py --check          Verify all guardrails and docs parity.
  python3 tools/guard.py --generate-docs  Regenerate 1:1 docs/Source/ and index blocks.
  python3 tools/guard.py --game-root DIR  Lint a GameMod repository for bare Hz, tick, pixel
                                          resolution and aspect numbers.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# ============================================================================
# Acyclic Module Dependency Graph (hard contract)
# ============================================================================
# Every header and source belongs to one module. Each module may only depend
# on itself and the modules listed in MODULE_DEPS.

MODULE_DEPS: dict[str, set[str]] = {
    "contracts": set(),
    "input": {"contracts"},
    "core": {"contracts", "input"},
    "pack": {"contracts", "core"},
    "ui": {"contracts", "core"},
    "render": {"contracts", "core", "ui"},
    "audio": {"contracts", "core"},
    "physics": {"contracts", "core"},
    "net": {"contracts", "core"},
    "interp": {"contracts"},
    "viewport": {"contracts"},
    "conformance": {
        "contracts",
        "core",
        "input",
        "interp",
        "viewport",
        "pack",
        "ui",
        "render",
        "audio",
        "physics",
        "net",
    },
}

HEADER_MODULE: dict[str, str] = {
    "motech/status.h": "contracts",
    "motech/vec3.h": "contracts",
    "motech/plugin.h": "contracts",
    "motech/fs.h": "contracts",
    "motech/cvar.h": "core",
    "motech/console.h": "core",
    "motech/config.h": "core",
    "motech/engine.h": "core",
    "motech/input.h": "input",
    "motech/pack.h": "pack",
    "motech/ui.h": "ui",
    "motech/font.h": "ui",
    "motech/render.h": "render",
    "motech/scene.h": "render",
    "motech/audio.h": "audio",
    "motech/physics.h": "physics",
    "motech/net.h": "net",
    "motech/interp.h": "interp",
    "motech/viewport.h": "viewport",
    "motech/conformance.h": "conformance",
}

# Sole ABI-only struct include allowed from core engine.c into pack.h
# (engine.c does not link motech_pack; it dispatches through MoTechPackApi).
ALLOWED_ABI_ONLY_INCLUDES: set[tuple[str, str]] = {
    ("src/core/engine.c", "motech/pack.h"),
}

SOURCE_MODULE: dict[str, str] = {
    "src/core/plugin.c": "contracts",
    "src/core/fs.c": "contracts",
    "src/core/internal.h": "core",
    "src/core/cvar.c": "core",
    "src/core/console.c": "core",
    "src/core/config.c": "core",
    "src/core/engine.c": "core",
    "src/input/input.c": "input",
    "src/pack/validate.c": "pack",
    "src/pack/vfs.c": "pack",
    "src/pack/manifest.c": "pack",
    "src/ui/ui.c": "ui",
    "src/ui/font.c": "ui",
    "src/ui/font_data.c": "ui",
    "src/ui/font_data.h": "ui",
    "src/render/render.c": "render",
    "src/render/scene.c": "render",
    "src/audio/audio.c": "audio",
    "src/physics/physics.c": "physics",
    "src/net/net.c": "net",
    "src/core/conformance.c": "conformance",
    "src/core/conformance_net.c": "conformance",
    "src/core/conformance_timing.c": "conformance",
    "src/interp/interp.c": "interp",
    "src/viewport/viewport.c": "viewport",
}

# ============================================================================
# Hard C23 Safety & Hygiene Bans
# ============================================================================

BANNED_CALLS = (
    "strcpy",
    "strcat",
    "sprintf",
    "vsprintf",
    "gets",
    "scanf",
    "sscanf",
    "atoi",
    "atol",
    "atoll",
    "atof",
    "strtok",
    "rand",
    "srand",
    "system",
    "popen",
    "tmpnam",
    "mktemp",
    "alloca",
)
BANNED_CALL_RE = re.compile(r"\b(" + "|".join(BANNED_CALLS) + r")\s*\(")
STDIO_LEAK_RE = re.compile(r"\b(printf|vprintf|puts|putchar)\s*\(")
FPRINTF_RE = re.compile(r"\bfprintf\s*\(")
SUPPRESSION_RE = re.compile(
    r"(#\s*pragma\s+(GCC|clang)\s+diagnostic|\bNOLINT(NEXTLINE|BEGIN|END)?\b)"
)
COMPILER_EXT_RE = re.compile(r"(\b__attribute__\b|\b__extension__\b|#\s*pragma\s+once\b)")
PLACEHOLDER_RE = re.compile(r"\b(TODO|FIXME|XXX|HACK)\b")
INTERNAL_LEAK_RE = re.compile(
    r"(\bruling\s+\d+\b|\babuservices\b|\bdevbox\d*\b|\.mo\.internal\b|\bmotoolchain\b)",
    re.IGNORECASE,
)
GAME_NAME_RE = re.compile(
    r"(\bmonkeywars\b|\bragewars\b|\bdutyfree\b|\bnewsanfran\b"
    r"|\bbattletanx\b|\btimesplitters\b|\bturok\b)",
    re.IGNORECASE,
)

OS_HEADER_RE = re.compile(
    r"^\s*#\s*include\s*<(unistd\.h|strings\.h|pthread\.h|dlfcn\.h|fcntl\.h|"
    r"dirent\.h|ftw\.h|sys/[^>]+\.h|windows\.h|winsock2\.h|mach/[^>]+\.h|android/[^>]+\.h)>"
)
OS_IFDEF_RE = re.compile(
    r"^\s*#\s*(if|ifdef|ifndef|elif)\b.*(_WIN32|_WIN64|__linux__|__APPLE__|__ANDROID__|__unix__|__posix__)"
)
# Only src/core/fs.c may host the optional POSIX fallback implementation of MoTechFs.
OS_ADAPTER_ALLOWLIST = {"src/core/fs.c"}
MAX_HEADER_LINES = 400
MAX_SOURCE_LINES = 1050
MAX_DOC_LINES = 150
MAX_DOC_BYTES = 8192

PASCAL_STEM_RE = re.compile(r"^[A-Z][A-Za-z0-9]*$")
META_LEAK_PATTERNS = (
    re.compile(r"add a line on this page", re.IGNORECASE),
    re.compile(r"must be renamed here", re.IGNORECASE),
    re.compile(r"how to write and maintain", re.IGNORECASE),
    re.compile(r"pages in `docs/` must", re.IGNORECASE),
)

TOP_LEVEL_TOPICS = [
    ("Home", "Overview and module index."),
    ("Architecture", "Module layout, boot contract, loop, and packs."),
    ("Guardrails", "Enforced module DAG, C23 safety bans, and zero-waiver CI gates."),
    ("PluginAbi", "Plugin kinds, ABI versioning, and GameMod host table."),
    ("C23SafetyAndTesting", "Compiler flags, sanitizers, clang-tidy, and sub 100 ms tests."),
    ("GameModConformance", "Executable GameMod compliance checks."),
    ("Meta", "Rules for authoring and checking pages in `docs/`."),
]

DOC_GENERATED_MARKER = "<!-- motech:generated, do not edit by hand -->"


@dataclass
class Finding:
    rule: str
    path: str
    line: int
    message: str

    def format(self) -> str:
        loc = f"{self.path}:{self.line}" if self.line > 0 else self.path
        return f"{loc}: {self.rule}: {self.message}"


def strip_c_comments(text: str) -> str:
    """Replace comments with spaces while preserving line numbers."""
    out: list[str] = []
    i = 0
    n = len(text)
    in_str = False
    in_chr = False
    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
        elif in_chr:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(nxt)
                i += 2
                continue
            if ch == "'":
                in_chr = False
            i += 1
        elif ch == '"':
            in_str = True
            out.append(ch)
            i += 1
        elif ch == "'":
            in_chr = True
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


def rel_str(path: Path) -> str:
    return path.relative_to(ROOT).as_posix()


def to_pascal(stem: str) -> str:
    parts = [p for p in re.split(r"[^A-Za-z0-9]+", stem) if p]
    return "".join(p[0].upper() + p[1:] for p in parts)


# ============================================================================
# Docblock Parser & 1:1 Source Page Generator
# ============================================================================


@dataclass
class DocSymbol:
    name: str
    kind: str  # "function" | "type" | "enum" | "typedef"
    summary: str
    behavior: str = ""
    invariant: str = ""
    hazard: str = ""
    file_rel: str = ""
    line: int = 0


@dataclass
class ModuleSpec:
    root_dir: str        # "src" or "include"
    dirs: tuple[str, ...]  # e.g. ("core",), ("motech",)
    name: str            # exact file stem, e.g. "cvar", "vfs", "status"
    rel_doc_path: str    # e.g. "docs/src/core/cvar.md"
    module: str
    header_rel: str | None
    source_rel: str | None
    module_desc: str = ""
    symbols: list[DocSymbol] = field(default_factory=list)
    includes: list[str] = field(default_factory=list)

    @property
    def doc_rel(self) -> Path:
        return Path(self.rel_doc_path).relative_to("docs")

    @property
    def key(self) -> str:
        return self.doc_rel.with_suffix("").as_posix()


DOCBLOCK_RE = re.compile(r"/\*\*(.*?)\*/", re.DOTALL)


def parse_docblocks(path: Path) -> tuple[str, list[DocSymbol]]:
    """Extract @module description and symbol docblocks from a C header/source."""
    text = path.read_text(encoding="utf-8")
    module_desc = ""
    symbols: list[DocSymbol] = []
    f_rel = rel_str(path)

    for m in DOCBLOCK_RE.finditer(text):
        raw_block = m.group(1)
        lines = []
        for ln in raw_block.splitlines():
            cleaned = re.sub(r"^\s*\*\s?", "", ln).strip()
            if cleaned:
                lines.append(cleaned)

        if any(ln.startswith("@module") for ln in lines):
            parts = []
            for ln in lines:
                if ln.startswith("@module"):
                    parts.append(ln[len("@module") :].strip())
                elif not ln.startswith("@"):
                    parts.append(ln)
            module_desc = " ".join(p for p in parts if p).strip()
            continue

        summary_parts: list[str] = []
        behavior_parts: list[str] = []
        invariant_parts: list[str] = []
        hazard_parts: list[str] = []
        current = "summary"
        for ln in lines:
            if ln.startswith("@behavior"):
                current = "behavior"
                behavior_parts.append(ln[len("@behavior") :].strip())
            elif ln.startswith("@invariant"):
                current = "invariant"
                invariant_parts.append(ln[len("@invariant") :].strip())
            elif ln.startswith("@hazard"):
                current = "hazard"
                hazard_parts.append(ln[len("@hazard") :].strip())
            elif ln.startswith("@"):
                current = "other"
            else:
                if current == "summary":
                    summary_parts.append(ln)
                elif current == "behavior":
                    behavior_parts.append(ln)
                elif current == "invariant":
                    invariant_parts.append(ln)
                elif current == "hazard":
                    hazard_parts.append(ln)

        # Find the immediately following declaration line
        after = text[m.end() :]
        decl_lines = []
        for ln in after.splitlines():
            s = ln.strip()
            if not s:
                if decl_lines:
                    break
                continue
            decl_lines.append(s)
            if ";" in s or "{" in s or ")" in s:
                break
        decl = " ".join(decl_lines)
        line_no = text[: m.end()].count("\n") + 1

        sym_name, sym_kind = extract_symbol_from_decl(decl)
        if sym_name:
            symbols.append(
                DocSymbol(
                    name=sym_name,
                    kind=sym_kind,
                    summary=" ".join(summary_parts).strip(),
                    behavior=" ".join(behavior_parts).strip(),
                    invariant=" ".join(invariant_parts).strip(),
                    hazard=" ".join(hazard_parts).strip(),
                    file_rel=f_rel,
                    line=line_no,
                )
            )
    return module_desc, symbols


def extract_symbol_from_decl(decl: str) -> tuple[str | None, str]:
    if not decl:
        return None, ""
    m = re.match(r"^typedef\s+enum\s+([A-Za-z_][A-Za-z0-9_]*)", decl)
    if m:
        return m.group(1), "enum"
    m = re.match(r"^typedef\s+struct\s+([A-Za-z_][A-Za-z0-9_]*)", decl)
    if m:
        return m.group(1), "type"
    m = re.match(r"^typedef\s+.*\b\(\s*\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)", decl)
    if m:
        return m.group(1), "typedef"
    m = re.match(r"^enum\s+([A-Za-z_][A-Za-z0-9_]*)", decl)
    if m:
        return m.group(1), "enum"
    m = re.match(r"^struct\s+([A-Za-z_][A-Za-z0-9_]*)", decl)
    if m:
        return m.group(1), "type"
    # Function prototype or definition
    m = re.search(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(", decl)
    if m and not decl.startswith("#"):
        return m.group(1), "function"
    return None, ""


def rel_doc_link(from_doc: Path, to_doc: Path, frag: str = "") -> str:
    target = os.path.relpath(to_doc.as_posix(), from_doc.parent.as_posix()).replace(os.sep, "/")
    return f"{target}#{frag}" if frag else target


def discover_modules() -> list[ModuleSpec]:
    """Mirror each source unit and header-only contract 1:1 with exact folder casing and nesting."""
    headers: dict[str, Path] = {}
    for hp in sorted((ROOT / "include" / "motech").glob("*.h")):
        headers[hp.stem] = hp

    sources: dict[tuple[str, str], Path] = {}
    for sp in sorted((ROOT / "src").glob("*/*.c")):
        sources[(sp.parent.name, sp.stem)] = sp

    paired_headers: set[str] = set()
    modules: list[ModuleSpec] = []

    for (folder_raw, stem), sp in sorted(sources.items()):
        hp = headers.get(stem)
        if stem == "validate" and "pack" in headers:
            hp = None
        if stem == "vfs" and "pack" in headers:
            hp = headers["pack"]
        if hp is not None:
            paired_headers.add(hp.stem)

        s_rel = rel_str(sp)
        h_rel = rel_str(hp) if hp is not None else None
        mod_name = SOURCE_MODULE.get(s_rel, folder_raw)

        desc = ""
        syms: list[DocSymbol] = []
        incs: list[str] = []
        if hp is not None:
            h_desc, h_syms = parse_docblocks(hp)
            if h_desc:
                desc = h_desc
            syms.extend(h_syms)
            incs.extend(extract_local_includes(hp))
        s_desc, _ = parse_docblocks(sp)
        if not desc and s_desc:
            desc = s_desc
        incs.extend(extract_local_includes(sp))

        modules.append(
            ModuleSpec(
                root_dir="src",
                dirs=(folder_raw,),
                name=stem,
                rel_doc_path=f"docs/src/{folder_raw}/{stem}.md",
                module=mod_name,
                header_rel=h_rel,
                source_rel=s_rel,
                module_desc=desc or f"Implementation unit `{s_rel}`.",
                symbols=syms,
                includes=sorted(set(incs)),
            )
        )

    for stem, hp in sorted(headers.items()):
        if stem in paired_headers:
            continue
        h_rel = rel_str(hp)
        mod_name = HEADER_MODULE.get(h_rel.removeprefix("include/"), "contracts")
        desc, syms = parse_docblocks(hp)
        modules.append(
            ModuleSpec(
                root_dir="include",
                dirs=("motech",),
                name=stem,
                rel_doc_path=f"docs/include/motech/{stem}.md",
                module=mod_name,
                header_rel=h_rel,
                source_rel=None,
                module_desc=desc or f"Header contract `{h_rel}`.",
                symbols=syms,
                includes=sorted(set(extract_local_includes(hp))),
            )
        )

    modules.sort(key=lambda m: (m.root_dir, m.dirs, m.name))
    return modules


def extract_local_includes(path: Path) -> list[str]:
    text = path.read_text(encoding="utf-8")
    return re.findall(r'^\s*#\s*include\s+"([^"]+)"', text, re.MULTILINE)


def render_generated_docs(modules: list[ModuleSpec]) -> dict[str, str]:
    """Return map of repo-relative doc path -> exact generated markdown."""
    out: dict[str, str] = {}

    header_to_mod: dict[str, ModuleSpec] = {}
    for mod in modules:
        if mod.header_rel:
            short = mod.header_rel.removeprefix("include/")
            header_to_mod[short] = mod

    by_key = {m.key: m for m in modules}
    used_by: dict[str, list[str]] = {m.key: [] for m in modules}
    uses_map: dict[str, list[str]] = {}
    for mod in modules:
        u_keys = sorted(
            {
                header_to_mod[inc].key
                for inc in mod.includes
                if inc in header_to_mod and header_to_mod[inc].key != mod.key
            }
        )
        uses_map[mod.key] = u_keys
        for target in u_keys:
            used_by[target].append(mod.key)

    for idx, mod in enumerate(modules):
        here = mod.doc_rel
        prev_link = (
            f"[Prev]({rel_doc_link(here, modules[idx - 1].doc_rel)})" if idx > 0 else "Prev"
        )
        up_link = f"[Up]({rel_doc_link(here, Path('Home.md'))})"
        next_link = (
            f"[Next]({rel_doc_link(here, modules[idx + 1].doc_rel)})"
            if idx + 1 < len(modules)
            else "Next"
        )

        lines: list[str] = [
            DOC_GENERATED_MARKER,
            f"{prev_link} | {up_link} | {next_link}",
            "",
            f"# {mod.name}",
            "",
            mod.module_desc,
            "",
            f"- Module: `{mod.module}`",
        ]
        if mod.header_rel:
            lines.append(f"- Header: `{mod.header_rel}`")
        if mod.source_rel:
            lines.append(f"- Source: `{mod.source_rel}`")

        types = [s for s in mod.symbols if s.kind in ("type", "enum", "typedef")]
        funcs = [s for s in mod.symbols if s.kind == "function"]

        if types:
            lines.extend(["", "## Types", ""])
            for sym in types:
                detail = sym.behavior or sym.summary
                lines.append(f"- `{sym.name}`: {detail}")

        if funcs:
            lines.extend(["", "## Functions", ""])
            for sym in funcs:
                detail = sym.behavior or sym.summary
                lines.append(f"- `{sym.name}`: {detail}")

        uses_txt = (
            ", ".join(
                f"[{by_key[k].name}]({rel_doc_link(here, by_key[k].doc_rel)})"
                for k in uses_map[mod.key]
            )
            or "none"
        )
        used_by_txt = (
            ", ".join(
                f"[{by_key[k].name}]({rel_doc_link(here, by_key[k].doc_rel)})"
                for k in sorted(used_by[mod.key])
            )
            or "none"
        )
        lines.extend(
            [
                "",
                "---",
                "",
                "## Related",
                "",
                f"- Module: `{mod.module}`",
                f"- Uses: {uses_txt}",
                f"- Used By: {used_by_txt}",
                "",
            ]
        )
        out[mod.rel_doc_path] = "\n".join(lines)

    # PointerHazards.md
    hazards: list[tuple[ModuleSpec, DocSymbol]] = []
    for mod in modules:
        for sym in mod.symbols:
            if sym.hazard:
                hazards.append((mod, sym))
    h_lines = [
        DOC_GENERATED_MARKER,
        "[Up](Home.md)",
        "",
        "# Pointer Hazards",
        "",
        "Every `@hazard` tag declared in public engine contracts.",
        "",
    ]
    if hazards:
        for mod, sym in hazards:
            h_lines.append(f"- `{sym.name}` ([{mod.name}]({mod.doc_rel.as_posix()})): {sym.hazard}")
    else:
        h_lines.append("No `@hazard` tags are currently declared.")
    h_lines.append("")
    out["docs/PointerHazards.md"] = "\n".join(h_lines)

    return out


def render_home_modules_block(modules: list[ModuleSpec]) -> str:
    lines = [
        "<!-- motech:modules:begin -->",
        "## Source Modules",
        "",
        "- [PointerHazards](PointerHazards.md): every `@hazard` tag in public contracts.",
    ]
    for root_dir in sorted({m.root_dir for m in modules}):
        lines.extend(["", f"### {root_dir}", ""])
        by_dir: dict[tuple[str, ...], list[ModuleSpec]] = {}
        for mod in modules:
            if mod.root_dir == root_dir:
                by_dir.setdefault(mod.dirs, []).append(mod)
        for dirs in sorted(by_dir):
            if dirs:
                lines.append(f"- {'/'.join(dirs)}")
                indent = "  "
            else:
                indent = ""
            for mod in by_dir[dirs]:
                n_funcs = sum(1 for s in mod.symbols if s.kind == "function")
                n_types = sum(1 for s in mod.symbols if s.kind != "function")
                lines.append(
                    f"{indent}- [{mod.name}]({mod.doc_rel.as_posix()}): {mod.module}, "
                    f"{n_funcs} functions, {n_types} types"
                )
    lines.append("<!-- motech:modules:end -->")
    return "\n".join(lines)


def render_sidebar_modules_block(modules: list[ModuleSpec]) -> str:
    lines = [
        "<!-- motech:modules:begin -->",
        "* [PointerHazards](PointerHazards.md)",
    ]
    for root_dir in sorted({m.root_dir for m in modules}):
        lines.append(f"* {root_dir}")
        by_dir: dict[tuple[str, ...], list[ModuleSpec]] = {}
        for mod in modules:
            if mod.root_dir == root_dir:
                by_dir.setdefault(mod.dirs, []).append(mod)
        for dirs in sorted(by_dir):
            if dirs:
                lines.append(f"  * {'/'.join(dirs)}")
                indent = "    "
            else:
                indent = "  "
            for mod in by_dir[dirs]:
                lines.append(f"{indent}* [{mod.name}]({mod.doc_rel.as_posix()})")
    lines.append("<!-- motech:modules:end -->")
    return "\n".join(lines)


def replace_marker_block(text: str, begin: str, end: str, replacement: str) -> str:
    pattern = re.compile(re.escape(begin) + r".*?" + re.escape(end), re.DOTALL)
    if not pattern.search(text):
        raise ValueError(f"Missing marker pair {begin} .. {end}")
    return pattern.sub(replacement, text, count=1)


# ============================================================================
# Hard Guardrail Checks
# ============================================================================


def verify_graph_acyclic(findings: list[Finding]) -> None:
    state: dict[str, int] = {}

    def visit(node: str) -> bool:
        st = state.get(node, 0)
        if st == 1:
            return False
        if st == 2:
            return True
        state[node] = 1
        for dep in MODULE_DEPS.get(node, set()):
            if dep not in MODULE_DEPS or not visit(dep):
                return False
        state[node] = 2
        return True

    for node in sorted(MODULE_DEPS):
        if not visit(node):
            findings.append(
                Finding(
                    "graph.cycle",
                    "tools/guard.py",
                    1,
                    f'MODULE_DEPS contains a cycle or unknown node reachable from "{node}"',
                )
            )
            return


def check_module_graph(findings: list[Finding]) -> None:
    verify_graph_acyclic(findings)
    files_to_check = (
        sorted((ROOT / "include" / "motech").glob("*.h"))
        + sorted((ROOT / "src").glob("*/*.[ch]"))
        + sorted((ROOT / "plugins").glob("*/*.cpp"))
    )
    for path in files_to_check:
        f_rel = rel_str(path)
        text = path.read_text(encoding="utf-8")
        if f_rel.startswith("include/"):
            short = f_rel.removeprefix("include/")
            if short not in HEADER_MODULE:
                findings.append(
                    Finding(
                        "graph.unclassified",
                        f_rel,
                        1,
                        "Public header is missing from HEADER_MODULE in tools/guard.py",
                    )
                )
                continue
            my_mod = HEADER_MODULE[short]
        else:
            if f_rel not in SOURCE_MODULE:
                findings.append(
                    Finding(
                        "graph.unclassified",
                        f_rel,
                        1,
                        "Source file is missing from SOURCE_MODULE in tools/guard.py",
                    )
                )
                continue
            my_mod = SOURCE_MODULE[f_rel]

        allowed_deps = MODULE_DEPS.get(my_mod, set())
        for lineno, line in enumerate(text.splitlines(), 1):
            m = re.match(r'^\s*#\s*include\s+"([^"]+)"', line)
            if not m:
                continue
            inc = m.group(1)
            if ".." in inc.split("/"):
                findings.append(
                    Finding(
                        "include.no-parent-traversal",
                        f_rel,
                        lineno,
                        f'Cross-module relative include "{inc}" is forbidden',
                    )
                )
                continue
            if not inc.startswith("motech/"):
                if f_rel.startswith("include/"):
                    findings.append(
                        Finding(
                            "include.private-from-public",
                            f_rel,
                            lineno,
                            f'Public header includes non-public "{inc}"',
                        )
                    )
                continue
            if inc not in HEADER_MODULE:
                findings.append(
                    Finding(
                        "include.unknown-header",
                        f_rel,
                        lineno,
                        f'Unknown MoTech header "{inc}"',
                    )
                )
                continue
            if (f_rel, inc) in ALLOWED_ABI_ONLY_INCLUDES:
                continue
            target_mod = HEADER_MODULE[inc]
            if target_mod != my_mod and target_mod not in allowed_deps:
                findings.append(
                    Finding(
                        "graph.forbidden-edge",
                        f_rel,
                        lineno,
                        f'Module "{my_mod}" cannot include "{inc}" (module "{target_mod}")',
                    )
                )

    # Check CMake target_link_libraries respects MODULE_DEPS
    cmake_path = ROOT / "CMakeLists.txt"
    cmake_txt = cmake_path.read_text(encoding="utf-8")
    for lineno, line in enumerate(cmake_txt.splitlines(), 1):
        m = re.match(
            r"^\s*target_link_libraries\(\s*(motech_[a-z_]+)\s+(?:PUBLIC|PRIVATE|INTERFACE)\s+([^)]+)\)",
            line,
        )
        if not m:
            continue
        src_tgt = m.group(1)
        src_mod = src_tgt.removeprefix("motech_")
        if src_mod not in MODULE_DEPS:
            continue
        allowed_deps = MODULE_DEPS[src_mod]
        for dep in m.group(2).split():
            if not dep.startswith("motech_"):
                continue
            dep_mod = dep.removeprefix("motech_")
            if dep_mod not in MODULE_DEPS:
                continue
            if dep_mod != src_mod and dep_mod not in allowed_deps:
                findings.append(
                    Finding(
                        "graph.cmake-forbidden-link",
                        "CMakeLists.txt",
                        lineno,
                        f"Target {src_tgt} cannot link {dep} (not in MODULE_DEPS[{src_mod}])",
                    )
                )


def check_c23_safety_and_hygiene(findings: list[Finding]) -> None:
    headers = sorted((ROOT / "include" / "motech").glob("*.h"))
    sources = sorted((ROOT / "src").glob("*/*.[ch]"))
    plugins = sorted((ROOT / "plugins").glob("*/*.cpp"))
    tests = sorted((ROOT / "tests").glob("*.[ch]"))

    # Header guard and line bounds on public headers
    for hp in headers:
        f_rel = rel_str(hp)
        text = hp.read_text(encoding="utf-8")
        lines = text.splitlines()
        guard = f"MOTECH_{hp.stem.upper()}_H"
        if len(lines) < 2 or lines[0].strip() != f"#ifndef {guard}" or lines[1].strip() != f"#define {guard}":
            findings.append(
                Finding(
                    "c23.header-guard",
                    f_rel,
                    1,
                    f"Public header must start with #ifndef {guard} / #define {guard}",
                )
            )
        if len(lines) > MAX_HEADER_LINES:
            findings.append(
                Finding(
                    "size.header-bound",
                    f_rel,
                    len(lines),
                    f"Public header has {len(lines)} lines (limit {MAX_HEADER_LINES})",
                )
            )

    # Source file bounds, symbol prefix, stdio leak
    for sp in sources:
        f_rel = rel_str(sp)
        text = sp.read_text(encoding="utf-8")
        lines = text.splitlines()
        if len(lines) > MAX_SOURCE_LINES:
            findings.append(
                Finding(
                    "size.source-bound",
                    f_rel,
                    len(lines),
                    f"Source file has {len(lines)} lines (limit {MAX_SOURCE_LINES})",
                )
            )
        code = strip_c_comments(text)
        for lineno, line in enumerate(code.splitlines(), 1):
            if STDIO_LEAK_RE.search(line):
                findings.append(
                    Finding(
                        "c23.no-stdio-leak",
                        f_rel,
                        lineno,
                        "Engine library code must route diagnostics through MoTechLogFn, not stdio",
                    )
                )
            if FPRINTF_RE.search(line) and f_rel != "src/core/engine.c":
                findings.append(
                    Finding(
                        "c23.no-stdio-leak",
                        f_rel,
                        lineno,
                        "Only src/core/engine.c default fallback sink may call fprintf",
                    )
                )
            # Check top-level non-static function definitions in .c files
            if sp.suffix == ".c" and not line.startswith((" ", "\t", "#", "}", "{")):
                m = re.match(
                    r"^(?:const\s+)?(?:struct\s+|enum\s+)?[A-Za-z_][A-Za-z0-9_]*[\s*]+([A-Za-z_][A-Za-z0-9_]*)\s*\(",
                    line,
                )
                if m:
                    prefix_tok = line.split()[0]
                    fn_name = m.group(1)
                    if prefix_tok not in ("static", "typedef", "return", "if", "while", "for", "switch"):
                        if not fn_name.startswith("motech_"):
                            findings.append(
                                Finding(
                                    "api.symbol-prefix",
                                    f_rel,
                                    lineno,
                                    f'Exported function "{fn_name}" must start with "motech_" or be static',
                                )
                            )

    # Banned calls, compiler extensions, placeholders across include/src/plugins
    for path in headers + sources + plugins:
        f_rel = rel_str(path)
        text = path.read_text(encoding="utf-8")
        code = strip_c_comments(text)
        for lineno, line in enumerate(code.splitlines(), 1):
            m = BANNED_CALL_RE.search(line)
            if m:
                findings.append(
                    Finding(
                        "c23.banned-api",
                        f_rel,
                        lineno,
                        f'Unsafe legacy C function "{m.group(1)}()" is banned',
                    )
                )
            if path not in plugins:
                m2 = COMPILER_EXT_RE.search(line)
                if m2:
                    findings.append(
                        Finding(
                            "c23.no-compiler-ext",
                            f_rel,
                            lineno,
                            f'Compiler extension "{m2.group(1)}" is banned in strict ISO C23',
                        )
                    )
        for lineno, line in enumerate(text.splitlines(), 1):
            if f_rel not in OS_ADAPTER_ALLOWLIST:
                m_os = OS_HEADER_RE.match(line)
                if m_os:
                    findings.append(
                        Finding(
                            "os.agnostic-core",
                            f_rel,
                            lineno,
                            f"OS-specific header <{m_os.group(1)}> is forbidden; inject a host seam",
                        )
                    )
                m_if = OS_IFDEF_RE.match(line)
                if m_if:
                    findings.append(
                        Finding(
                            "os.no-platform-ifdef",
                            f_rel,
                            lineno,
                            f"Platform conditional ({m_if.group(2)}) is forbidden in OS-agnostic core",
                        )
                    )
            m3 = PLACEHOLDER_RE.search(line)
            if m3:
                findings.append(
                    Finding(
                        "c23.no-todo-placeholder",
                        f_rel,
                        lineno,
                        f'Unfinished placeholder "{m3.group(1)}" is forbidden',
                    )
                )

    # Warning suppression ban across include/src/tests
    for path in headers + sources + tests:
        f_rel = rel_str(path)
        text = path.read_text(encoding="utf-8")
        for lineno, line in enumerate(text.splitlines(), 1):
            m = SUPPRESSION_RE.search(line)
            if m:
                findings.append(
                    Finding(
                        "c23.no-warning-suppression",
                        f_rel,
                        lineno,
                        f'Warning suppression "{m.group(1)}" is forbidden; fix the underlying code',
                    )
                )


def check_docblock_coverage(findings: list[Finding]) -> None:
    """Every public function and typedef struct/enum in include/motech/*.h needs @behavior."""
    for hp in sorted((ROOT / "include" / "motech").glob("*.h")):
        f_rel = rel_str(hp)
        text = hp.read_text(encoding="utf-8")
        module_desc, syms = parse_docblocks(hp)
        if not module_desc:
            findings.append(
                Finding(
                    "docs.missing-module-tag",
                    f_rel,
                    1,
                    "Public header is missing a /** @module ... */ docblock",
                )
            )
        documented = {s.name: s for s in syms}
        for sym in syms:
            if not sym.behavior:
                findings.append(
                    Finding(
                        "docs.missing-behavior-tag",
                        f_rel,
                        sym.line,
                        f'Symbol "{sym.name}" docblock is missing @behavior',
                    )
                )
        # Ensure every exported motech_* prototype has a docblock
        code = strip_c_comments(text)
        for lineno, line in enumerate(code.splitlines(), 1):
            if line.startswith((" ", "\t", "#", "typedef")):
                continue
            m = re.search(r"\b(motech_[a-z0-9_]+)\s*\(", line)
            if m and m.group(1) not in documented:
                findings.append(
                    Finding(
                        "docs.undocumented-symbol",
                        f_rel,
                        lineno,
                        f'Public function "{m.group(1)}" lacks a docblock with @behavior',
                    )
                )


def check_docs_and_parity(modules: list[ModuleSpec], findings: list[Finding]) -> None:
    docs_dir = ROOT / "docs"
    for legacy in ("Modules", "Source"):
        if (docs_dir / legacy).exists():
            findings.append(
                Finding(
                    "docs.legacy-modules-dir",
                    f"docs/{legacy}",
                    0,
                    f"Legacy docs/{legacy}/ must be removed in favor of exact docs/src/ and docs/include/ mirrors",
                )
            )
    if (docs_dir / "OriginalBugs.md").exists():
        findings.append(
            Finding(
                "docs.no-original-bugs",
                "docs/OriginalBugs.md",
                0,
                "Game-agnostic MoTech must not carry OriginalBugs.md",
            )
        )

    md_files = sorted(docs_dir.rglob("*.md"))
    seen_stems: dict[str, str] = {}
    all_stems: set[str] = set()
    all_rel_docs: set[str] = {md.relative_to(docs_dir).as_posix() for md in md_files}

    for md in md_files:
        f_rel = rel_str(md)
        stem = md.stem
        rel_parts = md.relative_to(docs_dir).parts
        is_mirrored = len(rel_parts) >= 2 and rel_parts[0] in ("src", "include")
        if not is_mirrored:
            if md.name != "_Sidebar.md" and not PASCAL_STEM_RE.match(stem):
                findings.append(
                    Finding(
                        "docs.filename-pascal",
                        f_rel,
                        0,
                        f'Doc filename "{md.name}" must be PascalCase',
                    )
                )
            if stem in seen_stems:
                findings.append(
                    Finding(
                        "docs.unique-basename",
                        f_rel,
                        0,
                        f'Duplicate doc basename "{stem}" (also at {seen_stems[stem]})',
                    )
                )
            seen_stems[stem] = f_rel
            all_stems.add(stem)

        raw = md.read_bytes()
        text = raw.decode("utf-8")
        lines = text.splitlines()
        if len(lines) > MAX_DOC_LINES:
            findings.append(
                Finding(
                    "docs.line-bound",
                    f_rel,
                    len(lines),
                    f"Doc page has {len(lines)} lines (limit {MAX_DOC_LINES})",
                )
            )
        if len(raw) > MAX_DOC_BYTES:
            findings.append(
                Finding(
                    "docs.byte-bound",
                    f_rel,
                    0,
                    f"Doc page is {len(raw)} bytes (limit {MAX_DOC_BYTES})",
                )
            )
        for lineno, line in enumerate(lines, 1):
            if "\u00b7" in line:
                findings.append(
                    Finding(
                        "docs.no-middle-dot",
                        f_rel,
                        lineno,
                        "Middle dot character is forbidden in docs",
                    )
                )
            if md.name != "Meta.md":
                for pat in META_LEAK_PATTERNS:
                    if pat.search(line):
                        findings.append(
                            Finding(
                                "docs.meta-authority",
                                f_rel,
                                lineno,
                                "Documentation maintenance rules belong only in docs/Meta.md",
                            )
                        )

    # Check local wiki links across docs/
    link_re = re.compile(r"\[[^\]]+\]\(([^)]+)\)")
    for md in md_files:
        f_rel = rel_str(md)
        md_rel = md.relative_to(docs_dir)
        text = md.read_text(encoding="utf-8")
        for lineno, line in enumerate(text.splitlines(), 1):
            for target in link_re.findall(line):
                if target.startswith(("http://", "https://", "#", "mailto:")):
                    continue
                clean = target.split("#", 1)[0]
                if clean.endswith((".svg", ".png")):
                    asset = (md.parent / clean).resolve()
                    if not asset.exists():
                        findings.append(
                            Finding(
                                "docs.dead-link",
                                f_rel,
                                lineno,
                                f'Missing asset link "{target}"',
                            )
                        )
                    continue
                resolved = os.path.normpath(os.path.join(md_rel.parent.as_posix(), clean)).replace(os.sep, "/")
                if resolved in all_rel_docs or f"{resolved}.md" in all_rel_docs:
                    continue
                stem = Path(clean).stem
                if stem not in all_stems:
                    findings.append(
                        Finding(
                            "docs.dead-link",
                            f_rel,
                            lineno,
                            f'Wiki link "{target}" does not match any page in docs/',
                        )
                    )

    # Parity check against generated docs/src/, docs/include/, and PointerHazards.md
    expected = render_generated_docs(modules)
    mirrored_docs: set[str] = set()
    for base in ("src", "include"):
        if (docs_dir / base).exists():
            mirrored_docs.update(rel_str(p) for p in (docs_dir / base).rglob("*.md"))
    expected_mirrored_docs = {
        k for k in expected if k.startswith(("docs/src/", "docs/include/"))
    }

    for extra in sorted(mirrored_docs - expected_mirrored_docs):
        findings.append(
            Finding(
                "docs.stale-generated",
                extra,
                0,
                "Leftover generated page not matched by any source unit",
            )
        )
    for rel_path, content in sorted(expected.items()):
        actual_path = ROOT / rel_path
        if not actual_path.exists():
            findings.append(
                Finding(
                    "docs.missing-generated",
                    rel_path,
                    0,
                    "Missing generated doc page; run python3 tools/guard.py --generate-docs",
                )
            )
        elif actual_path.read_text(encoding="utf-8") != content:
            findings.append(
                Finding(
                    "docs.stale-generated",
                    rel_path,
                    0,
                    "Generated doc page is out of date; run python3 tools/guard.py --generate-docs",
                )
            )

    # Verify Home.md and _Sidebar.md marker blocks match
    home_path = docs_dir / "Home.md"
    sidebar_path = docs_dir / "_Sidebar.md"
    if home_path.exists():
        home_txt = home_path.read_text(encoding="utf-8")
        try:
            want_home = replace_marker_block(
                home_txt,
                "<!-- motech:modules:begin -->",
                "<!-- motech:modules:end -->",
                render_home_modules_block(modules),
            )
            if want_home != home_txt:
                findings.append(
                    Finding(
                        "docs.stale-home-index",
                        "docs/Home.md",
                        0,
                        "Home.md generated module index is stale; run --generate-docs",
                    )
                )
        except ValueError as exc:
            findings.append(Finding("docs.missing-markers", "docs/Home.md", 0, str(exc)))

    if sidebar_path.exists():
        sb_txt = sidebar_path.read_text(encoding="utf-8")
        try:
            want_sb = replace_marker_block(
                sb_txt,
                "<!-- motech:modules:begin -->",
                "<!-- motech:modules:end -->",
                render_sidebar_modules_block(modules),
            )
            if want_sb != sb_txt:
                findings.append(
                    Finding(
                        "docs.stale-sidebar-index",
                        "docs/_Sidebar.md",
                        0,
                        "_Sidebar.md generated module index is stale; run --generate-docs",
                    )
                )
        except ValueError as exc:
            findings.append(Finding("docs.missing-markers", "docs/_Sidebar.md", 0, str(exc)))


def check_public_hygiene(findings: list[Finding]) -> None:
    """Zero internal ruling citations, private hosts, or game-specific strings."""
    scan_paths: list[Path] = []
    for base in ("include", "src", "plugins", "tests", "docs", ".github"):
        p = ROOT / base
        if p.exists():
            scan_paths.extend(f for f in sorted(p.rglob("*")) if f.is_file())
    for top in ("README.md", "CMakeLists.txt", ".clang-tidy", ".clang-format"):
        p = ROOT / top
        if p.exists():
            scan_paths.append(p)

    for path in scan_paths:
        if path.suffix in (".png", ".ico", ".bin"):
            continue
        f_rel = rel_str(path)
        text = path.read_text(encoding="utf-8", errors="ignore")
        for lineno, line in enumerate(text.splitlines(), 1):
            m = INTERNAL_LEAK_RE.search(line)
            if m:
                findings.append(
                    Finding(
                        "hygiene.clean-public",
                        f_rel,
                        lineno,
                        f'Forbidden internal token "{m.group(0)}"',
                    )
                )
            if f_rel != "README.md":
                m2 = GAME_NAME_RE.search(line)
                if m2:
                    findings.append(
                        Finding(
                            "hygiene.game-agnostic",
                            f_rel,
                            lineno,
                            f'Game-specific name "{m2.group(0)}" is forbidden outside README.md Users',
                        )
                    )


# ============================================================================
# Generic timing and resolution lint (runs on MoTech and on any GameMod repo)
# ============================================================================

# A file that owns a rate or a resolution on purpose declares it with this marker in a comment.
BOUNDARY_MARKER = "motech:cartridge-boundary"
LINT_EXTENSIONS = {".c", ".h", ".cc", ".cpp", ".cxx", ".hpp", ".hh", ".inl"}
LINT_SKIP_DIRS = {"third_party", "vendor", "extern", "external", "node_modules", "transcripts"}
LINT_FIXTURE_DIRS = {"tests", "test", "fixtures", "fixture"}
_NUM = r"(?<![\w.])"
_CLOSE = r"[fFlL]?(?![\w.])"
_CMP = r"(?:<=|>=|<|>)"
_CLAMP = r"(?:max|min|clamp\w*|fmaxf?|fminf?)"
TIMING_RULES: tuple[tuple[str, re.Pattern[str], str], ...] = (
    (
        "magic.hz",
        re.compile(_NUM + r"(?:30|60)\.0*" + _CLOSE),
        "bare tick rate; read the rate from the engine (motech_engine_fixed_hz)",
    ),
    (
        "magic.hz",
        re.compile(r"\b1000\.0*\s*/\s*60(?:\.0*)?" + _CLOSE),
        "bare 1000/60 frame time; read the step from the engine (motech_engine_fixed_dt)",
    ),
    (
        "magic.hz",
        re.compile(_NUM + r"(?:16\.66|33\.33)\d*" + _CLOSE),
        "bare frame time in milliseconds; read the step from the engine",
    ),
    (
        "magic.hz",
        re.compile(
            r"(?i)\b" + _CLAMP + r"\s*\([^;]*retrace|retrace\w*[^;]*\b" + _CLAMP + r"\s*\("
            r"|\bretrace\w*\s*" + _CMP + r"\s*\d|\d\s*" + _CMP + r"\s*\w*retrace"
            r"|\bvi_?floor\w*"
        ),
        "bare VI retrace floor clamp; pace by engine alpha, never by a retrace count",
    ),
    (
        "magic.resolution",
        re.compile(_NUM + r"(?:284|222|320|240|480|360|640|1920|1080)(?![\w.])"),
        "bare pixel resolution; derive sizes from the surface (motech/viewport.h)",
    ),
    (
        "magic.aspect",
        re.compile(_NUM + r"(?:1\.333|1\.777|2\.666)\d*" + _CLOSE),
        "bare aspect ratio; derive it with motech_viewport_aspect",
    ),
)
_STRING_RE = re.compile(r'"(?:\\.|[^"\\\n])*"')
_CHAR_RE = re.compile(r"(?<![0-9A-Za-z_])'(?:\\.|[^'\\\n])+'")


def blank_literals(code: str) -> str:
    """Empty the contents of string and char literals, keeping the length and the lines."""
    code = _STRING_RE.sub(lambda m: '"' + " " * (len(m.group(0)) - 2) + '"', code)
    return _CHAR_RE.sub(lambda m: "'" + " " * (len(m.group(0)) - 2) + "'", code)


def is_lint_fixture(rel: Path) -> bool:
    name = rel.name
    return (
        any(part in LINT_FIXTURE_DIRS for part in rel.parts[:-1])
        or name.startswith("test_")
        or Path(name).stem.endswith(("_test", "_tests"))
    )


def lint_source_files(root: Path) -> list[Path]:
    found: list[Path] = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(
            d
            for d in dirnames
            if not d.startswith(".")
            and not d.startswith(("build", "cmake-build"))
            and d not in LINT_SKIP_DIRS
        )
        for name in sorted(filenames):
            if Path(name).suffix in LINT_EXTENSIONS:
                found.append(Path(dirpath) / name)
    return found


def check_timing_and_resolution(root: Path, findings: list[Finding]) -> int:
    """Reject bare Hz, tick, retrace, pixel and aspect numbers outside declared boundary files
    and test fixtures. Returns the number of files scanned."""
    scanned = 0
    for path in lint_source_files(root):
        rel = path.relative_to(root)
        if is_lint_fixture(rel):
            continue
        text = path.read_text(encoding="utf-8", errors="ignore")
        if BOUNDARY_MARKER in text:
            continue
        scanned += 1
        code = blank_literals(strip_c_comments(text))
        for lineno, line in enumerate(code.splitlines(), 1):
            for rule, pattern, advice in TIMING_RULES:
                m = pattern.search(line)
                if m:
                    findings.append(
                        Finding(rule, rel.as_posix(), lineno, f'"{m.group(0).strip()}": {advice}')
                    )
                    break
    return scanned


def generate_docs(modules: list[ModuleSpec]) -> None:
    docs_dir = ROOT / "docs"
    expected = render_generated_docs(modules)

    for base in ("src", "include", "Source"):
        sub = docs_dir / base
        if sub.exists():
            for existing in sorted(sub.rglob("*.md")):
                if rel_str(existing) not in expected:
                    existing.unlink()
            for folder in sorted(sub.rglob("*"), reverse=True):
                if folder.is_dir() and not any(folder.iterdir()):
                    folder.rmdir()
            if sub.is_dir() and not any(sub.iterdir()):
                sub.rmdir()

    for rel_path, content in sorted(expected.items()):
        target = ROOT / rel_path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content, encoding="utf-8")

    home_path = docs_dir / "Home.md"
    if home_path.exists():
        home_txt = home_path.read_text(encoding="utf-8")
        home_path.write_text(
            replace_marker_block(
                home_txt,
                "<!-- motech:modules:begin -->",
                "<!-- motech:modules:end -->",
                render_home_modules_block(modules),
            ),
            encoding="utf-8",
        )

    sidebar_path = docs_dir / "_Sidebar.md"
    if sidebar_path.exists():
        sb_txt = sidebar_path.read_text(encoding="utf-8")
        sidebar_path.write_text(
            replace_marker_block(
                sb_txt,
                "<!-- motech:modules:begin -->",
                "<!-- motech:modules:end -->",
                render_sidebar_modules_block(modules),
            ),
            encoding="utf-8",
        )


def main() -> int:
    parser = argparse.ArgumentParser(description="MoTech architectural and safety guardrail")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", action="store_true", help="Run all hard guardrails")
    group.add_argument("--generate-docs", action="store_true", help="Regenerate 1:1 docs/Source/")
    group.add_argument(
        "--game-root",
        metavar="PATH",
        help="Run only the generic timing and resolution lint on a GameMod repository",
    )
    args = parser.parse_args()

    findings: list[Finding] = []
    if args.game_root is not None:
        game_root = Path(args.game_root).resolve()
        if not game_root.is_dir():
            print(f"guard: --game-root {args.game_root} is not a directory", file=sys.stderr)
            return 2
        scanned = check_timing_and_resolution(game_root, findings)
        if findings:
            for f in findings:
                print(f.format(), file=sys.stderr)
            print(f"guard: {len(findings)} finding(s) failed", file=sys.stderr)
            return 1
        print(f"guard: 0 findings ({scanned} files linted for bare timing and resolution numbers)")
        return 0

    modules = discover_modules()
    if args.generate_docs:
        generate_docs(modules)
        print(f"guard: generated {len(modules)} source pages + PointerHazards.md")
        return 0

    check_module_graph(findings)
    check_c23_safety_and_hygiene(findings)
    check_docblock_coverage(findings)
    check_docs_and_parity(modules, findings)
    check_public_hygiene(findings)
    check_timing_and_resolution(ROOT, findings)

    if findings:
        for f in findings:
            print(f.format(), file=sys.stderr)
        print(f"guard: {len(findings)} finding(s) failed", file=sys.stderr)
        return 1

    print(
        f"guard: 0 findings ({len(modules)} source modules, "
        f"{len(HEADER_MODULE)} public headers, module DAG verified)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
