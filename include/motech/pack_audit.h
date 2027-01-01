#ifndef MOTECH_PACK_AUDIT_H
#define MOTECH_PACK_AUDIT_H

#include <stddef.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The audit of the installed packs at the start of a game. It checks that every file each
 * installed pack should hold is there, asks the host to extract a pack again when one is not and
 * the ROM is found, and tells whether the game boots, continues without a pack or exits. The ROM
 * of a player is only read: a host MUST NOT delete, move or change one, before or after an
 * extraction. No call here deletes a file. A caller MUST check the status of a call before it
 * reads an output.
 *
 * A pack grows by addition: another edition of a ROM, a mod or a player may bring files to it. The
 * audit asks only for the files a view expects, so a file nobody expects is never a fault.
 */

/* The bytes of a path that a result names, the NUL included. */
constexpr size_t MOTECH_PACK_ITEM_MAX = 128;
/* Most paths that a result names. */
constexpr size_t MOTECH_PACK_ITEMS_MAX = 3;

/**
 * How much a game needs a pack.
 * @behavior Tells a pack the game cannot start without from a mod pack or a third party pack.
 * @invariant MOTECH_PACK_OPTIONAL is 0, so a pack is essential only when the game says so.
 */
typedef enum MoTechPackNeed { MOTECH_PACK_OPTIONAL = 0, MOTECH_PACK_ESSENTIAL } MoTechPackNeed;

/**
 * One pack a game declares.
 * @behavior Names the pack, what a screen calls it and whether the game needs it.
 * @invariant The id passes motech_pack_name_valid and the title is not empty.
 */
typedef struct MoTechPackEntry {
    const char *id;
    const char *title;
    MoTechPackNeed need;
} MoTechPackEntry;

/**
 * The files of one installed pack.
 * @behavior Lists the files the pack should hold and looks at one of them. check returns MOTECH_OK
 * for a sound file, MOTECH_ERR_NOT_FOUND for a missing one and any other status for a broken one.
 * @invariant A pack made from several editions expects the files of each one that was added.
 * check looks at the files of the pack alone, never through the mods over it, so a mod
 * neither breaks a pack nor hides a hole in it. covered is optional. It tells whether a mod that is
 * on brings the file, which then counts as there when the pack lost it.
 */
typedef struct MoTechPackView {
    void *self;
    size_t expected_count;
    const char *(*expected)(void *self, size_t index);
    int (*check)(void *self, const char *path);
    bool (*covered)(void *self, const char *path);
} MoTechPackView;

/**
 * Where a pack stands.
 * @behavior Tells a pack nobody looked at, an optional one that is not installed, an essential one
 * that the player never had, a whole one and a failed one.
 * @invariant MOTECH_PACK_UNCHECKED is 0. An essential pack that was installed and is gone has
 * failed.
 */
typedef enum MoTechPackState {
    MOTECH_PACK_UNCHECKED = 0,
    MOTECH_PACK_ABSENT,
    MOTECH_PACK_NEW,
    MOTECH_PACK_READY,
    MOTECH_PACK_FAILED
} MoTechPackState;

/**
 * The outcome of one pack.
 * @behavior Holds the state, the first status that failed, whether the whole pack is missing or
 * cannot be opened, how many files are missing and corrupt, the paths of the first ones, how many
 * lost files a mod covers, whether a ROM was found for a pack that needed one, and whether the pack
 * was extracted again with what status.
 * @invariant A path is printable ASCII. A whole pack that failed has no file and no path. Its
 * status of MOTECH_ERR_NOT_FOUND means missing and every other one means corrupt.
 */
typedef struct MoTechPackResult {
    MoTechPackState state;
    int status;
    bool whole;
    size_t missing, corrupt;
    size_t item_count;
    char items[MOTECH_PACK_ITEMS_MAX][MOTECH_PACK_ITEM_MAX];
    size_t covered;
    bool rom_found;
    bool reextracted;
    int reextract_status;
} MoTechPackResult;

/**
 * Where a host keeps its packs and how it makes one.
 * @behavior open gives the view of an installed pack, MOTECH_ERR_NOT_FOUND for one that is not
 * installed and any other status for one that cannot be opened. close ends a view that open gave.
 * was_installed tells whether the player ever had the pack, which a host keeps in its config, so a
 * first start is no lost pack. rom_found tells whether a ROM of the pack is there. reextract makes
 * the pack from the ROMs that are, and lost tells what is wrong with it, for a screen.
 * @invariant The host sets every call, and close alone may be null. reextract only reads a ROM and
 * runs only after rom_found was true. It MUST keep the files that other editions added. It SHOULD
 * put the new pack over the old one in one step, so a failure leaves the old one.
 */
typedef struct MoTechPackStore {
    void *self;
    int (*open)(void *self, const char *id, MoTechPackView *out);
    void (*close)(void *self, MoTechPackView *view);
    bool (*was_installed)(void *self, const char *id);
    bool (*rom_found)(void *self, const char *id);
    int (*reextract)(void *self, const char *id, const MoTechPackResult *lost);
} MoTechPackStore;

