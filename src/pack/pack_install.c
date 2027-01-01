#include "motech/pack_install.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "motech/text.h"

constexpr size_t PATH_CAP = 4096;
constexpr size_t FOLDER_CAP = 512;
/* Two pack names of at most 64 bytes, the dot between them and the suffix. */
constexpr size_t NAME_CAP = 2 * MOTECH_PACK_ID_MAX + 16;
constexpr size_t HEX_CAP = 2 * MOTECH_DIGEST_BYTES + 1;
constexpr size_t NUMBER_CAP = 16;
constexpr size_t RECORD_MAX_BYTES = (size_t)64 << 20;
constexpr size_t FIRST_CAP = 32;
constexpr uint32_t DECIMAL = 10;

static const char k_suffix[] = ".install";
static const char k_stage_dir[] = "stage";
/* The first line of a record, by whether its files still move. */
static const char k_moving[] = "motech.install.1 moving";
static const char k_installed[] = "motech.install.1 installed";
static const char k_word_file[] = "file";
static const char k_word_part[] = "part";
static const char k_word_folder[] = "folder";
static const char k_word_version[] = "version";

/** A running install: where it goes, what it is and where its files wait. */
struct MoTechInstall {
    MoTechInstallStore store;
    const MoTechInstallEdition *edition;
    char name[NAME_CAP]; /* of the record and of the stage: <pack>.<edition> */
    char stage[PATH_CAP];
};

/** A list of texts that it owns. */
typedef struct Texts {
    char **items;
    size_t count, cap;
} Texts;

/** What a record file says. Its files are sorted. */
typedef struct Record {
    bool moving;
    char folder[FOLDER_CAP];
    uint32_t version;
    size_t part_count;
    char parts[MOTECH_INSTALL_PARTS_MAX][HEX_CAP];
    Texts files;
} Record;

/** Releases the texts of a list and leaves it empty. */
static void texts_free(Texts *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i]);
    }
    free((void *)list->items);
    *list = (Texts){0};
}

