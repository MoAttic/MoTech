#ifndef MOTECH_INSTALLER_H
#define MOTECH_INSTALLER_H

#include <stddef.h>
#include <stdint.h>

#include "motech/inset_screen.h"
#include "motech/pack_archive.h"
#include "motech/pack_install.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The installer that a game opens over its menu, also while a match is paused. A player
 * browses for ROMs and marks as many as they like. The installer hashes each one, tells which
 * edition it is and how that stands to what is installed, and adds the chosen ones to their packs.
 * A game gives its editions, its extractor and the places to look in. A caller MUST check the
 * status of a call before it reads an output.
 *
 * The work is cut into short steps that a host calls until its time for a frame is spent, so the
 * game behind the panel keeps drawing. A ROM is only read: nothing here deletes, moves or changes
 * one. Packs grow on the disk alone, by the rules of motech/pack_install.h. What a game has loaded
 * is never touched, and the game mounts its packs again once the installer is closed, in a match
 * only after it ends.
 *
 * One thread at a time uses an installer.
 */

/**
 * An edition that a game can install.
 * @behavior Holds the edition, what the list calls it, what a person calls its pack and the bytes
 * that its files take.
 * @invariant Both titles are not empty. bytes is 0 when it is not known, and then no room is asked
 * for before the work.
 */
typedef struct MoTechInstallerEdition {
    MoTechInstallEdition edition;
    const char *title;
    const char *pack_title;
    uint64_t bytes;
} MoTechInstallerEdition;

/**
 * A folder that a player can look in.
 * @behavior Holds what the list calls it and its path.
 * @invariant Neither is empty. The root of a disk ends in a slash, such as `/` or `C:/`, and no
 * other path does.
 */
typedef struct MoTechInstallerPlace {
    const char *title;
    const char *path;
} MoTechInstallerPlace;

/**
 * What a host makes of a ROM that is none of its editions.
 * @behavior Tells a ROM that the host knows and that is cut short or damaged from one it does not
 * know, with a few words on why, or null.
 * @invariant A zeroed guess is a ROM that nobody knows.
 */
typedef struct MoTechInstallerGuess {
    bool damaged;
    const char *reason;
} MoTechInstallerGuess;

/**
 * What an extractor works on.
 * @behavior Holds the edition, its ROMs in the order of its parts and the folder that it writes to.
 * @invariant Everything lives until the work ends. The folder is empty and is the stage of
 * motech/pack_install.h, so a path below it is the path in the pack.
 */
typedef struct MoTechInstallerJob {
    const MoTechInstallerEdition *edition;
    const MoTechArchiveSource *roms MOTECH_COUNTED_BY(rom_count);
    size_t rom_count;
    const char *stage;
} MoTechInstallerJob;

/**
 * How far an extractor is.
 * @behavior Holds the file at work, or null, the part of the edition that is done and whether all
 * is written.
 * @invariant fraction is 0 to 1. The text lives until the next step.
 */
typedef struct MoTechInstallerProgress {
    const char *file;
    float fraction;
    bool done;
} MoTechInstallerProgress;

/**
 * What a game gives the installer.
 * @behavior open lends the bytes of a ROM and close ends the loan. A host that knows several byte
 * orders or archives gives the bytes in the one order that the digests were made from. guess looks
 * at a ROM that is none of the editions. room writes the bytes that are free on the disk of the
 * packs. begin starts an extraction, step does a short part of it and end frees it, also in the
 * middle.
 * @invariant guess and room may be null and the host sets every other call. open reads a ROM and
 * never writes to it. step writes below the stage of its job alone. It SHOULD return within a few
 * milliseconds. A status of MOTECH_ERR_FULL from it means a full disk.
 */
typedef struct MoTechInstallerHost {
    void *self;
    int (*open)(void *self, const char *path, MoTechArchiveSource *out);
    void (*close)(void *self, MoTechArchiveSource *rom);
    MoTechInstallerGuess (*guess)(void *self, const MoTechArchiveSource *rom);
    int (*room)(void *self, uint64_t *out);
    int (*begin)(void *self, const MoTechInstallerJob *job, void **work);
    int (*step)(void *work, MoTechInstallerProgress *out);
    void (*end)(void *work);
} MoTechInstallerHost;

