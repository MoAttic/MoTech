#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "motech/text.h"

/**
 * @module The reading of the marked files: the digest of each, the edition it is and how that
 * stands to what is installed. It MUST hold no more of a ROM than one piece at a time.
 */

/* The first bytes of a file, which name an archive. */
constexpr size_t HEAD_BYTES = 8;

/** How an archive starts and what a person calls it. */
typedef struct Archive {
    const char *head;
    size_t size;
    const char *name;
} Archive;

static const Archive k_archives[] = {
    {"PK\x03\x04", 4, "ZIP"}, {"PK\x05\x06", 4, "ZIP"},   {"7z\xbc\xaf\x27\x1c", 6, "7Z"},
    {"MComprHD", 8, "CHD"},   {"Rar!\x1a\x07", 6, "RAR"}, {"\x1f\x8b", 2, "GZ"},
};

/** Ends the judgment of a file with a state and a few words, or null. */
static void judge(MoTechInstallerFile *file, MoTechRomState state, const char *reason) {
    file->state = state;
    file->reason[0] = '\0';
    if (reason != nullptr) {
        motech_text_message(file->reason, sizeof file->reason, "%s", reason);
    }
}

/** Returns the edition of a part of this size, and of this digest when one is given. */
static bool find_part(const MoTechInstallerConfig *config, uint64_t size,
                      const MoTechDigest *digest, MoTechInstallerFile *out) {
    for (size_t e = 0; e < config->edition_count; e++) {
        const MoTechInstallEdition *edition = &config->editions[e].edition;
        for (size_t p = 0; p < edition->part_count; p++) {
            bool same = edition->parts[p].size == size;
            if (same && digest != nullptr) {
                same = motech_pack_digest_equal(&edition->parts[p].digest, digest);
            }
            if (same) {
                out->edition = e;
                out->part = p;
                return true;
            }
        }
    }
    return false;
}

/** Judges a file that is none of the editions: an archive, a damaged ROM or nothing known. */
static void judge_stranger(MoTechInstaller *installer, MoTechInstallerFile *file) {
    const MoTechArchiveSource *source = &installer->reader.source;
    char head[HEAD_BYTES] = {0};
    size_t size = source->size < sizeof head ? (size_t)source->size : sizeof head;
    if (source->read(source->self, 0, head, size) != MOTECH_OK) {
        judge(file, MOTECH_ROM_UNREADABLE, nullptr);
        return;
    }
    for (size_t i = 0; i < sizeof k_archives / sizeof k_archives[0]; i++) {
        const Archive *archive = &k_archives[i];
        if (size >= archive->size && memcmp(head, archive->head, archive->size) == 0) {
            judge(file, MOTECH_ROM_ARCHIVE, archive->name);
            return;
        }
    }
    const MoTechInstallerHost *host = &installer->config.host;
    MoTechInstallerGuess guess = {0};
    if (host->guess != nullptr) {
        guess = host->guess(host->self, source);
    }
    judge(file, guess.damaged ? MOTECH_ROM_DAMAGED : MOTECH_ROM_UNKNOWN, guess.reason);
}

/** Opens the next file. One whose size fits no edition is judged without reading it. */
static void open_file(MoTechInstaller *installer, MoTechInstallerFile *file) {
    MoTechInstallerReader *reader = &installer->reader;
    const MoTechInstallerHost *host = &installer->config.host;
    reader->source = (MoTechArchiveSource){0};
    reader->open = host->open(host->self, file->path, &reader->source) == MOTECH_OK;
    if (!reader->open) {
        judge(file, MOTECH_ROM_UNREADABLE, nullptr);
        return;
    }
    reader->done = 0;
    motech_pack_digest_start(&reader->stream);
    MoTechInstallerFile ignored;
    if (reader->source.size == 0) {
        judge(file, MOTECH_ROM_DAMAGED, "empty file");
    } else if (!find_part(&installer->config, reader->source.size, nullptr, &ignored)) {
        judge_stranger(installer, file);
    }
}

/** Hashes one piece of the open file and names its edition after the last one. */
static void hash_piece(MoTechInstaller *installer, MoTechInstallerFile *file) {
    MoTechInstallerReader *reader = &installer->reader;
    uint64_t left = reader->source.size - reader->done;
    size_t size = left < MOTECH_INSTALLER_CHUNK_BYTES ? (size_t)left : MOTECH_INSTALLER_CHUNK_BYTES;
    int status = reader->source.read(reader->source.self, reader->done, reader->chunk, size);
    if (status != MOTECH_OK) {
        judge(file, MOTECH_ROM_UNREADABLE, nullptr);
        return;
    }
    motech_pack_digest_add(&reader->stream, reader->chunk, size);
    reader->done += size;
    if (reader->done < reader->source.size) {
        return;
    }
    motech_pack_digest_end(&reader->stream, &file->digest);
    file->hashed = true;
    if (find_part(&installer->config, reader->source.size, &file->digest, file)) {
        judge(file, MOTECH_ROM_NEW, nullptr); /* how it stands follows once all are read */
    } else {
        judge_stranger(installer, file);
    }
}

