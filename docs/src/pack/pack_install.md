<!-- motech:generated, do not edit by hand -->
[Prev](pack_envelope.md) | [Up](../../Home.md) | [Next](pack_switch.md)

# pack_install

The staged install of one edition of a game onto its base pack. An extractor writes the files of the edition to a stage folder, and the commit moves them into the pack. A caller MUST check the status of a call before it reads an output. Every edition of a game adds to the same pack. An install places files and replaces those that the same edition placed before. It never replaces a file that another edition or the player brought, and it deletes no file of a pack and no ROM. One small record file for each edition decides an install. Until it is written the pack is as it was, so a cancel, a full disk or a crash costs nothing. After it is written the install goes forward, and motech_install_recover finishes it at the next start. Each file moves in one step, so a match that runs keeps what it has open and never meets a half written file.

- Module: `pack`
- Header: `include/motech/pack_install.h`
- Source: `src/pack/pack_install.c`

## Types

- `MoTechInstallPart`: Holds the digest and the size in bytes.
- `MoTechInstallEdition`: Names the pack it adds to, the folder of that pack below the root, the edition, the version of its extractor and the ROMs it is made from.
- `MoTechInstallStore`: Holds the disk, the root folder of the player and the folder below it for the records and the stages.
- `MoTechInstallState`: Tells a pack that is not there, an edition that is installed from the same ROM, one from another version or ROM, a pack that has other editions only, and an edition that lost a file or whose install did not end.
- `MoTechInstallOutcome`: Counts the files that were placed and those that were kept because another edition or the player brought them, and tells whether files still wait for the next start.
- `MoTechInstall`: Holds the store, the edition and the stage folder.

## Functions

- `motech_install_state`: Reads the record of the edition and looks whether each file it names is there. It reads no content, which is the work of motech/pack_audit.h.
- `motech_install_adopt`: Writes the record of a pack that was made before MoTech kept one, with the files that belong to the edition.
- `motech_install_begin`: Empties and makes the stage folder. An earlier install of the edition that waits is finished first.
- `motech_install_stage`: Returns the full path of the folder that the extractor writes the files of the edition to, each where it lies in the pack.
- `motech_install_commit`: Checks the stage, writes the record and moves each file. A file that cannot move now, such as one Windows holds open, leaves the install pending, and that is a success.
- `motech_install_cancel`: Removes the stage folder and frees the install.
- `motech_install_recover`: Moves the files of every decided install that waits and removes every other stage. A game calls it at start, before it audits and mounts its packs.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [fs](../core/fs.md)
  - [text](../core/text.md)
  - [vfs](vfs.md)
- Used By:
  - [installer](../installer/installer.md)
