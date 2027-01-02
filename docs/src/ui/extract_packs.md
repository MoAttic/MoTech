<!-- motech:generated, do not edit by hand -->
[Prev](../touch/touch.md) | [Up](../../Home.md) | [Next](extract_screen.md)

# extract_packs

The packs on the opening extraction screen: what passed, what is extracted again and what did not load, with the prompt that tells what a press does. A caller MUST check the status of a call.

- Module: `ui`
- Header: `include/motech/extract_packs.h`
- Source: `src/ui/extract_packs.c`

## Types

- `MoTechExtractFault`: Tells single files from a whole pack that is gone and one that cannot be read.
- `MoTechExtractFailure`: Holds the name of the pack, how many files are missing and corrupt, the paths of the first of them, the ROM that was looked for and not found, null for none, what is wrong, why the reader of a whole pack refused it, null for none, and whether the game needs the pack. A reason stands on the screen in place of the words of the fault.

## Functions

- `motech_extract_screen_add_checked`: Writes `Checked <what>` with a check mark, such as a pack by its name or `override mod: 14 files replaced`.
- `motech_extract_screen_add_kept`: Writes `Kept <rom>` with a check mark.
- `motech_extract_screen_add_repair`: Writes `<pack>: <fault>` with no check mark, such as `<pack>: 1 file missing`. It is no failure and changes no prompt.
- `motech_extract_screen_add_failure`: Writes `Failed <pack>: <fault>` and a row for each path. When they do not fit, the last row reads `and <n> more`. The fault is `pack missing`, `pack corrupt`, `<n> files missing` or `<n> files corrupt`. Takes more slots than the screen was given when it has to, and the rows then stand closer. With no row left at all the failure still counts for the prompt and the line under the bar.
- `motech_extract_screen_stop`: Appends `No ROM found: <roms>` when a failure named one. After an essential pack failed the bar stays where it is, the line under it reads `Stopped. <pack> is required to play` and the prompt `Press any button to exit`. Else the bar is full, the line reads `Starts without <packs>` and the prompt `Press any button to continue`. An active last row finishes as OK. A game font that is not on screen yet is not swapped in.
- `motech_extract_screen_pass`: Fills the bar and writes `All files found. No ROM needed` under it. There is no prompt and no press: the game goes on by itself, and a later report writes over the line.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
  - [extract_screen](extract_screen.md)
- Used By: none