/**
 * Everything one audit looks at.
 * @behavior Holds the packs of the game in the order of the results, and the store.
 * @invariant No two packs share an id and at least one is essential.
 */
typedef struct MoTechPackSet {
    const MoTechPackEntry *entries MOTECH_COUNTED_BY(count);
    size_t count;
    MoTechPackStore store;
} MoTechPackSet;

/**
 * What a game does after the audit.
 * @behavior Exits after an essential pack failed, asks for the ROM of an essential pack the player
 * never had, tells the player and continues after an optional one failed, and else boots with no
 * question.
 * @invariant MOTECH_PACK_EXIT is 0, so a missing verdict never starts a game.
 */
typedef enum MoTechPackVerdict {
    MOTECH_PACK_EXIT = 0,
    MOTECH_PACK_FIRST_START,
    MOTECH_PACK_CONTINUE,
    MOTECH_PACK_BOOT
} MoTechPackVerdict;

/**
 * Checks the packs a game declares.
 * @behavior Returns MOTECH_OK for a sound set and MOTECH_ERR_CONTRACT for no pack, no essential
 * one, a bad or repeated id, an empty title, an unknown need or a store that lacks a call.
 * @invariant No call of the store runs.
 */
[[nodiscard]] int motech_pack_set_validate(const MoTechPackSet *set);

/**
 * Audits every pack of a set.
 * @behavior Looks at each expected file of each installed pack. A pack that lost or broke a file,
 * also one a mod covers, and an essential pack that is not installed are extracted again when the
 * ROM is found and then looked at once more. With no ROM the files decide alone, so a whole pack is
 * ready. Every pack is audited, also after one failed. An essential pack that is not installed and
 * has no ROM has failed when the player had it before and is else MOTECH_PACK_NEW.
 * @invariant results has one place per pack. An optional pack that is not installed is never
 * extracted. A pack that expects no file, or a path motech_pack_path_valid refuses, is broken. No
 * ROM is asked for while a pack is whole. Returns MOTECH_ERR_INVALID for null results, the status
 * of motech_pack_set_validate, or MOTECH_ERR_NOMEM when the store ran out of memory. The packs from
 * that one on are then MOTECH_PACK_UNCHECKED.
 */
[[nodiscard]] int motech_pack_audit(const MoTechPackSet *set, MoTechPackResult *results);

/**
 * Audits one pack of a set.
 * @behavior Does for the pack at the index what motech_pack_audit does for every one. A game calls
 * it after it added files to a pack, also while a match runs.
 * @invariant No other pack is opened and nothing but result is written. Returns what
 * motech_pack_audit does, and MOTECH_ERR_INVALID for an index past the set. An extraction writes to
 * the pack, so a host that reads the pack in a match MUST let reextract keep what it reads.
 */
[[nodiscard]] int motech_pack_audit_one(const MoTechPackSet *set, size_t index,
                                        MoTechPackResult *result);

/**
 * Records that a pack of a finished audit did not load.
 * @behavior Turns a ready pack into a failed one that names the item, such as a file the loader of
 * the game refused. MOTECH_ERR_NOT_FOUND counts it as missing and every other status as corrupt.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing for a null result, a null or empty
 * item, a status of MOTECH_OK, a pack that failed as a whole and one that is neither ready nor
 * failed.
 */
[[nodiscard]] int motech_pack_result_fail(MoTechPackResult *result, const char *item, int status);

/**
 * Judges the results of a set.
 * @behavior Returns MOTECH_PACK_EXIT when an essential pack failed, MOTECH_PACK_FIRST_START when
 * one is new, MOTECH_PACK_CONTINUE when only optional ones failed and MOTECH_PACK_BOOT when every
 * installed pack is whole. The first that holds wins.
 * @invariant Null arguments, a set with no essential pack and an unchecked pack give
 * MOTECH_PACK_EXIT.
 */
[[nodiscard]] MoTechPackVerdict motech_pack_verdict(const MoTechPackSet *set,
                                                    const MoTechPackResult *results);

/**
 * Looks at a file of a pack that is a mounted MoTechVfs. Fits the check of a view.
 * @behavior self is the MoTechVfs. Reads the file as motech_vfs_read does, so a file that a player
 * changed passes while it is a valid one of its kind.
 * @invariant The vfs holds the layers of the pack alone.
 */
[[nodiscard]] int motech_pack_check_vfs(void *self, const char *path);

/**
 * Looks for a file of a pack that is an open MoTechArchive. Fits the check of a view.
 * @behavior self is the MoTechArchive. Returns MOTECH_ERR_NOT_FOUND for a file the archive lacks.
 * @invariant Only the directory is asked, so no content is read.
 */
[[nodiscard]] int motech_pack_check_archive(void *self, const char *path);

#endif
