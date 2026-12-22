[Up](Home)

# Meta

Sole authority for `docs/` rules. RFC 2119 key words apply.

## Rules

- Only `Meta.md` MAY state documentation rules. Topic pages hold technical specs only.
- All docs live in `docs/`. Filenames MUST be unique PascalCase (`_Sidebar.md` sole exception).
- `DocumentationMeta.md` and `OriginalBugs.md` MUST NOT exist.
- Every page MUST stay at or under 150 lines and 8 KiB, with zero middle dots (`U+00B7`) and zero dead local links.
- `python3 tools/guard.py --generate-docs` owns `docs/Source/`, `docs/PointerHazards.md`, and the `<!-- motech:modules:begin -->` blocks in `Home.md` and `_Sidebar.md`.
- `python3 tools/guard.py --check` MUST exit 0 on every commit.
