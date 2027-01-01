#include <inttypes.h>

#include "internal.h"
#include "motech/text.h"

/**
 * @module The installs of a batch, one edition after the other. Each one MUST end in a commit or a
 * cancel of motech/pack_install.h, so a pack is as it was or has the whole edition.
 */

constexpr uint64_t BYTES_PER_MB = 1000000;

/** Returns what a person reads for a status. */
static const char *reason_of(int status) {
    switch (status) {
    case MOTECH_ERR_FULL:
        return "the disk is full";
    case MOTECH_ERR_NOMEM:
        return "out of memory";
    case MOTECH_ERR_FORMAT:
        return "the ROM cannot be unpacked";
    case MOTECH_ERR_EXISTS:
        return "an earlier install waits for a restart";
    default:
        return "a file cannot be read or written";
    }
}

/** Gives every chosen file of an edition its outcome. */
static void settle_files(MoTechInstaller *installer, size_t edition, MoTechRomState state,
                         const char *reason) {
    for (size_t i = 0; i < installer->file_count; i++) {
        MoTechInstallerFile *file = &installer->files[i];
        if (file->chosen && file->edition == edition) {
            file->state = state;
            motech_text_message(file->reason, sizeof file->reason, "%s", reason);
        }
    }
}

/** Ends the extractor and the loans of the ROMs. */
static void end_work(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    const MoTechInstallerHost *host = &installer->config.host;
    if (runner->work != nullptr) {
        host->end(runner->work);
        runner->work = nullptr;
    }
    while (runner->rom_count > 0) {
        runner->rom_count--;
        host->close(host->self, &runner->roms[runner->rom_count]);
    }
}

/** Goes to the next edition of the batch. */
static void next_edition(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    runner->at++;
    runner->finished++;
    runner->fraction = 0.0f;
    runner->file[0] = '\0';
}

/** Ends an install that failed and tells why. The pack is as it was. */
static void fail_install(MoTechInstaller *installer, const char *reason) {
    MoTechInstallerRunner *runner = &installer->runner;
    end_work(installer);
    motech_install_cancel(runner->install);
    runner->install = nullptr;
    settle_files(installer, runner->at, MOTECH_ROM_FAILED, reason);
    installer->totals.failed++;
    next_edition(installer);
}

/** Lends the ROMs of an edition in the order of its parts. */
static int open_roms(MoTechInstaller *installer, size_t edition) {
    MoTechInstallerRunner *runner = &installer->runner;
    const MoTechInstallerHost *host = &installer->config.host;
    size_t parts = installer->config.editions[edition].edition.part_count;
    for (size_t part = 0; part < parts; part++) {
        size_t i = 0;
        while (i < installer->file_count) {
            const MoTechInstallerFile *file = &installer->files[i];
            if (file->chosen && file->edition == edition && file->part == part) {
                break;
            }
            i++;
        }
        if (i == installer->file_count) {
            return MOTECH_ERR_NOT_FOUND;
        }
        runner->roms[part] = (MoTechArchiveSource){0};
        int status = host->open(host->self, installer->files[i].path, &runner->roms[part]);
        if (status != MOTECH_OK) {
            return status;
        }
        runner->rom_count++;
    }
    return MOTECH_OK;
}

/** Tells whether the disk has room for an edition, and else writes how much it needs. */
static bool has_room(const MoTechInstaller *installer, size_t edition,
                     char reason[MOTECH_INSTALLER_REASON_CAP]) {
    const MoTechInstallerHost *host = &installer->config.host;
    uint64_t needs = installer->config.editions[edition].bytes;
    uint64_t room = 0;
    bool asked = host->room != nullptr && needs > 0;
    if (!asked || host->room(host->self, &room) != MOTECH_OK || room >= needs) {
        return true; /* with no answer the writes themselves tell a full disk */
    }
    motech_text_message(reason, MOTECH_INSTALLER_REASON_CAP,
                        "needs %" PRIu64 " MB, %" PRIu64 " MB free",
                        (needs + BYTES_PER_MB - 1) / BYTES_PER_MB, room / BYTES_PER_MB);
    return false;
}

/** Starts the install of an edition. */
static void start_install(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    const MoTechInstallerConfig *config = &installer->config;
    const MoTechInstallerEdition *edition = &config->editions[runner->at];
    char reason[MOTECH_INSTALLER_REASON_CAP];
    if (!has_room(installer, runner->at, reason)) {
        fail_install(installer, reason);
        return;
    }
    int status = open_roms(installer, runner->at);
    if (status == MOTECH_OK) {
        status = motech_install_begin(&config->store, &edition->edition, &runner->install);
    }
    if (status == MOTECH_OK) {
        const MoTechInstallerJob job = {
            .edition = edition,
            .rom_count = runner->rom_count,
            .roms = runner->roms,
            .stage = motech_install_stage(runner->install),
        };
        status = config->host.begin(config->host.self, &job, &runner->work);
    }
    if (status != MOTECH_OK) {
        fail_install(installer, reason_of(status));
    }
}

/** Moves the files of an install that wrote all of them into the pack. */
static void commit_install(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    end_work(installer);
    MoTechInstallOutcome outcome = {0};
    int status = motech_install_commit(runner->install, &outcome);
    runner->install = nullptr;
    if (status != MOTECH_OK) {
        fail_install(installer, reason_of(status));
        return;
    }
    settle_files(installer, runner->at, outcome.pending ? MOTECH_ROM_PENDING : MOTECH_ROM_ADDED,
                 "");
    installer->totals.pending += outcome.pending ? 1 : 0;
    installer->totals.added += outcome.pending ? 0 : 1;
    next_edition(installer);
}

/** Runs one step of the extractor. */
static void extract(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    MoTechInstallerProgress progress = {0};
    int status = installer->config.host.step(runner->work, &progress);
    if (status != MOTECH_OK) {
        fail_install(installer, reason_of(status));
        return;
    }
    if (progress.done) {
        commit_install(installer);
        return;
    }
    bool sound = progress.fraction >= 0.0f && progress.fraction <= 1.0f;
    runner->fraction = sound ? progress.fraction : runner->fraction;
    const char *file = progress.file != nullptr ? progress.file : "";
    motech_text_message(runner->file, sizeof runner->file, "%s", file);
}

/** Tells whether an edition is in the batch. */
static bool planned(const MoTechInstaller *installer, size_t edition) {
    for (size_t i = 0; i < installer->file_count; i++) {
        if (installer->files[i].chosen && installer->files[i].edition == edition) {
            return true;
        }
    }
    return false;
}

void motech_installer_run_start(MoTechInstaller *installer) {
    installer->runner = (MoTechInstallerRunner){.planned = motech_installer_chosen(installer)};
}

bool motech_installer_run_step(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    if (runner->install != nullptr) {
        extract(installer);
        return false;
    }
    while (runner->at < installer->config.edition_count && !planned(installer, runner->at)) {
        runner->at++;
    }
    if (runner->at == installer->config.edition_count) {
        return true;
    }
    start_install(installer);
    return false;
}

void motech_installer_run_cancel(MoTechInstaller *installer) {
    MoTechInstallerRunner *runner = &installer->runner;
    end_work(installer);
    motech_install_cancel(runner->install);
    runner->install = nullptr;
    for (size_t e = runner->at; e < installer->config.edition_count; e++) {
        settle_files(installer, e, MOTECH_ROM_CANCELLED, "");
    }
}
