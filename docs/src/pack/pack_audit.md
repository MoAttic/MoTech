<!-- motech:generated, do not edit by hand -->
[Prev](pack_archive.md) | [Up](../../Home.md) | [Next](pack_cues.md)

# pack_audit

The audit of the installed packs at the start of a game. It checks that every file each installed pack should hold is there, asks the host to extract a pack again when one is not and the ROM is found, and tells whether the game boots, continues without a pack or exits. The ROM of a player is only read: a host MUST NOT delete, move or change one, before or after an extraction. No call here deletes a file. A caller MUST check the status of a call before it reads an output. A pack grows by addition: another edition of a ROM, a mod or a player may bring files to it. The audit asks only for the files a view expects, so a file nobody expects is never a fault.

- Module: `pack`
- Header: `include/motech/pack_audit.h`
- Source: `src/pack/pack_audit.c`

## Types

- `MoTechPackNeed`: Tells a pack the game cannot start without from a mod pack or a third party pack.
- `MoTechPackEntry`: Names the pack, what a screen calls it and whether the game needs it.
- `MoTechPackView`: Lists the files the pack should hold and looks at one of them. check returns MOTECH_OK for a sound file, MOTECH_ERR_NOT_FOUND for a missing one and any other status for a broken one.
- `MoTechPackState`: Tells a pack nobody looked at, an optional one that is not installed, an essential one that the player never had, a whole one and a failed one.
- `MoTechPackResult`: Holds the state, the first status that failed, whether the whole pack is missing or cannot be opened, how many files are missing and corrupt, the paths of the first ones, how many lost files a mod covers, whether a ROM was found for a pack that needed one, and whether the pack was extracted again with what status.
- `MoTechPackStore`: open gives the view of an installed pack, MOTECH_ERR_NOT_FOUND for one that is not installed and any other status for one that cannot be opened. close ends a view that open gave. was_installed tells whether the player ever had the pack, which a host keeps in its config, so a first start is no lost pack. rom_found tells whether a ROM of the pack is there. reextract makes the pack from the ROMs that are, and lost tells what is wrong with it, for a screen.
- `MoTechPackSet`: Holds the packs of the game in the order of the results, and the store.
- `MoTechPackVerdict`: Exits after an essential pack failed, asks for the ROM of an essential pack the player never had, tells the player and continues after an optional one failed, and else boots with no question.

## Functions

- `motech_pack_set_validate`: Returns MOTECH_OK for a sound set and MOTECH_ERR_CONTRACT for no pack, no essential one, a bad or repeated id, an empty title, an unknown need or a store that lacks a call.
- `motech_pack_audit`: Looks at each expected file of each installed pack. A pack that lost or broke a file, also one a mod covers, and an essential pack that is not installed are extracted again when the ROM is found and then looked at once more. With no ROM the files decide alone, so a whole pack is ready. Every pack is audited, also after one failed. An essential pack that is not installed and has no ROM has failed when the player had it before and is else MOTECH_PACK_NEW.
- `motech_pack_audit_one`: Does for the pack at the index what motech_pack_audit does for every one. A game calls it after it added files to a pack, also while a match runs.
- `motech_pack_result_fail`: Turns a ready pack into a failed one that names the item, such as a file the loader of the game refused. MOTECH_ERR_NOT_FOUND counts it as missing and every other status as corrupt.
- `motech_pack_verdict`: Returns MOTECH_PACK_EXIT when an essential pack failed, MOTECH_PACK_FIRST_START when one is new, MOTECH_PACK_CONTINUE when only optional ones failed and MOTECH_PACK_BOOT when every installed pack is whole. The first that holds wins.
- `motech_pack_check_vfs`: self is the MoTechVfs. Reads the file as motech_vfs_read does, so a file that a player changed passes while it is a valid one of its kind.
- `motech_pack_check_archive`: self is the MoTechArchive. Returns MOTECH_ERR_NOT_FOUND for a file the archive lacks.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
  - [pack_archive](pack_archive.md)
  - [vfs](vfs.md)
- Used By: none
