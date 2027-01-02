#ifndef MOTECH_EXTRACT_PACKS_H
#define MOTECH_EXTRACT_PACKS_H

#include <stddef.h>

#include "motech/extract_screen.h"
#include "motech/status.h"

/**
 * @module The packs on the opening extraction screen: what passed, what is extracted again and what
 * did not load, with the prompt that tells what a press does. A caller MUST check the status of a
 * call.
 */

/** Most paths that a failed pack names. */
#define MOTECH_EXTRACT_MAX_ITEMS 3
/** Most rows that a failed pack takes: the pack and its paths. The ROMs not found take one more. */
#define MOTECH_EXTRACT_FAILURE_ROWS (MOTECH_EXTRACT_MAX_ITEMS + 1)
/** Most characters of a path row. A longer path keeps its end after three dots. */
#define MOTECH_EXTRACT_PATH_CHARS 48

/**
 * What is wrong with a pack.
 * @behavior Tells single files from a whole pack that is gone and one that cannot be read.
 * @invariant MOTECH_EXTRACT_FAULT_FILES is 0.
 */
typedef enum MoTechExtractFault {
    MOTECH_EXTRACT_FAULT_FILES = 0,
    MOTECH_EXTRACT_FAULT_PACK_MISSING,
    MOTECH_EXTRACT_FAULT_PACK_CORRUPT
} MoTechExtractFault;

/**
 * One pack that did not load.
 * @behavior Holds the name of the pack, how many files are missing and corrupt, the paths of the
 * first of them, the ROM that was looked for and not found, null for none, what is wrong, why the
 * reader of a whole pack refused it, null for none, and whether the game needs the pack. A reason
 * stands on the screen in place of the words of the fault.
 * @invariant Every text is printable ASCII. FILES has at least one file and one path, no more
 * paths than files and no reason. A whole pack has no files and at most one path, its own.
 */
typedef struct MoTechExtractFailure {
    const char *pack;
    size_t missing, corrupt;
    const char *const *items;
    size_t item_count;
    const char *rom;
    MoTechExtractFault fault;
    const char *reason;
    bool essential;
} MoTechExtractFailure;

/**
 * Appends something that passed.
 * @behavior Writes `Checked <what>` with a check mark, such as a pack by its name or
 * `override mod: 14 files replaced`.
 * @invariant Leaves the screen unchanged on failure, as motech_extract_screen_add_rom does.
 */
[[nodiscard]] int motech_extract_screen_add_checked(MoTechExtractScreen *screen, const char *what);

/**
 * Appends a ROM that stays where it is after its pack was extracted again.
 * @behavior Writes `Kept <rom>` with a check mark.
 * @invariant Leaves the screen unchanged on failure, as motech_extract_screen_add_rom does.
 */
[[nodiscard]] int motech_extract_screen_add_kept(MoTechExtractScreen *screen, const char *rom);

/**
 * Appends a pack whose ROM was found and that is extracted again next.
 * @behavior Writes `<pack>: <fault>` with no check mark, such as `<pack>: 1 file missing`. It is no
 * failure and changes no prompt.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a failure that breaks
 * the rules of its type and else as motech_extract_screen_add_rom does.
 */
[[nodiscard]] int motech_extract_screen_add_repair(MoTechExtractScreen *screen,
                                                   const MoTechExtractFailure *failure);

/**
 * Appends a pack that did not load.
 * @behavior Writes `Failed <pack>: <fault>` and a row for each path. When they do not fit, the last
 * row reads `and <n> more`. The fault is `pack missing`, `pack corrupt`, `<n> files missing` or
 * `<n> files corrupt`. Takes more slots than the screen was given when it has to, and the rows then
 * stand closer. With no row left at all the failure still counts for the prompt and the line under
 * the bar.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a null or unset screen,
 * once the screen is complete and for a failure that breaks the rules of its type.
 */
[[nodiscard]] int motech_extract_screen_add_failure(MoTechExtractScreen *screen,
                                                    const MoTechExtractFailure *failure);

/**
 * Ends a screen on its failed packs, also before any font or ROM was found.
 * @behavior Appends `No ROM found: <roms>` when a failure named one. After an essential pack failed
 * the bar stays where it is, the line under it reads `Stopped. <pack> is required to play` and the
 * prompt `Press any button to exit`. Else the bar is full, the line reads `Starts without <packs>`
 * and the prompt `Press any button to continue`. An active last row finishes as OK. A game font
 * that is not on screen yet is not swapped in.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a null or unset screen,
 * once the screen is complete and with no failed pack.
 */
[[nodiscard]] int motech_extract_screen_stop(MoTechExtractScreen *screen);

/**
 * Tells that every installed pack is whole.
 * @behavior Fills the bar and writes `All files found. No ROM needed` under it. There is no prompt
 * and no press: the game goes on by itself, and a later report writes over the line.
 * @invariant Leaves the screen unchanged on failure: MOTECH_ERR_INVALID for a null or unset screen,
 * in PAUSE, once the screen is complete and after a pack failed.
 */
[[nodiscard]] int motech_extract_screen_pass(MoTechExtractScreen *screen);

#endif
