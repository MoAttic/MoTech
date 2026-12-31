[Up](Home)

# Changelog Standard

Every game on MoTech writes two files for each release. The changelog is for players and can be pasted into a public post as it is. The audit is for developers and holds the technical record.

## Files

| File | Reader | Template |
| --- | --- | --- |
| `docs/changelogs/1.0.md` | Players | [ChangelogTemplate](templates/ChangelogTemplate.md) |
| `docs/changelogs/1.0-audit.md` | Developers | [ChangelogAuditTemplate](templates/ChangelogAuditTemplate.md) |

- The file name starts with the release number.
- `docs/changelogs/README.md` lists the releases, newest first, and links to this standard.
- To start a release, copy both templates and replace every text in braces. Then point the link of each file at the other file of the release, such as `1.0-audit.md` and `1.0.md`.

## The Changelog

The headings MUST keep this order and this spelling.

| Heading | Present | Content |
| --- | --- | --- |
| Highlights | always | Three to seven changes that a player notices first |
| Features | always | What the player can do now |
| Performance | with an entry | What runs faster or smoother |
| Balance | with an entry | Equipment, characters and modes that play differently |
| Bug Fixes | always | What went wrong before and how the game behaves now |
| Breaking Changes | with an entry | What no longer works and what to do instead |

- Lead with features. A new thing goes under Features and a repaired thing goes under Bug Fixes.
- Start each feature with its name in bold, then one or two sentences.
- Write for a player who has never seen the source. Use no function name, file name, test name or engine term.
- Leave out a change that no player notices. It belongs in the audit.
- A highlight MAY repeat a later entry in shorter words. Every other change stands once.
- The last line links to the audit, below a horizontal rule. The text above the rule is the public post, and it holds no relative link.

An entry for players and an entry for developers read like this:

- Changelog: `The game no longer crashes when a match ends while the menu is open.`
- Audit: `The end of a match freed the menu list while the menu still read it.`

## The Audit

Every heading of the audit template stays. A section or subsection with no entry holds the one line `None in this release.`

### Decomp Backport Ledger

Ask these questions in order. The first yes names the subsection.

1. Did the native port introduce the fault? The original code is correct. The entry goes under Port-Only Fixes.
2. Did the console hide the fault? The original code is wrong, and the memory layout, the cache or the timing of the console kept it from showing. The entry goes under Console Hardware Masking Tricks.
3. Does the original code misbehave on the console too? The entry goes under True Game Bugs.

Each finding stands in one subsection. It states the function or table in bold, the fault, the effect, the fix and the evidence. Evidence is a test, a sanitizer report or a capture of the original game. A finding with no evidence stays out until it has some.

A true game bug that players rely on MAY stay in the game. The entry then says that the behavior is kept, and why.

### Holistic Clean-Code Audit

State a count before and after for each entry, such as the number of functions over the complexity limit. The rules are in [CleanCodeRules](CleanCodeRules).

### Verification

Name the command or the test, then the result and the number that it printed. State the machine and the resolution for a frame rate. List a check that failed or did not run with that result. Every number in the changelog comes from a check in this list.

## Writing Rules

These rules hold for both files.

- Write short plain sentences. State facts and leave out praise.
- Use no em dash, no en dash, no semicolon and no slash that joins words. Code spans and link targets are exempt.
- Write the release number alone, such as `1.0`. Never write a tag name of the repository.
- Write no card id, no commit id and no name of a private machine.
