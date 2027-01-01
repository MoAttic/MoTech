#ifndef MOTECH_INSTALLER_INTERNAL_H
#define MOTECH_INSTALLER_INTERNAL_H

#include "motech/installer.h"

/*
 * Private seam between the panel in installer.c, the list of files in browse.c, the reading of
 * marked files in check.c and the installs in run.c.
 */

/* The bytes of a few words on a file, the NUL included. */
constexpr size_t MOTECH_INSTALLER_REASON_CAP = 64;
/* The edition of a file that is none. */
constexpr size_t MOTECH_INSTALLER_NO_EDITION = SIZE_MAX;
/* A piece of a ROM that one step hashes. */
constexpr size_t MOTECH_INSTALLER_CHUNK_BYTES = (size_t)256 * 1024;

/** One row of a folder. */
typedef struct MoTechInstallerEntry {
    char *name;
    bool folder;
} MoTechInstallerEntry;

/** A marked file. Its digest is there once it was read to its end. */
typedef struct MoTechInstallerFile {
    char *path;
    MoTechRomState state;
    bool hashed;
    MoTechDigest digest;
    size_t edition, part;
    bool chosen;
    char reason[MOTECH_INSTALLER_REASON_CAP];
} MoTechInstallerFile;

/** The file that is read now. */
typedef struct MoTechInstallerReader {
    size_t at; /* in the marked files */
    bool open;
    MoTechArchiveSource source;
    MoTechDigestStream stream;
    uint64_t done;
    uint8_t *chunk; /* MOTECH_INSTALLER_CHUNK_BYTES */
} MoTechInstallerReader;

/** The install that runs now and how many a batch has. */
typedef struct MoTechInstallerRunner {
    size_t at; /* in the editions */
    size_t planned, finished;
    MoTechInstall *install; /* null between two installs */
    void *work;
    MoTechArchiveSource roms[MOTECH_INSTALL_PARTS_MAX];
    size_t rom_count; /* of those that are open */
    char file[MOTECH_EXTRACT_TEXT_CAP];
    float fraction;
} MoTechInstallerRunner;

/** Everything of an installer. */
struct MoTechInstaller {
    MoTechInstallerConfig config;
    MoTechInstallerPhase phase;
    MoTechInset inset;
    MoTechInsetFrame frame; /* the last one, for the pointer */
    char status[MOTECH_EXTRACT_TEXT_CAP];

    size_t place;
    size_t depth; /* of the folder below its place */
    char *folder; /* null while the places are shown */
    int folder_status;
    MoTechInstallerEntry *entries;
    size_t entry_count, entry_cap;

    MoTechInstallerFile *files;
    size_t file_count, file_cap;

    MoTechInstallerReader reader;
    MoTechInstallerRunner runner;
    MoTechInstallerTotals totals;
};

/** Returns the name at the end of a path. */
const char *motech_installer_name(const char *path);

/** Frees the list of the folder. */
void motech_installer_browse_free(MoTechInstaller *installer);

/** Shows the places, or the files of the only one. */
int motech_installer_browse_start(MoTechInstaller *installer);

/** Counts the rows of the place or the folder that is shown. */
size_t motech_installer_browse_rows(const MoTechInstaller *installer);

/** Fills one of these rows. */
void motech_installer_browse_row(const MoTechInstaller *installer, size_t index,
                                 MoTechInsetRow *out);

/** Opens the folder of a row, or marks or clears its file. */
int motech_installer_browse_accept(MoTechInstaller *installer, size_t index);

/** Goes one folder up. Returns MOTECH_ERR_NOT_FOUND when the places are shown already. */
int motech_installer_browse_up(MoTechInstaller *installer);

/** Marks every file of the folder, or clears them when all are marked. */
int motech_installer_browse_all(MoTechInstaller *installer);

/** Finds a marked file by its path. Returns the number of marked files for none. */
size_t motech_installer_find(const MoTechInstaller *installer, const char *path);

/** Clears every mark. */
void motech_installer_clear(MoTechInstaller *installer);

/** Starts to read the marked files. */
int motech_installer_check_start(MoTechInstaller *installer);

/** Reads a piece and returns true once every file is judged. */
bool motech_installer_check_step(MoTechInstaller *installer);

/** Ends the file that is read. */
void motech_installer_check_stop(MoTechInstaller *installer);

/** Tells whether a file can be installed. */
bool motech_installer_ready(const MoTechInstallerFile *file);

/** Chooses or drops every file of the edition of one. */
void motech_installer_toggle(MoTechInstaller *installer, size_t index);

/** Counts the editions that are chosen. */
size_t motech_installer_chosen(const MoTechInstaller *installer);

/** Starts the installs. */
void motech_installer_run_start(MoTechInstaller *installer);

/** Does a part of an install and returns true once none is left. */
bool motech_installer_run_step(MoTechInstaller *installer);

/** Stops the install that runs and marks the ones that are left as cancelled. */
void motech_installer_run_cancel(MoTechInstaller *installer);

#endif
