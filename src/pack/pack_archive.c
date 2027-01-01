/* The reader of a stored ZIP archive. */
#include "motech/pack_archive.h"

#include <stdlib.h>
#include <string.h>

#include "crc32.h"
#include "motech/file_view.h"

/** The records of a ZIP archive: their marks, their sizes and where their fields stand. */
enum : uint32_t {
    WORD_BYTES = 4,
    BYTE_BITS = 8,
    END_MARK = 0x06054b50,
    END_BYTES = 22,
    END_DISK = 4,
    END_FILES_HERE = 8,
    END_FILES = 10,
    END_SIZE = 12,
    END_AT = 16,
    COMMENT_MOST = 0xffff,
    LIST_MARK = 0x02014b50,
    LIST_BYTES = 46,
    LIST_FLAGS = 8,
    LIST_METHOD = 10,
    LIST_CHECK = 16,
    LIST_STORED = 20,
    LIST_PLAIN = 24,
    LIST_NAME = 28,
    LIST_EXTRA = 30,
    LIST_COMMENT = 32,
    LIST_PLACE = 42,
    FILE_MARK = 0x04034b50,
    FILE_BYTES = 30,
    FILE_NAME = 26,
    FILE_EXTRA = 28,
    ENCRYPTED = 1,
    WIDE_COUNT = 0xffff,
    WIDE_WORD = 0xffffffff,
    NAME_MOST = 255,
    SLOTS_LEAST = 64,
    PROOF_BYTES = 1U << 16,
    HASH_SEED = 2166136261,
    HASH_PRIME = 16777619
};

/** One file of the directory. */
typedef struct {
    char *name;
    uint32_t place, size, check, hash;
} Entry;

/** The source of an open archive and its directory. */
struct MoTechArchive {
    MoTechArchiveSource source;
    MoTechFileView *file;  /* the file that the archive owns, or nullptr */
    const uint8_t *mapped; /* its bytes when they are mapped */
    Entry *entries;        /* in the order of their names */
    size_t count;
    char *names;     /* every name with its NUL, one block */
    uint32_t *slots; /* a hash table of places in entries plus 1, 0 for a free slot */
    size_t mask;
};

/** Where the directory of an archive lies. */
typedef struct {
    uint32_t at, size, files;
} Directory;

/** Reads two little endian bytes. */
static uint32_t half_at(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | (uint32_t)bytes[1] << BYTE_BITS;
}

/** Reads four little endian bytes. */
static uint32_t word_at(const uint8_t *bytes) {
    return half_at(bytes) | half_at(bytes + WORD_BYTES / 2) << (2 * BYTE_BITS);
}

/** Tells whether a range lies inside the archive. */
static bool inside(const MoTechArchive *archive, uint64_t at, size_t size) {
    return at <= archive->source.size && size <= archive->source.size - at;
}

/** Copies a range of the archive, which must lie inside it. */
static int copy(const MoTechArchive *archive, uint64_t at, void *out, size_t size) {
    if (!inside(archive, at, size)) {
        return MOTECH_ERR_FORMAT;
    }
    if (size == 0) {
        return MOTECH_OK;
    }
    if (archive->mapped != nullptr) {
        memcpy(out, archive->mapped + at, size);
        return MOTECH_OK;
    }
    return archive->source.read(archive->source.self, at, out, size);
}