bool motech_installer_ready(const MoTechInstallerFile *file) {
    return file->state >= MOTECH_ROM_NEW && file->state <= MOTECH_ROM_REPAIR;
}

/** Returns the first file that is the part of an edition, or the number of files. */
static size_t find_rom(const MoTechInstaller *installer, size_t edition, size_t part) {
    size_t i = 0;
    while (i < installer->file_count) {
        const MoTechInstallerFile *file = &installer->files[i];
        if (file->edition == edition && file->part == part) {
            break;
        }
        i++;
    }
    return i;
}

/** Returns how an edition stands to what is installed, as the state of its files. */
static MoTechRomState stand_of(const MoTechInstaller *installer, size_t edition) {
    static const MoTechRomState states[] = {
        [MOTECH_INSTALL_ABSENT] = MOTECH_ROM_NEW,
        [MOTECH_INSTALL_SAME] = MOTECH_ROM_INSTALLED,
        [MOTECH_INSTALL_OUTDATED] = MOTECH_ROM_REVISION,
        [MOTECH_INSTALL_OTHER] = MOTECH_ROM_EDITION,
        [MOTECH_INSTALL_BROKEN] = MOTECH_ROM_REPAIR,
    };
    MoTechInstallState state = MOTECH_INSTALL_ABSENT;
    const MoTechInstallerConfig *config = &installer->config;
    int status = motech_install_state(&config->store, &config->editions[edition].edition, &state);
    /* a record that cannot be read is one to repair */
    return status == MOTECH_OK ? states[state] : MOTECH_ROM_REPAIR;
}

/** Counts the parts of an edition that are marked, up to the first one that is not. */
static size_t count_parts(const MoTechInstaller *installer, size_t edition) {
    size_t parts = installer->config.editions[edition].edition.part_count;
    size_t part = 0;
    while (part < parts && find_rom(installer, edition, part) < installer->file_count) {
        part++;
    }
    return part;
}

/** Judges every file of one edition. A file that has the bytes of an earlier one is a repeat. */
static void judge_edition(MoTechInstaller *installer, size_t edition) {
    size_t parts = installer->config.editions[edition].edition.part_count;
    size_t marked = count_parts(installer, edition);
    MoTechRomState stand = MOTECH_ROM_PART;
    char reason[MOTECH_INSTALLER_REASON_CAP] = {0};
    if (marked == parts) {
        stand = stand_of(installer, edition);
    } else {
        motech_text_message(reason, sizeof reason, "part %zu of %zu", marked + 1, parts);
    }
    for (size_t i = 0; i < installer->file_count; i++) {
        MoTechInstallerFile *file = &installer->files[i];
        if (file->edition != edition) {
            continue;
        }
        if (find_rom(installer, edition, file->part) < i) {
            judge(file, MOTECH_ROM_REPEAT, nullptr);
        } else {
            judge(file, stand, reason);
        }
        file->chosen = motech_installer_ready(file) && stand != MOTECH_ROM_INSTALLED;
    }
}

int motech_installer_check_start(MoTechInstaller *installer) {
    MoTechInstallerReader *reader = &installer->reader;
    if (reader->chunk == nullptr) {
        reader->chunk = (uint8_t *)malloc(MOTECH_INSTALLER_CHUNK_BYTES);
        if (reader->chunk == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
    }
    reader->at = 0;
    reader->open = false;
    for (size_t i = 0; i < installer->file_count; i++) {
        MoTechInstallerFile *file = &installer->files[i];
        *file = (MoTechInstallerFile){.path = file->path, .edition = MOTECH_INSTALLER_NO_EDITION};
    }
    return MOTECH_OK;
}

void motech_installer_check_stop(MoTechInstaller *installer) {
    MoTechInstallerReader *reader = &installer->reader;
    if (reader->open) {
        installer->config.host.close(installer->config.host.self, &reader->source);
        reader->open = false;
    }
}

bool motech_installer_check_step(MoTechInstaller *installer) {
    MoTechInstallerReader *reader = &installer->reader;
    if (reader->at == installer->file_count) {
        for (size_t e = 0; e < installer->config.edition_count; e++) {
            judge_edition(installer, e);
        }
        return true;
    }
    MoTechInstallerFile *file = &installer->files[reader->at];
    if (reader->open) {
        hash_piece(installer, file);
    } else {
        open_file(installer, file);
    }
    if (file->state != MOTECH_ROM_WAITING) {
        motech_installer_check_stop(installer);
        reader->at++;
    }
    return false;
}

void motech_installer_toggle(MoTechInstaller *installer, size_t index) {
    const MoTechInstallerFile *at = &installer->files[index];
    if (!motech_installer_ready(at)) {
        return;
    }
    bool chosen = !at->chosen;
    for (size_t i = 0; i < installer->file_count; i++) {
        MoTechInstallerFile *file = &installer->files[i];
        if (file->edition == at->edition && motech_installer_ready(file)) {
            file->chosen = chosen;
        }
    }
}

size_t motech_installer_chosen(const MoTechInstaller *installer) {
    size_t count = 0;
    for (size_t i = 0; i < installer->file_count; i++) {
        /* the first part stands for its edition */
        count += installer->files[i].chosen && installer->files[i].part == 0 ? 1 : 0;
    }
    return count;
}
