[Up](Home)

# Changelog Standard

Every game on MoTech writes one changelog page for each release. All pages have the same sections in the same order, so a reader finds the same fact in the same place in every game.

## Files

- The template is [CHANGELOG.template](templates/CHANGELOG.template.md).
- A game keeps its pages in `docs/changelogs/`. The file name is the release number, such as `1.0.md`.
- `docs/changelogs/README.md` lists the pages, newest first, and links to this standard.
- To start a page, copy the template and replace every text in braces. A finished page holds no brace text of the template.

## Sections

The headings MUST keep this order and this spelling. A section or subsection with no entry holds the one line `None in this release.`

| Heading | Subsections | Content |
| --- | --- | --- |
| Highlights | none | Three to seven changes that a player sees first |
| Engine and Rendering | Engine, Rendering | Clock, input, audio, physics, netplay, build and picture |
| Gameplay and Modding | Gameplay, Modding | Rules, weapons, modes, menus, pack formats and mod tools |
| Bug Fixes | none | Every fix that is not a decomp backport finding |
| Decomp Backport Findings | True Game Bugs, N64 Hardware Masking Tricks, Port-Only Fixes | Faults found by reading the original code beside the native build |
| Clean-Code Audit | none | Code removed, split or renamed, with counts |
| Breaking Changes | none | What no longer works and what to do instead |
| Verification | none | Commands and tests with their results |

A highlight MAY repeat an entry of a later section in shorter words. Every other change stands in one section only.

## Decomp Backport Findings

Ask these questions in order. The first yes names the subsection.

1. Did the native port introduce the fault? The original code is correct. The entry goes under Port-Only Fixes.
2. Did the console hide the fault? The original code is wrong, and the memory layout, the cache, the timing or the forgiving reads of the console kept it from showing. The entry goes under N64 Hardware Masking Tricks.
3. Does the original code misbehave on the console too? The entry goes under True Game Bugs.

A finding that no measurement places in a subsection stays out of the page until one does.

Each finding states five facts:

- The function or table, in bold.
- The fault.
- The effect. A masking trick also states how the console hid it.
- The fix.
- The evidence, such as a test, a sanitizer report or a capture of the original game.

A true game bug that players rely on MAY stay in the game. The entry then says that the behavior is kept, and why.

## Clean-Code Audit

State a count before and after for each entry, such as the lines of a baseline or the number of functions over the complexity limit. The rules are in [CleanCodeRules](CleanCodeRules).

## Verification

- Name the command or the test, then the result and the number that it printed.
- State the machine and the resolution for a frame rate.
- A check that failed or did not run is listed with that result.

## Writing Rules

- Write short plain sentences. Lead with what the player sees.
- Use no em dash, no en dash, no semicolon and no slash that joins words. Code spans and link targets are exempt.
- Write the release number alone, such as `1.0`. Never write a tag name of the repository.
- Write no card id, no commit id and no name of a private machine.
- Write in the present tense. State facts and numbers, and leave out praise.

## Review

A page is ready when each of these holds:

1. Every heading of the template is present, in order.
2. No text in braces is left from the template.
3. Every decomp finding stands in one subsection and states its evidence.
4. Every breaking change says what to do instead.
5. Every number in the page comes from a check that Verification lists.