/**
 * Everything an installer is made from.
 * @behavior Holds the store, the editions, the places, the file name endings that the list shows,
 * the host, whether a match is paused behind the panel and the release version of the game, which
 * the panel shows in its top left corner.
 * @invariant release passes motech_release_valid. There is at least one edition. They are installed
 * in the order of their list, so a batch always gives the same packs. No two share a digest or a
 * pack and an id. No endings show every file. All of it outlives the installer.
 */
typedef struct MoTechInstallerConfig {
    MoTechInstallStore store;
    const MoTechInstallerEdition *editions MOTECH_COUNTED_BY(edition_count);
    size_t edition_count;
    const MoTechInstallerPlace *places MOTECH_COUNTED_BY(place_count);
    size_t place_count;
    const char *const *endings MOTECH_COUNTED_BY(ending_count);
    size_t ending_count;
    MoTechInstallerHost host;
    bool in_match;
    const char *release;
} MoTechInstallerConfig;

/**
 * Where an installer stands.
 * @behavior Names the step: a player marks files, the files are read, a player chooses what to
 * install, the installs run, the list of outcomes, and gone.
 * @invariant A host draws the panel in every phase but MOTECH_INSTALLER_CLOSED.
 */
typedef enum MoTechInstallerPhase {
    MOTECH_INSTALLER_BROWSE = 0,
    MOTECH_INSTALLER_CHECK,
    MOTECH_INSTALLER_REVIEW,
    MOTECH_INSTALLER_RUN,
    MOTECH_INSTALLER_REPORT,
    MOTECH_INSTALLER_CLOSED
} MoTechInstallerPhase;

/**
 * What a marked file is, and in the end what became of it.
 * @behavior Tells a file nobody read yet, one that can be installed as new, again, as another
 * edition, as another revision or to repair, one that cannot, and the outcomes of an install.
 * @invariant MOTECH_ROM_WAITING is 0. MOTECH_ROM_NEW to MOTECH_ROM_REPAIR can be installed.
 */
typedef enum MoTechRomState {
    MOTECH_ROM_WAITING = 0,
    MOTECH_ROM_NEW,        /* its pack is not installed */
    MOTECH_ROM_INSTALLED,  /* this very edition is installed and whole */
    MOTECH_ROM_EDITION,    /* its pack has other editions only */
    MOTECH_ROM_REVISION,   /* its edition is installed from another ROM or extractor */
    MOTECH_ROM_REPAIR,     /* its edition is installed and lacks files */
    MOTECH_ROM_PART,       /* another ROM of its edition is not marked */
    MOTECH_ROM_REPEAT,     /* another marked file has the same bytes */
    MOTECH_ROM_ARCHIVE,    /* an archive that the host does not open */
    MOTECH_ROM_DAMAGED,    /* empty, cut short or broken */
    MOTECH_ROM_UNKNOWN,    /* no ROM that the game knows */
    MOTECH_ROM_UNREADABLE, /* the file cannot be read */
    MOTECH_ROM_ADDED,      /* its edition was installed */
    MOTECH_ROM_PENDING,    /* its edition is complete after the next start */
    MOTECH_ROM_FAILED,     /* its install failed and the pack is as it was */
    MOTECH_ROM_CANCELLED,  /* its install was stopped and the pack is as it was */
    MOTECH_ROM_STATE_COUNT
} MoTechRomState;

/**
 * One marked file.
 * @behavior Holds its path, its state, its edition, or null, whether it is chosen and a few words
 * on a state that needs them.
 * @invariant The texts live until the next call that changes the installer. reason may be empty.
 */
typedef struct MoTechInstallerRom {
    const char *path;
    MoTechRomState state;
    const MoTechInstallerEdition *edition;
    bool chosen;
    const char *reason;
} MoTechInstallerRom;

/**
 * What an installer did since it was made.
 * @behavior Counts the editions that were added, that wait for the next start, and that failed.
 * @invariant A host mounts its packs again when added is above 0.
 */
typedef struct MoTechInstallerTotals {
    size_t added, pending, failed;
} MoTechInstallerTotals;

/**
 * What a pointer did.
 * @behavior Names a move, a press of the main button and a turn of the wheel.
 * @invariant MOTECH_INSTALLER_POINT is 0.
 */
typedef enum MoTechInstallerPointerKind {
    MOTECH_INSTALLER_POINT = 0,
    MOTECH_INSTALLER_PRESS,
    MOTECH_INSTALLER_WHEEL
} MoTechInstallerPointerKind;

/**
 * One event of a mouse or a finger.
 * @behavior Holds the kind, the place on the surface of the last frame and the rows of a wheel,
 * above 0 for down.
 * @invariant wheel is read for MOTECH_INSTALLER_WHEEL alone.
 */
