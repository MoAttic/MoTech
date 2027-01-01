<!-- motech:generated, do not edit by hand -->
[Prev](check.md) | [Up](../../Home.md) | [Next](run.md)

# installer

The installer that a game opens over its menu, also while a match is paused. A player browses for ROMs and marks as many as they like. The installer hashes each one, tells which edition it is and how that stands to what is installed, and adds the chosen ones to their packs. A game gives its editions, its extractor and the places to look in. A caller MUST check the status of a call before it reads an output. The work is cut into short steps that a host calls until its time for a frame is spent, so the game behind the panel keeps drawing. A ROM is only read: nothing here deletes, moves or changes one. Packs grow on the disk alone, by the rules of motech/pack_install.h. What a game has loaded is never touched, and the game mounts its packs again once the installer is closed, in a match only after it ends. One thread at a time uses an installer.

- Module: `installer`
- Header: `include/motech/installer.h`
- Source: `src/installer/installer.c`

## Types

- `MoTechInstallerEdition`: Holds the edition, what the list calls it, what a person calls its pack and the bytes that its files take.
- `MoTechInstallerPlace`: Holds what the list calls it and its path.
- `MoTechInstallerGuess`: Tells a ROM that the host knows and that is cut short or damaged from one it does not know, with a few words on why, or null.
- `MoTechInstallerJob`: Holds the edition, its ROMs in the order of its parts and the folder that it writes to.
- `MoTechInstallerProgress`: Holds the file at work, or null, the part of the edition that is done and whether all is written.
- `MoTechInstallerHost`: open lends the bytes of a ROM and close ends the loan. A host that knows several byte orders or archives gives the bytes in the one order that the digests were made from. guess looks at a ROM that is none of the editions. room writes the bytes that are free on the disk of the packs. begin starts an extraction, step does a short part of it and end frees it, also in the middle.
- `MoTechInstallerConfig`: Holds the store, the editions, the places, the file name endings that the list shows, the host, whether a match is paused behind the panel and the release version of the game, which the panel shows in its top left corner.
- `MoTechInstallerPhase`: Names the step: a player marks files, the files are read, a player chooses what to install, the installs run, the list of outcomes, and gone.
- `MoTechRomState`: Tells a file nobody read yet, one that can be installed as new, again, as another edition, as another revision or to repair, one that cannot, and the outcomes of an install.
- `MoTechInstallerRom`: Holds its path, its state, its edition, or null, whether it is chosen and a few words on a state that needs them.
- `MoTechInstallerTotals`: Counts the editions that were added, that wait for the next start, and that failed.
- `MoTechInstallerPointerKind`: Names a move, a press of the main button and a turn of the wheel.
- `MoTechInstallerPointer`: Holds the kind, the place on the surface of the last frame and the rows of a wheel, above 0 for down.
- `MoTechInstaller`: Holds the phase, the list of the folder, the marked files and the work that runs.

## Functions

- `motech_installer_create`: Checks the config and shows the places, or the files of the only one.
- `motech_installer_destroy`: Stops the work that runs as a cancel does and frees everything.
- `motech_installer_mark`: Adds the file to the marked ones. A file that is marked stays so.
- `motech_installer_input`: Moves the focus, or does what the focused row or button says. Back goes one folder up, to the phase before or out, and stops the work that runs.
- `motech_installer_pointer`: A move puts the focus under the pointer, a press also accepts it and a wheel scrolls.
- `motech_installer_step`: Reads a piece of a ROM, starts or ends an install or runs one step of the extractor.
- `motech_installer_busy`: Returns true while files are read and while installs run.
- `motech_installer_phase`: Returns the phase.
- `motech_installer_rom_count`: Returns how many motech_installer_rom knows.
- `motech_installer_rom`: Writes what is known of the file at the index, in the order they were marked.
- `motech_installer_totals`: Returns the totals of every install since motech_installer_create.
- `motech_installer_frame`: Fills out as motech_inset_frame does and keeps the places for the pointer.

---

## Related

- Module: `installer`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
  - [pack_archive](../pack/pack_archive.md)
  - [pack_install](../pack/pack_install.md)
  - [inset_screen](../ui/inset_screen.md)
- Used By: none