/** Appends a copy of a text. */
static int texts_add(Texts *list, const char *text) {
    if (list->count == list->cap) {
        size_t cap = list->cap == 0 ? FIRST_CAP : list->cap * 2;
        char **items = (char **)realloc((void *)list->items, cap * sizeof(char *));
        if (items == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        list->items = items;
        list->cap = cap;
    }
    size_t bytes = strlen(text) + 1;
    char *copy = (char *)malloc(bytes);
    if (copy == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(copy, text, bytes);
    list->items[list->count++] = copy;
    return MOTECH_OK;
}

/** Orders two texts of a list by their bytes. */
static int order_texts(const void *a, const void *b) {
    const char *const *left = (const char *const *)a;
    const char *const *right = (const char *const *)b;
    return strcmp(*left, *right);
}

/** Sorts a list so that texts_have can look into it. */
static void texts_sort(Texts *list) {
    if (list->count > 1) {
        qsort((void *)list->items, list->count, sizeof(char *), order_texts);
    }
}

/** Looks for a text in a sorted list. */
static bool texts_have(const Texts *list, const char *text) {
    if (list->count == 0) {
        return false;
    }
    return bsearch((const void *)&text, (const void *)list->items, list->count, sizeof(char *),
                   order_texts) != nullptr;
}

/** Tells whether the store has a disk, a root and a folder for the records. */
static bool store_sound(const MoTechInstallStore *store) {
    if (store == nullptr || store->fs == nullptr || store->root == nullptr) {
        return false;
    }
    return store->root[0] != '\0' && motech_pack_path_valid(store->work);
}

/** Tells whether an edition has every name, a version and a fitting number of parts. */
static bool edition_sound(const MoTechInstallEdition *edition) {
    if (edition == nullptr || !motech_pack_name_valid(edition->pack)) {
        return false;
    }
    bool named = motech_pack_name_valid(edition->id) && motech_pack_path_valid(edition->folder);
    bool parted = edition->part_count > 0 && edition->part_count <= MOTECH_INSTALL_PARTS_MAX;
    return named && parted && edition->version > 0;
}

/** Joins a folder and what lies in it. */
static int join(char out[PATH_CAP], const char *folder, const char *name) {
    return motech_text_format(out, PATH_CAP, "%s/%s", folder, name);
}

/** Writes the name that the record and the stage of an edition share. */
static int name_of(const MoTechInstallEdition *edition, char out[NAME_CAP]) {
    return motech_text_format(out, NAME_CAP, "%s.%s", edition->pack, edition->id);
}

/** Writes the path of a record. */
static int record_path(const MoTechInstallStore *store, const char *name, char out[PATH_CAP]) {
    return motech_text_format(out, PATH_CAP, "%s/%s/%s%s", store->root, store->work, name,
                              k_suffix);
}

/** Writes the path of the folder that holds every stage. */
static int stages_path(const MoTechInstallStore *store, char out[PATH_CAP]) {
    return motech_text_format(out, PATH_CAP, "%s/%s/%s", store->root, store->work, k_stage_dir);
}

/** Writes the path of a stage folder. */
static int stage_path(const MoTechInstallStore *store, const char *name, char out[PATH_CAP]) {
    char stages[PATH_CAP];
    int status = stages_path(store, stages);
    return status == MOTECH_OK ? join(out, stages, name) : status;
}

/** Writes the path of a file of a pack. A link on the way is refused. */
static int pack_path(const MoTechInstallStore *store, const char *folder, const char *file,
                     char out[PATH_CAP]) {
    char below[PATH_CAP];
    int status = join(below, folder, file);
    if (status != MOTECH_OK) {
        return status;
    }
    if (!motech_fs_contained(store->fs, store->root, below)) {
        return MOTECH_ERR_INVALID;
    }
    return join(out, store->root, below);
}

/** Tells whether a pack holds a file. */
static bool pack_holds(const MoTechInstallStore *store, const char *folder, const char *file) {
    char path[PATH_CAP];
    return pack_path(store, folder, file, path) == MOTECH_OK &&
           store->fs->kind(store->fs->self, path) == MOTECH_FS_FILE;
}

/** Makes every folder below the root that the path of a file passes through. */
static int make_folders(const MoTechInstallStore *store, char *path) {
    for (char *c = path + strlen(store->root) + 1; *c != '\0'; c++) {
        if (*c != '/') {
            continue;
        }
        *c = '\0';
        int status = store->fs->mkdir(store->fs->self, path);
        *c = '/';
        if (status != MOTECH_OK) {
            return status;
        }
    }
    return MOTECH_OK;
}

/** Returns what follows a word and a space at the start of a line, or null. */
static const char *after(const char *line, const char *word) {
    size_t n = strlen(word);
    return strncmp(line, word, n) == 0 && line[n] == ' ' ? line + n + 1 : nullptr;
}

/** Reads a whole number above 0. */
static bool read_version(const char *text, uint32_t *out) {
    uint32_t value = 0;
    for (const char *c = text; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') {
            return false;
        }
        uint32_t digit = (uint32_t)(*c - '0');
        if (value > (UINT32_MAX - digit) / DECIMAL) {
            return false;
        }
        value = value * DECIMAL + digit;
    }
    *out = value;
    return value > 0;
}

/** Takes the digest of one part. */
static int read_part(Record *record, const char *text) {
    bool fits = record->part_count < MOTECH_INSTALL_PARTS_MAX && strlen(text) == HEX_CAP - 1;
    if (!fits) {
        return MOTECH_ERR_FORMAT;
    }
    memcpy(record->parts[record->part_count++], text, HEX_CAP);
    return MOTECH_OK;
}

/** Takes one line after the first one. */
static int read_line(Record *record, const char *line) {
    const char *value = after(line, k_word_file);
    if (value != nullptr) {
        return motech_pack_path_valid(value) ? texts_add(&record->files, value) : MOTECH_ERR_FORMAT;
    }
    value = after(line, k_word_part);
    if (value != nullptr) {
        return read_part(record, value);
    }
    value = after(line, k_word_folder);
    if (value != nullptr && motech_pack_path_valid(value)) {
        return motech_text_format(record->folder, sizeof record->folder, "%s", value);
    }
    value = after(line, k_word_version);
    bool versioned = value != nullptr && read_version(value, &record->version);
    return versioned ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Takes the first line, which names the format and tells whether files still move. */
static int read_first(Record *record, const char *line) {
    record->moving = strcmp(line, k_moving) == 0;
    return record->moving || strcmp(line, k_installed) == 0 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads the lines of a record. The text is cut into them. */
static int read_lines(Record *record, char *text) {
    int status = MOTECH_OK;
    for (size_t row = 0; status == MOTECH_OK && *text != '\0'; row++) {
        char *end = strchr(text, '\n');
        if (end == nullptr) {
            return MOTECH_ERR_FORMAT; /* every line ends, so a cut record is seen */
        }
        *end = '\0';
        status = row == 0 ? read_first(record, text) : read_line(record, text);
        text = end + 1;
    }
    if (status != MOTECH_OK) {
        return status;
    }
    bool headed = record->folder[0] != '\0' && record->version > 0;
    return headed && record->part_count > 0 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads the record of a name. A failure leaves nothing to release. */
static int record_load(const MoTechInstallStore *store, const char *name, Record *out) {
    *out = (Record){0};
    char path[PATH_CAP];
    int status = record_path(store, name, path);
    if (status != MOTECH_OK) {
        return status;
    }
    void *data = nullptr;
    size_t size = 0;
    status = store->fs->read(store->fs->self, path, RECORD_MAX_BYTES, &data, &size);
    if (status != MOTECH_OK) {
        return status;
    }
    char *text = (char *)data;
    status = strlen(text) == size ? read_lines(out, text) : MOTECH_ERR_FORMAT;
    free(data);
    if (status != MOTECH_OK) {
        texts_free(&out->files);
        return status;
    }
    texts_sort(&out->files);
    return MOTECH_OK;
}

/** Appends one line to a text that has room for it and returns its new end. */
static char *put_line(char *at, const char *word, const char *value) {
    size_t n = strlen(word);
    memcpy(at, word, n + 1); /* what follows stands on the end of each copy */
    at += n;
    *at++ = ' ';
    n = strlen(value);
    memcpy(at, value, n + 1);
    at += n;
    *at++ = '\n';
    return at;
}

/** Returns the most bytes that the text of a record takes. */
static size_t record_bytes(const Record *record) {
    /* more than the first line, the folder, the version and the digests take */
    size_t bytes = PATH_CAP;
    for (size_t i = 0; i < record->files.count; i++) {
        bytes += strlen(record->files.items[i]) + sizeof k_word_file + 1;
    }
    return bytes;
}

/** Writes the text of a record into a buffer of record_bytes and returns its length. */
static size_t record_print(const Record *record, const char *version, char *text) {
    const char *first = record->moving ? k_moving : k_installed;
    size_t length = strlen(first);
    memcpy(text, first, length + 1);
    text[length++] = '\n';
    char *at = put_line(text + length, k_word_folder, record->folder);
    at = put_line(at, k_word_version, version);
    for (size_t i = 0; i < record->part_count; i++) {
        at = put_line(at, k_word_part, record->parts[i]);
    }
    for (size_t i = 0; i < record->files.count; i++) {
        at = put_line(at, k_word_file, record->files.items[i]);
    }
    return (size_t)(at - text);
}

/** Writes a record in one step. */
static int record_save(const MoTechInstallStore *store, const char *name, const Record *record) {
    char path[PATH_CAP];
    char version[NUMBER_CAP];
    int status = record_path(store, name, path);
    if (status == MOTECH_OK) {
        status = motech_text_format(version, sizeof version, "%" PRIu32, record->version);
    }
    if (status == MOTECH_OK) {
        status = make_folders(store, path);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    char *text = (char *)malloc(record_bytes(record));
    if (text == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    size_t length = record_print(record, version, text);
    status = store->fs->write(store->fs->self, path, text, length);
    free(text);
    return status;
}

/** Fills what a record says of its edition and leaves its files alone. */
static int record_head(const MoTechInstallEdition *edition, Record *out) {
    out->version = edition->version;
    out->part_count = edition->part_count;
    for (size_t i = 0; i < edition->part_count; i++) {
        motech_pack_digest_hex(&edition->parts[i].digest, out->parts[i]);
    }
    return motech_text_format(out->folder, sizeof out->folder, "%s", edition->folder);
}

/** Tells whether a record comes from the ROMs and the version of an edition. */
static bool record_matches(const Record *record, const MoTechInstallEdition *edition) {
    bool same = record->version == edition->version && record->part_count == edition->part_count;
    for (size_t i = 0; same && i < edition->part_count; i++) {
        char hex[HEX_CAP];
        motech_pack_digest_hex(&edition->parts[i].digest, hex);
        same = strcmp(hex, record->parts[i]) == 0;
    }
    return same;
}

/** Tells whether every file of a record is in its pack. */
static bool record_whole(const MoTechInstallStore *store, const Record *record) {
    for (size_t i = 0; i < record->files.count; i++) {
        if (!pack_holds(store, record->folder, record->files.items[i])) {
            return false;
        }
    }
    return true;
}

/** Adds a name of a listing to a list. Fits MoTechFsNameFn. */
static int take_name(void *user, const char *name) {
    Texts *list = (Texts *)user;
    return texts_add(list, name);
}

/** Cuts the suffix of a record off a name. Returns false for the name of anything else. */
static bool cut_suffix(char *name) {
    size_t length = strlen(name);
    size_t tail = sizeof k_suffix - 1;
    if (length <= tail || strcmp(name + length - tail, k_suffix) != 0) {
        return false;
    }
    name[length - tail] = '\0';
    return true;
}

/** Lists the names of all records, without their suffix. */
static int list_records(const MoTechInstallStore *store, Texts *out) {
    char path[PATH_CAP];
    int status = join(path, store->root, store->work);
    if (status != MOTECH_OK) {
        return status;
    }
    status = store->fs->list(store->fs->self, path, take_name, out);
    size_t kept = 0;
    for (size_t i = 0; i < out->count; i++) {
        char *name = out->items[i];
        if (cut_suffix(name)) {
            out->items[kept++] = name;
        } else {
            free(name);
        }
    }
    out->count = kept;
    texts_sort(out);
    return status == MOTECH_ERR_NOT_FOUND ? MOTECH_OK : status; /* nothing was ever installed */
}

/** Lists the records of the other editions of the pack of an edition. */
static int list_siblings(const MoTechInstallStore *store, const MoTechInstallEdition *edition,
                         const char *own, Texts *out) {
    int status = list_records(store, out);
    size_t length = strlen(edition->pack);
    size_t kept = 0;
    for (size_t i = 0; i < out->count; i++) {
        char *name = out->items[i];
        bool same_pack = strncmp(name, edition->pack, length) == 0 && name[length] == '.';
        if (same_pack && strcmp(name, own) != 0) {
            out->items[kept++] = name;
        } else {
            free(name);
        }
    }
    out->count = kept;
    return status;
}

/** Judges an edition that has a record. */
static MoTechInstallState judge_record(const MoTechInstallStore *store,
                                       const MoTechInstallEdition *edition, const Record *record) {
    if (record->moving || !record_whole(store, record)) {
        return MOTECH_INSTALL_BROKEN;
    }
    return record_matches(record, edition) ? MOTECH_INSTALL_SAME : MOTECH_INSTALL_OUTDATED;
}

/** Judges an edition that has no record, by whether the pack has other editions. */
static int judge_missing(const MoTechInstallStore *store, const MoTechInstallEdition *edition,
                         const char *name, MoTechInstallState *out) {
    Texts others = {0};
    int status = list_siblings(store, edition, name, &others);
    if (status == MOTECH_OK) {
        *out = others.count > 0 ? MOTECH_INSTALL_OTHER : MOTECH_INSTALL_ABSENT;
    }
    texts_free(&others);
    return status;
}

int motech_install_state(const MoTechInstallStore *store, const MoTechInstallEdition *edition,
                         MoTechInstallState *out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!store_sound(store) || !edition_sound(edition)) {
        return MOTECH_ERR_CONTRACT;
    }
    char name[NAME_CAP];
    int status = name_of(edition, name);
    if (status != MOTECH_OK) {
        return status;
    }
    Record record;
    status = record_load(store, name, &record);
    if (status == MOTECH_OK) {
        *out = judge_record(store, edition, &record);
        texts_free(&record.files);
        return MOTECH_OK;
    }
    if (status == MOTECH_ERR_FORMAT) {
        *out = MOTECH_INSTALL_BROKEN;
        return MOTECH_OK;
    }
    return status == MOTECH_ERR_NOT_FOUND ? judge_missing(store, edition, name, out) : status;
}

/** Fills the files of a record from a list that the pack must hold. */
static int adopt_files(const MoTechInstallStore *store, Record *record, const char *const *files,
                       size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (!motech_pack_path_valid(files[i])) {
            return MOTECH_ERR_FORMAT;
        }
        if (!pack_holds(store, record->folder, files[i])) {
            return MOTECH_ERR_NOT_FOUND;
        }
        int status = texts_add(&record->files, files[i]);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    texts_sort(&record->files);
    return MOTECH_OK;
}

int motech_install_adopt(const MoTechInstallStore *store, const MoTechInstallEdition *edition,
                         const char *const *files, size_t count) {
    if (!store_sound(store) || !edition_sound(edition)) {
        return MOTECH_ERR_CONTRACT;
    }
    if (files == nullptr || count == 0) {
        return MOTECH_ERR_INVALID;
    }
    char name[NAME_CAP];
    char path[PATH_CAP];
    int status = name_of(edition, name);
    if (status == MOTECH_OK) {
        status = record_path(store, name, path);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    if (store->fs->kind(store->fs->self, path) != MOTECH_FS_MISSING) {
        return MOTECH_ERR_EXISTS;
    }
    Record record = {0};
    status = record_head(edition, &record);
    if (status == MOTECH_OK) {
        status = adopt_files(store, &record, files, count);
    }
    if (status == MOTECH_OK) {
        status = record_save(store, name, &record);
    }
    texts_free(&record.files);
    return status;
}

/** Moves one file of a decided install. A file that is in the pack already needs no move. */
static int move_file(const MoTechInstallStore *store, const char *stage, const Record *record,
                     const char *file) {
    char from[PATH_CAP];
    char to[PATH_CAP];
    int status = join(from, stage, file);
    if (status == MOTECH_OK) {
        status = pack_path(store, record->folder, file, to);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    const MoTechFs *fs = store->fs;
    if (fs->kind(fs->self, from) != MOTECH_FS_FILE) {
        return fs->kind(fs->self, to) == MOTECH_FS_FILE ? MOTECH_OK : MOTECH_ERR_NOT_FOUND;
    }
    status = make_folders(store, to);
    return status == MOTECH_OK ? fs->move(fs->self, from, to) : status;
}

/**
 * Moves every file of a decided install and records the end. A file that fails does not stop the
 * rest. MOTECH_ERR_NOT_FOUND tells that staged files are lost and another status that they wait.
 */
static int finish_install(const MoTechInstallStore *store, const char *name, Record *record) {
    char stage[PATH_CAP];
    int result = stage_path(store, name, stage);
    if (result != MOTECH_OK) {
        return result;
    }
    int waits = MOTECH_OK;
    for (size_t i = 0; i < record->files.count; i++) {
        int status = move_file(store, stage, record, record->files.items[i]);
        if (status == MOTECH_ERR_NOT_FOUND) {
            result = status;
        } else if (status != MOTECH_OK) {
            waits = status;
        }
    }
    result = waits != MOTECH_OK ? waits : result; /* a file that waits says more than a lost one */
    if (result != MOTECH_OK) {
        return result;
    }
    record->moving = false;
    result = record_save(store, name, record);
    if (result == MOTECH_OK) {
        /* a stage that stays is removed by the next start */
        (void)store->fs->remove_all(store->fs->self, stage);
    }
    return result;
}

/** Finishes the install of a name when one waits. MOTECH_ERR_EXISTS tells that it still waits. */
static int finish_earlier(const MoTechInstallStore *store, const char *name) {
    Record record;
    int status = record_load(store, name, &record);
    if (status == MOTECH_OK) {
        status = record.moving ? finish_install(store, name, &record) : MOTECH_OK;
        texts_free(&record.files);
        if (status != MOTECH_OK && status != MOTECH_ERR_NOT_FOUND) {
            return status == MOTECH_ERR_NOMEM ? status : MOTECH_ERR_EXISTS;
        }
        return MOTECH_OK; /* only a new install brings lost files again */
    }
    bool nothing = status == MOTECH_ERR_NOT_FOUND || status == MOTECH_ERR_FORMAT;
    return nothing ? MOTECH_OK : status;
}

/** Empties the stage of an install and makes its folder. */
static int make_stage(MoTechInstall *install) {
    const MoTechInstallStore *store = &install->store;
    int status = stage_path(store, install->name, install->stage);
    if (status == MOTECH_OK) {
        status = store->fs->remove_all(store->fs->self, install->stage);
    }
    if (status == MOTECH_OK) {
        status = make_folders(store, install->stage);
    }
    return status == MOTECH_OK ? store->fs->mkdir(store->fs->self, install->stage) : status;
}

int motech_install_begin(const MoTechInstallStore *store, const MoTechInstallEdition *edition,
                         MoTechInstall **out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    if (!store_sound(store) || !edition_sound(edition)) {
        return MOTECH_ERR_CONTRACT;
    }
    if (store->fs->kind(store->fs->self, store->root) == MOTECH_FS_MISSING) {
        return MOTECH_ERR_NOT_FOUND;
    }
    MoTechInstall *install = (MoTechInstall *)calloc(1, sizeof *install);
    if (install == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    install->store = *store;
    install->edition = edition;
    int status = name_of(edition, install->name);
    if (status == MOTECH_OK) {
        status = finish_earlier(store, install->name);
    }
    if (status == MOTECH_OK) {
        status = make_stage(install);
    }
    if (status != MOTECH_OK) {
        free(install);
        return status;
    }
    *out = install;
    return MOTECH_OK;
}

const char *motech_install_stage(const MoTechInstall *install) {
    return install->stage;
}

void motech_install_cancel(MoTechInstall *install) {
    if (install == nullptr) {
        return;
    }
    /* a stage that stays is removed by the next start */
    (void)install->store.fs->remove_all(install->store.fs->self, install->stage);
    free(install);
}

/** A folder of a stage whose names are read: its path below the stage and where they go. */
typedef struct Walk {
    const char *folder;
    Texts *paths;
} Walk;

/** Adds a name of a stage folder with its path below the stage. Fits MoTechFsNameFn. */
static int take_path(void *user, const char *name) {
    const Walk *walk = (const Walk *)user;
    char path[PATH_CAP];
    const char *slash = walk->folder[0] != '\0' ? "/" : "";
    int status = motech_text_format(path, sizeof path, "%s%s%s", walk->folder, slash, name);
    if (status != MOTECH_OK || !motech_pack_path_valid(path)) {
        return MOTECH_ERR_FORMAT;
    }
    return texts_add(walk->paths, path);
}

/** Lists one folder of a stage. Its path below the stage is empty for the stage itself. */
static int walk_folder(const MoTechInstall *install, const char *folder, Texts *paths) {
    char path[PATH_CAP];
    int status = join(path, install->stage, folder);
    if (status != MOTECH_OK) {
        return status;
    }
    path[strlen(path) - (folder[0] == '\0' ? 1 : 0)] = '\0'; /* no slash after the stage */
    Walk walk = {folder, paths};
    const MoTechFs *fs = install->store.fs;
    return fs->list(fs->self, path, take_path, &walk);
}

/** Lists every file of a stage. Folders grow the list while it is read. */
static int walk_stage(const MoTechInstall *install, Texts *files) {
    Texts paths = {0};
    const MoTechFs *fs = install->store.fs;
    int status = walk_folder(install, "", &paths);
    for (size_t i = 0; status == MOTECH_OK && i < paths.count; i++) {
        char full[PATH_CAP];
        status = join(full, install->stage, paths.items[i]);
        if (status != MOTECH_OK) {
            break;
        }
        MoTechFsKind kind = fs->kind(fs->self, full);
        if (kind == MOTECH_FS_DIR) {
            status = walk_folder(install, paths.items[i], &paths);
        } else {
            status = kind == MOTECH_FS_FILE ? texts_add(files, paths.items[i]) : MOTECH_ERR_FORMAT;
        }
    }
    texts_free(&paths);
    texts_sort(files);
    return status == MOTECH_OK && files->count == 0 ? MOTECH_ERR_FORMAT : status;
}

/** Who brought the files that a pack holds before an install. */
typedef struct Owners {
    Texts own;
    Texts others;
    bool recorded; /* the pack has records, so any other file is the player's */
} Owners;

/** Adds the files of one other edition. A record that cannot be read adds none. */
static int read_other(const MoTechInstallStore *store, const char *name, Texts *out) {
    Record record;
    int status = record_load(store, name, &record);
    if (status != MOTECH_OK) {
        return status == MOTECH_ERR_NOMEM ? status : MOTECH_OK;
    }
    for (size_t i = 0; status == MOTECH_OK && i < record.files.count; i++) {
        status = texts_add(out, record.files.items[i]);
    }
    texts_free(&record.files);
    return status;
}

/** Reads who owns what. */
static int read_owners(const MoTechInstall *install, Owners *owners) {
    Texts names = {0};
    int status = list_siblings(&install->store, install->edition, install->name, &names);
    for (size_t i = 0; status == MOTECH_OK && i < names.count; i++) {
        status = read_other(&install->store, names.items[i], &owners->others);
    }
    owners->recorded = names.count > 0;
    texts_free(&names);
    texts_sort(&owners->others);
    if (status != MOTECH_OK) {
        return status;
    }
    Record record;
    status = record_load(&install->store, install->name, &record);
    if (status == MOTECH_OK) {
        owners->own = record.files;
        owners->recorded = true;
    } else if (status == MOTECH_ERR_FORMAT) {
        owners->recorded = false; /* what a broken record owned is not known, so place it again */
    }
    bool no_record = status == MOTECH_ERR_NOT_FOUND || status == MOTECH_ERR_FORMAT;
    return no_record ? MOTECH_OK : status;
}

/** Tells whether a staged file gives way to the one the pack has. */
static bool gives_way(const MoTechInstall *install, const Owners *owners, const char *file) {
    if (texts_have(&owners->own, file)) {
        return false;
    }
    bool foreign = owners->recorded || texts_have(&owners->others, file);
    return foreign && pack_holds(&install->store, install->edition->folder, file);
}

/** Writes the files that the edition owns after the install, and counts what is placed and kept. */
static int plan_files(const MoTechInstall *install, const Texts *staged, Record *record,
                      MoTechInstallOutcome *out) {
    Owners owners = {0};
    int status = read_owners(install, &owners);
    for (size_t i = 0; status == MOTECH_OK && i < staged->count; i++) {
        if (gives_way(install, &owners, staged->items[i])) {
            out->kept++;
        } else {
            out->placed++;
            status = texts_add(&record->files, staged->items[i]);
        }
    }
    /* a file of an older version stays and keeps its owner */
    for (size_t i = 0; status == MOTECH_OK && i < owners.own.count; i++) {
        const char *file = owners.own.items[i];
        bool old = !texts_have(staged, file);
        if (old && pack_holds(&install->store, install->edition->folder, file)) {
            status = texts_add(&record->files, file);
        }
    }
    texts_sort(&record->files);
    texts_free(&owners.own);
    texts_free(&owners.others);
    return status;
}

int motech_install_commit(MoTechInstall *install, MoTechInstallOutcome *out) {
    if (install == nullptr || out == nullptr) {
        motech_install_cancel(install);
        return MOTECH_ERR_INVALID;
    }
    MoTechInstallOutcome outcome = {0};
    Record record = {.moving = true};
    Texts staged = {0};
    int status = walk_stage(install, &staged);
    if (status == MOTECH_OK) {
        status = record_head(install->edition, &record);
    }
    if (status == MOTECH_OK) {
        status = plan_files(install, &staged, &record, &outcome);
    }
    if (status == MOTECH_OK) {
        status = record_save(&install->store, install->name, &record);
    }
    if (status == MOTECH_OK) {
        outcome.pending = finish_install(&install->store, install->name, &record) != MOTECH_OK;
        *out = outcome;
        free(install);
    } else {
        motech_install_cancel(install);
    }
    texts_free(&staged);
    texts_free(&record.files);
    return status;
}

/** Finishes each install that waits and keeps in the list the names of those that still do. */
static int finish_all(const MoTechInstallStore *store, Texts *names) {
    size_t kept = 0;
    int status = MOTECH_OK;
    for (size_t i = 0; i < names->count; i++) {
        char *name = names->items[i];
        int finished = finish_earlier(store, name);
        if (finished == MOTECH_ERR_EXISTS) {
            names->items[kept++] = name;
            continue;
        }
        if (finished != MOTECH_OK && status == MOTECH_OK) {
            status = finished;
        }
        free(name);
    }
    names->count = kept;
    return status;
}

/** Removes every stage but those of the installs that wait. */
static int drop_stages(const MoTechInstallStore *store, const Texts *waiting) {
    Texts stages = {0};
    char path[PATH_CAP];
    int status = stages_path(store, path);
    if (status == MOTECH_OK) {
        status = store->fs->list(store->fs->self, path, take_name, &stages);
    }
    for (size_t i = 0; status == MOTECH_OK && i < stages.count; i++) {
        if (texts_have(waiting, stages.items[i])) {
            continue;
        }
        status = stage_path(store, stages.items[i], path);
        if (status == MOTECH_OK) {
            status = store->fs->remove_all(store->fs->self, path);
        }
    }
    texts_free(&stages);
    return status == MOTECH_ERR_NOT_FOUND ? MOTECH_OK : status;
}

int motech_install_recover(const MoTechInstallStore *store, size_t *pending) {
    if (pending == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!store_sound(store)) {
        return MOTECH_ERR_CONTRACT;
    }
    Texts names = {0};
    int status = list_records(store, &names);
    if (status == MOTECH_OK) {
        status = finish_all(store, &names);
    }
    if (status == MOTECH_OK) {
        *pending = names.count;
        status = drop_stages(store, &names);
    }
    texts_free(&names);
    return status;
}