/** Reads the end record and holds the directory to the bytes before it. */
static int parse_end(const uint8_t *end, uint64_t end_at, Directory *out) {
    const uint32_t files = half_at(end + END_FILES);
    *out =
        (Directory){.at = word_at(end + END_AT), .size = word_at(end + END_SIZE), .files = files};
    const bool split = word_at(end + END_DISK) != 0 || half_at(end + END_FILES_HERE) != files;
    const bool wide = files == WIDE_COUNT || out->at == WIDE_WORD;
    if (split || wide) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    const bool before = (uint64_t)out->at + out->size <= end_at;
    return before && (uint64_t)files * LIST_BYTES <= out->size ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Finds the end record in the tail of the archive, the last one whose comment ends the file. */
static int find_end(const uint8_t *tail, size_t size, uint64_t tail_at, Directory *out) {
    for (size_t at = size - END_BYTES + 1; at-- > 0;) {
        const size_t comment = half_at(tail + at + END_BYTES - 2);
        if (word_at(tail + at) == END_MARK && at + END_BYTES + comment == size) {
            return parse_end(tail + at, tail_at + at, out);
        }
    }
    return MOTECH_ERR_FORMAT;
}

/** Reads the tail of the archive and finds its directory. */
static int locate(const MoTechArchive *archive, Directory *out) {
    const MoTechArchiveSource *source = &archive->source;
    if (source->size < END_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint64_t most = END_BYTES + COMMENT_MOST;
    const size_t size = (size_t)(source->size < most ? source->size : most);
    uint8_t *tail = malloc(size);
    if (tail == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    int status = copy(archive, source->size - size, tail, size);
    if (status == MOTECH_OK) {
        status = find_end(tail, size, source->size - size, out);
    }
    free(tail);
    return status;
}

/** The directory while it is read, and where the next name goes. */
typedef struct {
    const uint8_t *bytes;
    size_t size, at;
    char *name;
} Cursor;

/** Checks the head of a directory entry. */
static int check_entry(const uint8_t *entry) {
    if (word_at(entry) != LIST_MARK) {
        return MOTECH_ERR_FORMAT;
    }
    const bool packed = half_at(entry + LIST_METHOD) != 0;
    const bool locked = (half_at(entry + LIST_FLAGS) & ENCRYPTED) != 0;
    if (packed || locked || word_at(entry + LIST_PLACE) == WIDE_WORD) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    const bool plain = word_at(entry + LIST_STORED) == word_at(entry + LIST_PLAIN);
    return plain ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** The FNV-1a hash of a name. */
static uint32_t name_hash(const char *name, size_t length) {
    uint32_t hash = HASH_SEED;
    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ (uint8_t)name[i]) * HASH_PRIME;
    }
    return hash;
}

/** Tells whether the part of a name from start to end is empty, "." or "..". */
static bool unsafe_part(const char *name, size_t start, size_t end) {
    const size_t length = end - start;
    if (length > 2) {
        return false;
    }
    const bool first = length == 0 || name[start] == '.';
    const bool second = length < 2 || name[start + 1] == '.';
    return first && second;
}

/** Tells whether a name stays below the folder it is taken from. */
static bool safe_name(const char *name, size_t length) {
    if (length == 0 || length > NAME_MOST) {
        return false;
    }
    size_t start = 0;
    for (size_t i = 0; i < length; i++) {
        const char c = name[i];
        if (c == '\\' || c == '\0') {
            return false;
        }
        if (c == '/') {
            if (unsafe_part(name, start, i)) {
                return false;
            }
            start = i + 1;
        }
    }
    return !unsafe_part(name, start, length);
}

/** Adds one file. A folder ends in a slash and is passed over. */
static int add_entry(MoTechArchive *archive, Cursor *c, const uint8_t *entry, size_t length) {
    memcpy(c->name, entry + LIST_BYTES, length);
    c->name[length] = 0;
    if (length > 0 && c->name[length - 1] == '/') {
        return MOTECH_OK;
    }
    if (!safe_name(c->name, length)) {
        return MOTECH_ERR_FORMAT;
    }
    archive->entries[archive->count++] = (Entry){.name = c->name,
                                                 .place = word_at(entry + LIST_PLACE),
                                                 .size = word_at(entry + LIST_PLAIN),
                                                 .check = word_at(entry + LIST_CHECK),
                                                 .hash = name_hash(c->name, length)};
    c->name += length + 1;
    return MOTECH_OK;
}

/** Reads the next entry of the directory. */
static int next_entry(MoTechArchive *archive, Cursor *c) {
    if (c->size - c->at < LIST_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *entry = c->bytes + c->at;
    const int status = check_entry(entry);
    if (status != MOTECH_OK) {
        return status;
    }
    const size_t length = half_at(entry + LIST_NAME);
    const size_t whole =
        LIST_BYTES + length + half_at(entry + LIST_EXTRA) + half_at(entry + LIST_COMMENT);
    if (whole > c->size - c->at) {
        return MOTECH_ERR_FORMAT;
    }
    c->at += whole;
    return add_entry(archive, c, entry, length);
}

/** Orders two entries by their names. */
static int by_name(const void *a, const void *b) {
    return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name);
}

/** Sorts the entries and refuses a name that stands twice. */
static int sort_entries(MoTechArchive *archive) {
    if (archive->count > 1) {
        qsort(archive->entries, archive->count, sizeof *archive->entries, by_name);
    }
    for (size_t i = 1; i < archive->count; i++) {
        if (by_name(&archive->entries[i - 1], &archive->entries[i]) == 0) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return MOTECH_OK;
}

/** Builds the hash table, at most half full. */
static int hash_entries(MoTechArchive *archive) {
    size_t slots = SLOTS_LEAST;
    while (slots < archive->count * 2) {
        slots *= 2;
    }
    archive->slots = calloc(slots, sizeof *archive->slots);
    if (archive->slots == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    archive->mask = slots - 1;
    for (size_t i = 0; i < archive->count; i++) {
        size_t at = archive->entries[i].hash & archive->mask;
        while (archive->slots[at] != 0) {
            at = (at + 1) & archive->mask;
        }
        archive->slots[at] = (uint32_t)(i + 1);
    }
    return MOTECH_OK;
}

/** Reads every entry of the directory bytes. */
static int parse_directory(MoTechArchive *archive, const uint8_t *bytes, const Directory *from) {
    /* Each entry has more bytes beside its name than the NUL that is added here. */
    archive->names = malloc((size_t)from->size + 1);
    archive->entries = calloc((size_t)from->files + 1, sizeof *archive->entries);
    if (archive->names == nullptr || archive->entries == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    archive->count = 0;
    Cursor cursor = {.bytes = bytes, .size = from->size, .name = archive->names};
    for (uint32_t i = 0; i < from->files; i++) {
        const int status = next_entry(archive, &cursor);
        if (status != MOTECH_OK) {
            return status;
        }
    }
    const int status = sort_entries(archive);
    return status == MOTECH_OK ? hash_entries(archive) : status;
}

/** Reads the directory of an archive. */
static int read_directory(MoTechArchive *archive) {
    Directory from = {0};
    int status = locate(archive, &from);
    if (status != MOTECH_OK) {
        return status;
    }
    uint8_t *bytes = malloc((size_t)from.size + 1);
    if (bytes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    status = copy(archive, from.at, bytes, from.size);
    if (status == MOTECH_OK) {
        status = parse_directory(archive, bytes, &from);
    }
    free(bytes);
    return status;
}

/** Reads the directory of a new archive and hands it out, or closes it. */
static int finish_open(MoTechArchive *archive, MoTechArchive **out) {
    const int status = read_directory(archive);
    if (status == MOTECH_OK) {
        *out = archive;
    } else {
        motech_archive_close(archive);
    }
    return status;
}

int motech_archive_open(const MoTechArchiveSource *source, MoTechArchive **out) {
    if (source == nullptr || out == nullptr || source->read == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechArchive *archive = calloc(1, sizeof *archive);
    if (archive == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    archive->source = *source;
    return finish_open(archive, out);
}

/** The source of a file that is not mapped. */
static int read_file_range(void *self, uint64_t at, void *out, size_t size) {
    return motech_file_view_read(self, at, out, size);
}

int motech_archive_open_file(const char *path, bool map, MoTechArchive **out) {
    if (path == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechArchive *archive = calloc(1, sizeof *archive);
    if (archive == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const int status = motech_file_view_open(path, map, &archive->file);
    if (status != MOTECH_OK) {
        free(archive);
        return status;
    }
    archive->source = (MoTechArchiveSource){.self = archive->file,
                                            .size = motech_file_view_size(archive->file),
                                            .read = read_file_range};
    archive->mapped = motech_file_view_bytes(archive->file);
    return finish_open(archive, out);
}

void motech_archive_close(MoTechArchive *archive) {
    if (archive != nullptr) {
        motech_file_view_close(archive->file);
        free(archive->slots);
        free(archive->entries);
        free(archive->names);
        free(archive);
    }
}

size_t motech_archive_count(const MoTechArchive *archive) {
    return archive->count;
}

const char *motech_archive_name(const MoTechArchive *archive, size_t index) {
    return index < archive->count ? archive->entries[index].name : nullptr;
}

/** Finds the entry whose name is the first length bytes of a path. */
static const Entry *find(const MoTechArchive *archive, const char *path, size_t length) {
    const uint32_t hash = name_hash(path, length);
    size_t at = hash & archive->mask;
    for (; archive->slots[at] != 0; at = (at + 1) & archive->mask) {
        const Entry *entry = &archive->entries[archive->slots[at] - 1];
        const bool hashed = entry->hash == hash;
        if (hashed && strncmp(entry->name, path, length) == 0 && entry->name[length] == 0) {
            return entry;
        }
    }
    return nullptr;
}

bool motech_archive_holds(const MoTechArchive *archive, const char *path) {
    return find(archive, path, strlen(path)) != nullptr;
}

/** Finds the first file below a folder in the order of the names, or where it would stand. */
static size_t first_below(const MoTechArchive *archive, const char *dir, size_t length) {
    size_t low = 0;
    size_t high = archive->count;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        const char *name = archive->entries[middle].name;
        int order = strncmp(name, dir, length);
        if (order == 0) {
            order = (uint8_t)name[length] < '/' ? -1 : 1;
        }
        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

/** Tells whether the file at an index lies below a folder, where "" holds every file. */
static bool below(const MoTechArchive *archive, size_t index, const char *dir, size_t length) {
    if (index >= archive->count) {
        return false;
    }
    if (length == 0) {
        return true;
    }
    const char *name = archive->entries[index].name;
    return strncmp(name, dir, length) == 0 && name[length] == '/';
}

bool motech_archive_holds_dir(const MoTechArchive *archive, const char *dir) {
    const size_t length = strlen(dir);
    return length == 0 || below(archive, first_below(archive, dir, length), dir, length);
}

/** One listing: the child that was given last and where each child starts in a name. */
typedef struct {
    size_t skip;
    char last[NAME_MOST + 1];
    MoTechFsNameFn fn;
    void *user;
} Listing;

/** Gives the child of one file, unless it was given. A file comes before a folder of its name. */
static int give_child(const MoTechArchive *archive, Listing *list, const char *name) {
    const char *rest = name + list->skip;
    const size_t length = strcspn(rest, "/");
    if (strncmp(list->last, rest, length) == 0 && list->last[length] == 0) {
        return MOTECH_OK;
    }
    if (rest[length] == '/' && find(archive, name, list->skip + length) != nullptr) {
        return MOTECH_OK;
    }
    memcpy(list->last, rest, length);
    list->last[length] = 0;
    return list->fn(list->user, list->last);
}

int motech_archive_list(const MoTechArchive *archive, const char *dir, MoTechFsNameFn fn,
                        void *user) {
    if (archive == nullptr || dir == nullptr || fn == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const size_t length = strlen(dir);
    Listing list = {.skip = length > 0 ? length + 1 : 0, .fn = fn, .user = user};
    size_t index = length > 0 ? first_below(archive, dir, length) : 0;
    int status = MOTECH_OK;
    for (; status == MOTECH_OK && below(archive, index, dir, length); index++) {
        status = give_child(archive, &list, archive->entries[index].name);
    }
    return status;
}

/** Finds where the content of an entry starts, past its own head, and holds it to the archive. */
static int content_place(const MoTechArchive *archive, const Entry *entry, uint64_t *out) {
    uint8_t head[FILE_BYTES];
    const int status = copy(archive, entry->place, head, sizeof head);
    if (status != MOTECH_OK) {
        return status;
    }
    if (word_at(head) != FILE_MARK) {
        return MOTECH_ERR_FORMAT;
    }
    *out = (uint64_t)entry->place + FILE_BYTES + half_at(head + FILE_NAME) +
           half_at(head + FILE_EXTRA);
    return inside(archive, *out, entry->size) ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Writes a new buffer with the content of an entry and one NUL byte after it. */
static int load(const MoTechArchive *archive, const Entry *entry, uint8_t **out) {
    uint64_t at = 0;
    int status = content_place(archive, entry, &at);
    if (status != MOTECH_OK) {
        return status;
    }
    uint8_t *bytes = malloc((size_t)entry->size + 1);
    if (bytes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    status = copy(archive, at, bytes, entry->size);
    if (status != MOTECH_OK) {
        free(bytes);
        return status;
    }
    bytes[entry->size] = 0;
    *out = bytes;
    return MOTECH_OK;
}

/** One read: the file, the most bytes the caller takes and whether its checksum is tested. */
typedef struct {
    const char *path;
    size_t most;
    bool check;
} Wanted;

/** Hands out the content of a file, or leaves data and size as they were. */
static int read_wanted(const MoTechArchive *archive, const Wanted *wanted, void **data,
                       size_t *size) {
    const bool asked = archive != nullptr && wanted->path != nullptr;
    if (!asked || data == nullptr || size == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const Entry *entry = find(archive, wanted->path, strlen(wanted->path));
    if (entry == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (entry->size > wanted->most) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *bytes = nullptr;
    const int status = load(archive, entry, &bytes);
    if (status != MOTECH_OK) {
        return status;
    }
    if (wanted->check && motech_crc32(0, bytes, entry->size) != entry->check) {
        free(bytes);
        return MOTECH_ERR_FORMAT;
    }
    *data = bytes;
    *size = entry->size;
    return MOTECH_OK;
}

int motech_archive_read(const MoTechArchive *archive, const char *path, size_t most, void **data,
                        size_t *size) {
    const Wanted wanted = {.path = path, .most = most, .check = true};
    return read_wanted(archive, &wanted, data, size);
}

int motech_archive_read_unchecked(const MoTechArchive *archive, const char *path, size_t most,
                                  void **data, size_t *size) {
    const Wanted wanted = {.path = path, .most = most, .check = false};
    return read_wanted(archive, &wanted, data, size);
}

/** Sums a file that is not mapped, part by part through a scratch buffer. */
static int sum_parts(const MoTechArchive *archive, uint64_t at, uint32_t size, uint8_t *scratch,
                     uint32_t *sum) {
    for (uint32_t done = 0; done < size;) {
        const uint32_t part = size - done < PROOF_BYTES ? size - done : PROOF_BYTES;
        const int status = copy(archive, at + done, scratch, part);
        if (status != MOTECH_OK) {
            return status;
        }
        *sum = motech_crc32(*sum, scratch, part);
        done += part;
    }
    return MOTECH_OK;
}

/** Checks the head, the bounds and the checksum of one file. */
static int prove_entry(const MoTechArchive *archive, const Entry *entry, uint8_t *scratch) {
    uint64_t at = 0;
    int status = content_place(archive, entry, &at);
    if (status != MOTECH_OK) {
        return status;
    }
    uint32_t sum = 0;
    if (archive->mapped != nullptr) {
        sum = motech_crc32(sum, archive->mapped + at, entry->size);
    } else {
        status = sum_parts(archive, at, entry->size, scratch, &sum);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    return sum == entry->check ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_archive_verify(const MoTechArchive *archive, const char **bad) {
    if (bad != nullptr) {
        *bad = nullptr;
    }
    if (archive == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t *scratch = malloc(PROOF_BYTES);
    if (scratch == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    int status = MOTECH_OK;
    for (size_t i = 0; status == MOTECH_OK && i < archive->count; i++) {
        status = prove_entry(archive, &archive->entries[i], scratch);
        if (status != MOTECH_OK && bad != nullptr) {
            *bad = archive->entries[i].name;
        }
    }
    free(scratch);
    return status;
}

void motech_archive_free(void *data) {
    free(data);
}
