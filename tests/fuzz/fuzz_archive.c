#include <string.h>

#include "fuzz.h"
#include "motech/pack_archive.h"

/* The reader of a pack that is one stored ZIP archive, on any bytes. */

constexpr size_t FILE_MOST = 65536;

/* The bytes of the input behind the seam of the reader. */
typedef struct Source {
    const uint8_t *bytes;
    size_t size;
    bool overrun;
} Source;

static int source_read(void *self, uint64_t at, void *out, size_t size) {
    Source *source = (Source *)self;
    if (at > source->size || size > source->size - at) {
        source->overrun = true;
        return MOTECH_ERR_INVALID;
    }
    if (size > 0) {
        memcpy(out, source->bytes + at, size);
    }
    return MOTECH_OK;
}

/* Reads one listed file and checks its end. */
static const char *broken_content(const MoTechArchive *archive, const char *name) {
    void *data = nullptr;
    size_t size = 0;
    int status = motech_archive_read(archive, name, FILE_MOST, &data, &size);
    if (status == MOTECH_ERR_NOT_FOUND) {
        return "a listed file is found";
    }
    if (status != MOTECH_OK) {
        return nullptr;
    }
    bool ended = size <= FILE_MOST && ((const char *)data)[size] == '\0';
    motech_archive_free(data);
    return ended ? nullptr : "a file ends with a NUL byte";
}

static const char *broken_file(const MoTechArchive *archive, size_t index) {
    const char *name = motech_archive_name(archive, index);
    if (name == nullptr || !motech_archive_holds(archive, name)) {
        return "an archive holds each name it lists";
    }
    const char *before = index > 0 ? motech_archive_name(archive, index - 1) : nullptr;
    if (before != nullptr && strcmp(before, name) >= 0) {
        return "the names rise and none stands twice";
    }
    return broken_content(archive, name);
}

static const char *parse(const uint8_t *bytes, size_t size) {
    Source source = {.bytes = bytes, .size = size};
    MoTechArchiveSource seam = {.self = &source, .size = size, .read = source_read};
    MoTechArchive *archive = nullptr;
    int status = motech_archive_open(&seam, &archive);
    const char *broken = nullptr;
    if (status != MOTECH_OK && archive != nullptr) {
        broken = "a refused call leaves no archive";
    }
    size_t count = status == MOTECH_OK ? motech_archive_count(archive) : 0;
    for (size_t i = 0; broken == nullptr && i < count; i++) {
        broken = broken_file(archive, i);
    }
    if (status == MOTECH_OK) {
        (void)motech_archive_verify(archive, nullptr);
    }
    motech_archive_close(archive);
    return source.overrun ? "no read goes past the archive" : broken;
}

static const MoTechFuzzParser PARSER = {.parse = parse};
const MoTechFuzzTarget motech_fuzz_target = {.parser = &PARSER};
