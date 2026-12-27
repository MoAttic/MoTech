[Up](Home.md)

# Meta

Sole authority for `docs/` rules.

## Rules

- Only `Meta.md` MAY state documentation rules. Topic pages hold technical specs only.
- All docs live in `docs/`. Non-mirrored filenames MUST be unique PascalCase (`_Sidebar.md` sole exception).
- Mirrored code pages under `docs/src/` and `docs/include/` MUST match the exact folder structure, casing, and nesting of their source or header file.
- `DocumentationMeta.md` and `OriginalBugs.md` MUST NOT exist.
- Every page MUST stay at or under 150 lines and 8 KiB, with zero middle dots (`U+00B7`) and zero dead local links.
- `motech_guard --generate-docs tools/motech_guard.cfg` owns `docs/src/`, `docs/include/`, `docs/Index/`, `docs/PointerHazards.md`, and the `<!-- motech:modules:begin -->` blocks in `Home.md` and `_Sidebar.md`.
- `motech_guard tools/motech_guard.cfg` MUST exit 0 on every commit. CTest runs it as `motech_guard`.
