/* The reader of a stored ZIP archive. */
#include "motech/pack_archive.h"

#include <stdlib.h>
#include <string.h>

#include "motech/pack.h"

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
    CHECK_POLYNOMIAL = 0xedb88320
};

/** One file of the directory. */
typedef struct {
    char *name;
    uint32_t place, size, check;
} Entry;

/** The source of an open archive and its directory. */
struct MoTechArchive {
    MoTechArchiveSource source;
    Entry *entries;
    size_t count;
    char *names; /* every name with its NUL, one block */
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

/** Copies a range of the archive, which must lie inside it. */
static int copy(const MoTechArchiveSource *source, uint64_t at, void *out, size_t size) {
    if (at > source->size || size > source->size - at) {
        return MOTECH_ERR_FORMAT;
    }
    return size == 0 ? MOTECH_OK : source->read(source->self, at, out, size);
}

/** The CRC-32 of a ZIP archive. */
static uint32_t checksum(const uint8_t *bytes, size_t size) {
    uint32_t sum = UINT32_MAX;
    for (size_t i = 0; i < size; i++) {
        sum ^= bytes[i];
        for (uint32_t bit = 0; bit < BYTE_BITS; bit++) {
            const uint32_t mask = 0u - (sum & 1u);
            sum = (sum >> 1u) ^ (CHECK_POLYNOMIAL & mask);
        }
    }
    return ~sum;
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
    const bool inside = (uint64_t)out->at + out->size <= end_at;
    return inside && (uint64_t)files * LIST_BYTES <= out->size ? MOTECH_OK : MOTECH_ERR_FORMAT;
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
static int locate(const MoTechArchiveSource *source, Directory *out) {
    if (source->size < END_BYTES) {
        return MOTECH_ERR_FORMAT;
    }
    const uint64_t most = END_BYTES + COMMENT_MOST;
    const size_t size = (size_t)(source->size < most ? source->size : most);
    uint8_t *tail = malloc(size);
    if (tail == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    int status = copy(source, source->size - size, tail, size);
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

/** Adds one file. A folder ends in a slash and is passed over. */
static int add_entry(MoTechArchive *archive, Cursor *c, const uint8_t *entry, size_t length) {
    memcpy(c->name, entry + LIST_BYTES, length);
    c->name[length] = 0;
    if (length > 0 && c->name[length - 1] == '/') {
        return MOTECH_OK;
    }
    if (strlen(c->name) != length || !motech_pack_path_valid(c->name)) {
        return MOTECH_ERR_FORMAT;
    }
    archive->entries[archive->count++] = (Entry){.name = c->name,
                                                 .place = word_at(entry + LIST_PLACE),
                                                 .size = word_at(entry + LIST_PLAIN),
                                                 .check = word_at(entry + LIST_CHECK)};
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
    return sort_entries(archive);
}

/** Reads the directory of an archive. */
static int read_directory(MoTechArchive *archive) {
    Directory from = {0};
    int status = locate(&archive->source, &from);
    if (status != MOTECH_OK) {
        return status;
    }
    uint8_t *bytes = malloc((size_t)from.size + 1);
    if (bytes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    status = copy(&archive->source, from.at, bytes, from.size);
    if (status == MOTECH_OK) {
        status = parse_directory(archive, bytes, &from);
    }
    free(bytes);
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
    const int status = read_directory(archive);
    if (status == MOTECH_OK) {
        *out = archive;
    } else {
        motech_archive_close(archive);
    }
    return status;
}

void motech_archive_close(MoTechArchive *archive) {
    if (archive != nullptr) {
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

/** Finds the entry of a path. */
static const Entry *find(const MoTechArchive *archive, const char *path) {
    size_t low = 0;
    size_t high = archive->count;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        const int order = strcmp(path, archive->entries[middle].name);
        if (order == 0) {
            return &archive->entries[middle];
        }
        if (order < 0) {
            high = middle;
        } else {
            low = middle + 1;
        }
    }
    return nullptr;
}

bool motech_archive_holds(const MoTechArchive *archive, const char *path) {
    return find(archive, path) != nullptr;
}

/** Finds where the content of an entry starts, past its own head. */
static int content_place(const MoTechArchive *archive, const Entry *entry, uint64_t *out) {
    uint8_t head[FILE_BYTES];
    const int status = copy(&archive->source, entry->place, head, sizeof head);
    if (status != MOTECH_OK) {
        return status;
    }
    if (word_at(head) != FILE_MARK) {
        return MOTECH_ERR_FORMAT;
    }
    *out = (uint64_t)entry->place + FILE_BYTES + half_at(head + FILE_NAME) +
           half_at(head + FILE_EXTRA);
    return MOTECH_OK;
}

/** Fills a buffer with the content of an entry and checks it. */
static int read_content(const MoTechArchive *archive, const Entry *entry, uint8_t *out) {
    uint64_t at = 0;
    int status = content_place(archive, entry, &at);
    if (status == MOTECH_OK) {
        status = copy(&archive->source, at, out, entry->size);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    return checksum(out, entry->size) == entry->check ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_archive_read(const MoTechArchive *archive, const char *path, size_t most, void **data,
                        size_t *size) {
    const bool asked = archive != nullptr && path != nullptr;
    if (!asked || data == nullptr || size == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const Entry *entry = find(archive, path);
    if (entry == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (entry->size > most) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *bytes = malloc((size_t)entry->size + 1);
    if (bytes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    const int status = read_content(archive, entry, bytes);
    if (status != MOTECH_OK) {
        free(bytes);
        return status;
    }
    bytes[entry->size] = 0;
    *data = bytes;
    *size = entry->size;
    return MOTECH_OK;
}

void motech_archive_free(void *data) {
    free(data);
}