typedef struct MoTechInstallerPointer {
    MoTechInstallerPointerKind kind;
    float x, y;
    int wheel;
} MoTechInstallerPointer;

/**
 * An open installer.
 * @behavior Holds the phase, the list of the folder, the marked files and the work that runs.
 * @invariant Only the calls of this header change it.
 */
typedef struct MoTechInstaller MoTechInstaller;

/**
 * Opens an installer at its places.
 * @behavior Checks the config and shows the places, or the files of the only one.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, MOTECH_ERR_CONTRACT for a config that
 * breaks the rules of its type and MOTECH_ERR_NOMEM, and then there is no installer.
 */
[[nodiscard]] int motech_installer_create(const MoTechInstallerConfig *config,
                                          MoTechInstaller **out);

/**
 * Frees an installer.
 * @behavior Stops the work that runs as a cancel does and frees everything.
 * @invariant No pack is left half changed. A nullptr is accepted.
 */
void motech_installer_destroy(MoTechInstaller *installer);

/**
 * Marks a file, such as one of the file dialog of the system or one dropped on the window.
 * @behavior Adds the file to the marked ones. A file that is marked stays so.
 * @invariant Returns MOTECH_ERR_INVALID outside MOTECH_INSTALLER_BROWSE and for a null or empty
 * argument, and MOTECH_ERR_NOMEM.
 */
[[nodiscard]] int motech_installer_mark(MoTechInstaller *installer, const char *path);

/**
 * Takes a key or a button of a pad.
 * @behavior Moves the focus, or does what the focused row or button says. Back goes one folder up,
 * to the phase before or out, and stops the work that runs.
 * @invariant Returns MOTECH_ERR_INVALID for a null or closed installer and an unknown input, and
 * MOTECH_ERR_NOMEM. A folder that cannot be read is told on the panel and is no failure.
 */
[[nodiscard]] int motech_installer_input(MoTechInstaller *installer, MoTechInsetInput input);

/**
 * Takes an event of a mouse or a finger.
 * @behavior A move puts the focus under the pointer, a press also accepts it and a wheel scrolls.
 * @invariant The places are those of the last motech_installer_frame. Before the first one nothing
 * is hit. Returns what motech_installer_input does.
 */
[[nodiscard]] int motech_installer_pointer(MoTechInstaller *installer,
                                           MoTechInstallerPointer event);

/**
 * Does a short part of the work.
 * @behavior Reads a piece of a ROM, starts or ends an install or runs one step of the extractor.
 * @invariant Nothing happens in a phase with no work. A file or an edition that fails is told in
 * its row and is no failure. Returns MOTECH_ERR_INVALID for a null installer.
 */
[[nodiscard]] int motech_installer_step(MoTechInstaller *installer);

/**
 * Tells whether motech_installer_step has work to do.
 * @behavior Returns true while files are read and while installs run.
 * @invariant A null installer has none.
 */
[[nodiscard]] bool motech_installer_busy(const MoTechInstaller *installer);

/**
 * Reads where an installer stands.
 * @behavior Returns the phase.
 * @invariant A null installer is closed.
 */
[[nodiscard]] MoTechInstallerPhase motech_installer_phase(const MoTechInstaller *installer);

/**
 * Counts the marked files.
 * @behavior Returns how many motech_installer_rom knows.
 * @invariant A null installer has none.
 */
[[nodiscard]] size_t motech_installer_rom_count(const MoTechInstaller *installer);

/**
 * Reads a marked file.
 * @behavior Writes what is known of the file at the index, in the order they were marked.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and MOTECH_ERR_NOT_FOUND past the end.
 */
[[nodiscard]] int motech_installer_rom(const MoTechInstaller *installer, size_t index,
                                       MoTechInstallerRom *out);

/**
 * Reads what was done.
 * @behavior Returns the totals of every install since motech_installer_create.
 * @invariant A null installer did nothing.
 */
[[nodiscard]] MoTechInstallerTotals motech_installer_totals(const MoTechInstaller *installer);

/**
 * Lays out the picture on a surface.
 * @behavior Fills out as motech_inset_frame does and keeps the places for the pointer.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument, a closed installer and a size that is
 * not finite and positive, and leaves out unchanged then.
 */
[[nodiscard]] int motech_installer_frame(MoTechInstaller *installer, float width, float height,
                                         MoTechInsetFrame *out);

#endif
