#ifndef MOTECH_PACK_INSTALL_H
#define MOTECH_PACK_INSTALL_H

#include <stddef.h>
#include <stdint.h>

#include "motech/fs.h"
#include "motech/pack.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The staged install of one edition of a game onto its base pack. An extractor writes the
 * files of the edition to a stage folder, and the commit moves them into the pack. A caller MUST
 * check the status of a call before it reads an output.
 *
 * Every edition of a game adds to the same pack. An install places files and replaces those that
 * the same edition placed before. It never replaces a file that another edition or the player
 * brought, and it deletes no file of a pack and no ROM.
 *
 * One small record file for each edition decides an install. Until it is written the pack is as it
 * was, so a cancel, a full disk or a crash costs nothing. After it is written the install goes
 * forward, and motech_install_recover finishes it at the next start. Each file moves in one step,
 * so a match that runs keeps what it has open and never meets a half written file.
 */

/* Most ROMs of one edition, such as the discs of a set. */
constexpr size_t MOTECH_INSTALL_PARTS_MAX = 4;

/**
 * One ROM of an edition.
 * @behavior Holds the digest and the size in bytes.
 * @invariant The digest is that of the bytes a host reads, after it put them into their one order.
 */
typedef struct MoTechInstallPart {
    MoTechDigest digest;
    uint64_t size;
} MoTechInstallPart;

/**
 * One edition of a game.
 * @behavior Names the pack it adds to, the folder of that pack below the root, the edition, the
 * version of its extractor and the ROMs it is made from.
 * @invariant pack and id pass motech_pack_name_valid and folder passes motech_pack_path_valid. The
 * version is above 0 and grows when the extractor writes other files. There are 1 to
 * MOTECH_INSTALL_PARTS_MAX parts. All editions of a pack name the same folder.
 */
typedef struct MoTechInstallEdition {
    const char *pack;
    const char *folder;
    const char *id;
    uint32_t version;
    size_t part_count;
    MoTechInstallPart parts[MOTECH_INSTALL_PARTS_MAX];
} MoTechInstallEdition;

/**
 * Where packs, records and stages lie.
 * @behavior Holds the disk, the root folder of the player and the folder below it for the records
 * and the stages.
 * @invariant The root exists. work passes motech_pack_path_valid and lies in no pack. Everything
 * below the root is on one volume.
 */
typedef struct MoTechInstallStore {
    const MoTechFs *fs;
    const char *root;
    const char *work;
} MoTechInstallStore;

/**
 * How an edition stands to what is installed.
 * @behavior Tells a pack that is not there, an edition that is installed from the same ROM, one
 * from another version or ROM, a pack that has other editions only, and an edition that lost a file
 * or whose install did not end.
 * @invariant MOTECH_INSTALL_ABSENT is 0.
 */
typedef enum MoTechInstallState {
    MOTECH_INSTALL_ABSENT = 0,
    MOTECH_INSTALL_SAME,
    MOTECH_INSTALL_OUTDATED,
    MOTECH_INSTALL_OTHER,
    MOTECH_INSTALL_BROKEN
} MoTechInstallState;

/**
 * What a commit did.
 * @behavior Counts the files that were placed and those that were kept because another edition or
 * the player brought them, and tells whether files still wait for the next start.
 * @invariant A pending install is decided: nothing takes it back.
 */
typedef struct MoTechInstallOutcome {
    size_t placed, kept;
    bool pending;
} MoTechInstallOutcome;

/**
 * A running install.
 * @behavior Holds the store, the edition and the stage folder.
 * @invariant The store and the edition outlive it. motech_install_commit or motech_install_cancel
 * ends it.
 */
typedef struct MoTechInstall MoTechInstall;

/**
 * Tells how an edition stands to what is installed.
 * @behavior Reads the record of the edition and looks whether each file it names is there. It reads
 * no content, which is the work of motech/pack_audit.h.
 * @invariant Nothing is written. A pack with no record counts as not installed until
 * motech_install_adopt names what it holds. Returns MOTECH_ERR_CONTRACT for a store or an edition
 * that breaks the rules of its type, MOTECH_ERR_INVALID for a null out and else the status of the
 * disk.
 */
[[nodiscard]] int motech_install_state(const MoTechInstallStore *store,
                                       const MoTechInstallEdition *edition,
                                       MoTechInstallState *out);

/**
 * Records an edition that the pack already holds.
 * @behavior Writes the record of a pack that was made before MoTech kept one, with the files that
 * belong to the edition.
 * @invariant Returns MOTECH_ERR_EXISTS for an edition that has a record, MOTECH_ERR_NOT_FOUND for a
 * file the pack lacks and MOTECH_ERR_FORMAT for a path motech_pack_path_valid refuses. A refused
 * call writes nothing.
 */
[[nodiscard]] int motech_install_adopt(const MoTechInstallStore *store,
                                       const MoTechInstallEdition *edition,
                                       const char *const *files, size_t count);

/**
 * Starts the install of an edition.
 * @behavior Empties and makes the stage folder. An earlier install of the edition that waits is
 * finished first.
 * @invariant The pack is untouched. Returns MOTECH_ERR_EXISTS while the earlier install still
 * cannot finish, MOTECH_ERR_NOT_FOUND for a root that is not there and else what
 * motech_install_state does, and then there is no install.
 */
[[nodiscard]] int motech_install_begin(const MoTechInstallStore *store,
                                       const MoTechInstallEdition *edition, MoTechInstall **out);

/**
 * Names the stage folder.
 * @behavior Returns the full path of the folder that the extractor writes the files of the edition
 * to, each where it lies in the pack.
 * @invariant The folder is empty after motech_install_begin. The text lives as long as the install.
 */
[[nodiscard]] const char *motech_install_stage(const MoTechInstall *install MOTECH_BORROWED);

/**
 * Moves the staged files into the pack and ends the install.
 * @behavior Checks the stage, writes the record and moves each file. A file that cannot move now,
 * such as one Windows holds open, leaves the install pending, and that is a success.
 * @invariant The install is over after every call. On failure the stage is gone and the pack is as
 * it was: MOTECH_ERR_FORMAT for a stage with no file, a link or a path motech_pack_path_valid
 * refuses, MOTECH_ERR_FULL for a full disk, MOTECH_ERR_INVALID for a null argument and else the
 * status of the disk.
 */
[[nodiscard]] int motech_install_commit(MoTechInstall *install, MoTechInstallOutcome *out);

/**
 * Ends an install and drops what it staged.
 * @behavior Removes the stage folder and frees the install.
 * @invariant The pack is untouched. A nullptr is accepted.
 */
void motech_install_cancel(MoTechInstall *install);

/**
 * Finishes what an earlier run left.
 * @behavior Moves the files of every decided install that waits and removes every other stage. A
 * game calls it at start, before it audits and mounts its packs.
 * @invariant pending receives the installs that still wait, which a later start tries again. An
 * install whose staged files are lost stays recorded and reads as MOTECH_INSTALL_BROKEN. Returns
 * MOTECH_ERR_CONTRACT for a bad store, MOTECH_ERR_INVALID for a null pending and else the status of
 * the disk.
 */
[[nodiscard]] int motech_install_recover(const MoTechInstallStore *store, size_t *pending);

#endif
