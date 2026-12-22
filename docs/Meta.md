[Up](Home)

# Meta

This page is the sole authority for writing and maintaining pages in `docs/`. Key words MUST, MUST NOT, SHOULD, and MAY follow RFC 2119.

## Authority

- Only `Meta.md` MAY state rules about writing, naming, moving, or checking documentation.
- Every other page MUST state technical facts and behavioral contracts only.
- `DocumentationMeta.md` and `OriginalBugs.md` MUST NOT exist.

## Location and Filenames

- All documentation MUST live in `docs/`. Diagrams and branding live in `docs/Artifacts/`.
- Every Markdown filename MUST be PascalCase without hyphens, spaces, or underscores. `_Sidebar.md` is the sole exception.
- Every basename MUST be unique across `docs/` so flat wiki links never collide.
- `Home.md` and `_Sidebar.md` MUST list every top-level topic page.

## Style and Bounds

- Sentences MUST be short, plain, and technical without marketing filler.
- Pages MUST NOT contain middle dot characters.
- Pages MUST NOT name private hosts, private tools, private paths, or game-specific titles.
- Every Markdown page MUST stay at or under 150 lines and 8 KiB.
- Code identifiers MUST be wrapped in backticks.

## Code-Sourced 1:1 Pages

- `python3 tools/guard.py --generate-docs` writes one page per header/source unit under `docs/Source/<Module>/`.
- Each generated page carries a `Prev | Up | Next` breadcrumb header and a `Related` footer listing its `Tier`, `Uses`, and `Used By` links.
- Public headers in `include/motech/` MUST carry a `/** @module ... */` block and a `@behavior` tag on every public function and type.
- Optional `@invariant` and `@hazard` tags document invariants and pointer hazards (`docs/PointerHazards.md`).
- Generated files and `<!-- motech:modules:begin -->` blocks MUST NOT be edited by hand.
- `python3 tools/guard.py --check` fails CI when any generated page or index is missing, stale, or leftover.
