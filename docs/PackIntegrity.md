[Up](Home)

# Pack Integrity

What a game does with its packs and the ROM of a player at start. Call reference: [pack_audit](src/pack/pack_audit.md), [extract_packs](src/ui/extract_packs.md), [extract_screen](src/ui/extract_screen.md). Related: [GameModConformance](GameModConformance), the boot gate of [catalog](src/pack/catalog.md).

## ROM Retention

- The ROM of a player is only read. A game and an installer MUST NOT delete, move or change one, before or after an extraction.
- An update that needs a new pack reads the ROM again, so the player never looks for it twice.

## Declaration

- A game declares its packs in a `MoTechPackSet`. A pack it cannot start without is `MOTECH_PACK_ESSENTIAL`. A mod pack or a third party pack is `MOTECH_PACK_OPTIONAL`.
- A set with no essential pack is refused.

## Audit

- A game MUST run `motech_pack_audit` at start, before it mounts a pack. It looks at every expected file of every installed pack.
- A game with a [ContentInstaller](ContentInstaller) calls `motech_install_recover` before the audit, so an install that a crash stopped is whole first.
- `check` MUST look at the files of the pack alone and never at the merged view. A mod that replaces a texture then neither fails the audit nor hides a lost file. `motech_pack_check_vfs` and `motech_pack_check_archive` fit it.
- `covered` MAY tell that a mod which is on brings a lost file. The file then counts as there.
- A pack with a lost or broken file is extracted again when its ROM is found, and then looked at once more.
- With no ROM the files decide alone. A start with every installed pack whole has no prompt.
- An optional pack that is not installed is no failure, and the audit does not install it.
- An essential pack that is not installed has failed only when `was_installed` says the player had it. A game records that in its config after an install. Else it is a first start.
- A pack grows by addition. Another edition of its ROM, a mod or a player may add files, and a file that nobody expects is never a fault. A view expects the files of every edition that was added, and `reextract` MUST keep them all.
- `motech_pack_audit_one` looks at one pack after files were added to it, also while a match runs.
- A pack that the loader refuses later is recorded with `motech_pack_result_fail`.

## Verdict

| `motech_pack_verdict` | When | What the game does |
| --- | --- | --- |
| `MOTECH_PACK_BOOT` | every installed pack is whole | starts |
| `MOTECH_PACK_CONTINUE` | only optional packs failed | `Press any button to continue`, then starts without them |
| `MOTECH_PACK_FIRST_START` | the player never had an essential pack and no ROM is there | asks for the ROM |
| `MOTECH_PACK_EXIT` | an essential pack failed or is gone | `Press any button to exit`, then ends |

For `CONTINUE` and `EXIT` the game hands each failed pack to `motech_extract_screen_add_failure` and ends the screen with `motech_extract_screen_stop`. The screen names the missing or corrupt files and the ROM that was not found. The game MUST obey what `motech_extract_screen_press` returns.
