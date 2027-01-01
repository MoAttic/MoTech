[Up](Home)

# Content Installer

How a game lets a player add ROMs from its own menu, also while a match is paused. Call reference: [installer](src/installer/installer.md), [inset_screen](src/ui/inset_screen.md), [pack_install](src/pack/pack_install.md). Related: [PackIntegrity](PackIntegrity), [UI](UI).

## Parts

- `motech/installer.h` is what a game opens. It holds the list of files, the marks, the reading, the choice, the installs and the outcomes.
- `motech/inset_screen.h` is the panel: black over the dimmed picture of the game, with the badge of MoTech at its top right. It knows nothing of ROMs. A surface taller than wide gets a narrow, high panel with the text sizes of a landscape one, so a turned phone keeps its sizes.
- `motech/pack_install.h` is the staged install of one edition. A setup program MAY use it without the panel.

## Rules

- A ROM is only read. Nothing deletes, moves or changes one.
- Every edition of a game adds to one pack. An edition never replaces a file of another edition or of the player. A file of the pack is never deleted.
- A file that the same edition placed before is placed again, so a reinstall repairs it.
- A batch installs in the order of the editions of the config, whatever the order of the marks.
- A cancel, a full disk, a broken ROM or a crash before the commit leaves the pack as it was.
- A digest names an edition. A name or an ending of a file never does.

## What a Game Gives

- Its editions: pack, folder, id, version of the extractor, and the size and SHA-256 of each ROM. A set of discs is one edition with several parts.
- Its places to look in, such as the ROM folder and the home folder, and the endings that the list shows.
- `open`, which lends the bytes of a ROM. A host with several byte orders gives the one that the digests were made from. A host that opens archives gives the ROM inside. One that does not leaves the archive as it is, and the row asks the player to unpack it.
- `begin`, `step` and `end` of its extractor. A step writes below the stage and SHOULD take a few milliseconds.
- `guess` and `room`, if it can tell a damaged ROM and the free bytes of the disk.

## States of a File

| State | The row says | Chosen at first | Action |
| --- | --- | --- | --- |
| `MOTECH_ROM_NEW` | New | yes | Install |
| `MOTECH_ROM_INSTALLED` | Already installed | no | Reinstall |
| `MOTECH_ROM_EDITION` | Another edition | yes | Add |
| `MOTECH_ROM_REVISION` | Another revision | yes | Update |
| `MOTECH_ROM_REPAIR` | Installed with files missing | yes | Repair |
| `MOTECH_ROM_PART` | Incomplete, with the part that lacks | no | none |
| `MOTECH_ROM_REPEAT` | Same as another marked file | no | none |
| `MOTECH_ROM_ARCHIVE` | Unpack this archive first | no | none |
| `MOTECH_ROM_DAMAGED` | Damaged, with the reason | no | none |
| `MOTECH_ROM_UNKNOWN` | Not recognized | no | none |
| `MOTECH_ROM_UNREADABLE` | Cannot be read | no | none |

## Flow

1. At start the game calls `motech_install_recover`, then audits and mounts its packs.
2. The player opens the installer. The game pauses its music and calls `motech_installer_create`.
3. For each frame the game hands over keys, pad buttons and the pointer, calls `motech_installer_step` until its time is spent and draws `motech_installer_frame` over its own picture.
4. In `MOTECH_INSTALLER_CLOSED` the game reads `motech_installer_totals`, destroys the installer and resumes its music.
5. With `added` above 0 the game mounts its packs again. No restart is needed.

A file dialog of the system or a dropped file goes in through `motech_installer_mark`.

## In a Match

- The installer writes to the disk alone. What the match has loaded stays as it is.
- Each file moves into the pack in one step. A reader that has the old file open keeps it.
- `in_match` is set, and the game mounts its packs only after the match.
- Windows refuses to replace a file that is open. The install is then decided and reads `Complete after a restart`. The next `motech_install_recover` finishes it.

## On the Disk

- A pack lies at the folder of its edition, as loose files or as one archive for each edition.
- `<work>/<pack>.<edition>.install` is the record of an edition: its folder, version, digests and files.
- `<work>/stage/<pack>.<edition>` is the stage. It lies on the volume of the packs.
- A pack from before the records is named once with `motech_install_adopt`. Without it the edition reads as new, and an install places its files again.
