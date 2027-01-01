#include "motech/pack_archive.h"
#include "motech/pack_audit.h"

#include "check.h"
#include "motech/file_view.h"

/* An archive that the test builds in memory, byte by byte. */
enum { ROOM = 2048, LIST_BYTES = 46, NOWHERE = -1 };

typedef struct {
    uint8_t bytes[ROOM];
    size_t size;
    int fail_at; /* the read that fails, NOWHERE for none */
    int reads;
} Image;

/* One file that goes into the archive. */
typedef struct {
    const char *name, *text;
    uint32_t check;
} File;

/* The checksums are those that zlib gives for the texts. */
static const File FILES[] = {
    {"data/fixture/pack.json", "{}", 0xa3a6bf43u},
    {"audio/fixture/hey.wav", "123456789", 0xcbf43926u},
};

static void put(Image *image, uint32_t value, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i++) {
        image->bytes[image->size++] = (uint8_t)(value >> (8 * i));
    }
}

static void put_text(Image *image, const char *text) {
    memcpy(image->bytes + image->size, text, strlen(text));
    image->size += strlen(text);
}

/* Writes the fields that both heads of a file share, from its flags to the length of its extra. */
static void put_facts(Image *image, const File *file) {
    const uint32_t size = (uint32_t)strlen(file->text);
    put(image, 0, 2);
    put(image, 0, 2);
    put(image, 0, 4);
    put(image, file->check, 4);
    put(image, size, 4);
    put(image, size, 4);
    put(image, (uint32_t)strlen(file->name), 2);
    put(image, 0, 2);
}

/* Builds an archive of some files and answers where its directory starts. */
static size_t build(Image *image, const File *files, size_t count) {
    uint32_t places[8] = {0};
    *image = (Image){.fail_at = NOWHERE};
    for (size_t i = 0; i < count; i++) {
        places[i] = (uint32_t)image->size;
        put(image, 0x04034b50u, 4);
        put(image, 20, 2);
        put_facts(image, &files[i]);
        put_text(image, files[i].name);
        put_text(image, files[i].text);
    }
    const size_t list = image->size;
    for (size_t i = 0; i < count; i++) {
        put(image, 0x02014b50u, 4);
        put(image, 20, 2);
        put(image, 20, 2);
        put_facts(image, &files[i]);
        put(image, 0, 2);
        put(image, 0, 2);
        put(image, 0, 2);
        put(image, 0, 4);
        put(image, places[i], 4);
        put_text(image, files[i].name);
    }
    const uint32_t size = (uint32_t)(image->size - list);
    put(image, 0x06054b50u, 4);
    put(image, 0, 4);
    put(image, (uint32_t)count, 2);
    put(image, (uint32_t)count, 2);
    put(image, size, 4);
    put(image, (uint32_t)list, 4);
    put(image, 0, 2);
    return list;
}

static int read_image(void *self, uint64_t at, void *out, size_t size) {
    Image *image = self;
    CHECK(at + size <= image->size);
    if (image->reads++ == image->fail_at) {
        return MOTECH_ERR_IO;
    }
    memcpy(out, image->bytes + at, size);
    return MOTECH_OK;
}

static int open_image(Image *image, MoTechArchive **out) {
    const MoTechArchiveSource source = {image, image->size, read_image};
    return motech_archive_open(&source, out);
}

static void test_reads_files(void) {
    Image image;
    MoTechArchive *archive = nullptr;
    build(&image, FILES, 2);
    CHECK_EQ(open_image(&image, &archive), MOTECH_OK);
    CHECK_EQ(motech_archive_count(archive), 2u);
    CHECK_STR(motech_archive_name(archive, 0), "audio/fixture/hey.wav");
    CHECK_STR(motech_archive_name(archive, 1), "data/fixture/pack.json");
    CHECK(motech_archive_name(archive, 2) == nullptr);
    CHECK(motech_archive_holds(archive, "data/fixture/pack.json"));
    CHECK(!motech_archive_holds(archive, "data/fixture/PACK.json"));
    void *data = nullptr;
    size_t size = 0;
    CHECK_EQ(motech_archive_read(archive, "audio/fixture/hey.wav", 9, &data, &size), MOTECH_OK);
    CHECK_EQ(size, 9u);
    CHECK_STR(data, "123456789");
    motech_archive_free(data);
    CHECK_EQ(motech_archive_read(archive, "audio/fixture/hey.wav", 8, &data, &size),
             MOTECH_ERR_FULL);
    CHECK_EQ(motech_archive_read(archive, "audio/fixture/no.wav", 8, &data, &size),
             MOTECH_ERR_NOT_FOUND);
    motech_archive_close(archive);
    motech_archive_close(nullptr);
}

static void test_audits_a_file(void) {
    Image image;
    MoTechArchive *archive = nullptr;
    build(&image, FILES, 2);
    CHECK_EQ(open_image(&image, &archive), MOTECH_OK);
    image.fail_at = image.reads; /* the audit asks the directory and reads no content */
    CHECK_EQ(motech_pack_check_archive(archive, FILES[0].name), MOTECH_OK);
    CHECK_EQ(motech_pack_check_archive(archive, "data/fixture/no.json"), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(image.reads, image.fail_at);
    CHECK_EQ(motech_pack_check_archive(nullptr, FILES[0].name), MOTECH_ERR_INVALID);
    motech_archive_close(archive);
}

static void test_empty(void) {
    Image image;
    MoTechArchive *archive = nullptr;
    build(&image, FILES, 0);
    CHECK_EQ(open_image(&image, &archive), MOTECH_OK);
    CHECK_EQ(motech_archive_count(archive), 0u);
    motech_archive_close(archive);
}

static void test_broken_content(void) {
    Image image;
    MoTechArchive *archive = nullptr;
    void *data = nullptr;
    size_t size = 0;
    const size_t list = build(&image, FILES, 2);
    image.bytes[list - 1] ^= 1u; /* the last byte of the second file */
    CHECK_EQ(open_image(&image, &archive), MOTECH_OK);
    CHECK_EQ(motech_archive_read(archive, FILES[1].name, 99, &data, &size), MOTECH_ERR_FORMAT);
    CHECK(data == nullptr);
    motech_archive_close(archive);
}

static void test_refused_directories(void) {
    /* A place in the first directory entry or, from the end, in the end record, and its new byte.
     */
    static const struct {
        int entry, end;
        uint8_t value;
        int status;
    } cases[] = {
        {0, NOWHERE, 'X', MOTECH_ERR_FORMAT},           /* the mark */
        {8, NOWHERE, 1, MOTECH_ERR_UNSUPPORTED},        /* encrypted */
        {10, NOWHERE, 8, MOTECH_ERR_UNSUPPORTED},       /* compressed */
        {20, NOWHERE, 9, MOTECH_ERR_FORMAT},            /* two sizes that differ */
        {28, NOWHERE, 200, MOTECH_ERR_FORMAT},          /* a name past the directory */
        {LIST_BYTES, NOWHERE, '\\', MOTECH_ERR_FORMAT}, /* a backslash */
        {LIST_BYTES, NOWHERE, 0, MOTECH_ERR_FORMAT},    /* a NUL byte in a name */
        {LIST_BYTES, NOWHERE, '/', MOTECH_ERR_FORMAT},  /* a rooted name */
        {NOWHERE, 4, 1, MOTECH_ERR_UNSUPPORTED},        /* a split archive */
        {NOWHERE, 0, 'X', MOTECH_ERR_FORMAT},           /* no end record */
        {NOWHERE, 17, 200, MOTECH_ERR_FORMAT},          /* a directory past the file */
        {NOWHERE, 20, 1, MOTECH_ERR_FORMAT},            /* a comment that is not there */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        Image image;
        MoTechArchive *archive = nullptr;
        const size_t list = build(&image, FILES, 2);
        const size_t at = cases[i].entry != NOWHERE ? list + (size_t)cases[i].entry
                                                    : image.size - 22 + (size_t)cases[i].end;
        image.bytes[at] = cases[i].value;
        CHECK_EQ(open_image(&image, &archive), cases[i].status);
        CHECK(archive == nullptr);
    }
}

static void test_refused_archives(void) {
    static const File twice[] = {{"data/a.json", "{}", 0xa3a6bf43u},
                                 {"data/a.json", "{}", 0xa3a6bf43u}};
    Image image;
    MoTechArchive *archive = nullptr;
    build(&image, twice, 2);
    CHECK_EQ(open_image(&image, &archive), MOTECH_ERR_FORMAT);
    image.size = 10;
    CHECK_EQ(open_image(&image, &archive), MOTECH_ERR_FORMAT);
    for (int read = 0; read < 2; read++) {
        build(&image, FILES, 2);
        image.fail_at = read;
        CHECK_EQ(open_image(&image, &archive), MOTECH_ERR_IO);
    }
    CHECK_EQ(motech_archive_open(nullptr, &archive), MOTECH_ERR_INVALID);
    CHECK(archive == nullptr);
}

/* Names that sort between the file "a" and the folder "a/", and a folder with two files. */
static const File TREE[] = {
    {"a", "{}", 0xa3a6bf43u},         {"a-b", "{}", 0xa3a6bf43u},
    {"a/in", "{}", 0xa3a6bf43u},      {"dir/One Two", "{}", 0xa3a6bf43u},
    {"dir/sub/x", "{}", 0xa3a6bf43u}, {"dir/sub/y", "{}", 0xa3a6bf43u},
};

typedef struct {
    char text[128];
    int stop;
} Names;

static int take(void *self, const char *name) {
    Names *names = self;
    (void)strcat(names->text, name);
    (void)strcat(names->text, ";");
    return names->stop;
}

static void test_lists_folders(void) {
    Image image;
    MoTechArchive *archive = nullptr;
    build(&image, TREE, 6);
    CHECK_EQ(open_image(&image, &archive), MOTECH_OK);
    Names root = {0};
    Names dir = {0};
    Names none = {0};
    Names first = {.stop = 7};
    CHECK_EQ(motech_archive_list(archive, "", take, &root), MOTECH_OK);
    CHECK_STR(root.text, "a;a-b;dir;");
    CHECK_EQ(motech_archive_list(archive, "dir", take, &dir), MOTECH_OK);
    CHECK_STR(dir.text, "One Two;sub;");
    CHECK_EQ(motech_archive_list(archive, "di", take, &none), MOTECH_OK);
    CHECK_STR(none.text, "");
    CHECK_EQ(motech_archive_list(archive, "", take, &first), 7);
    CHECK_STR(first.text, "a;");
    CHECK_EQ(motech_archive_list(archive, nullptr, take, &none), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_archive_list(archive, "", nullptr, &none), MOTECH_ERR_INVALID);
    CHECK(motech_archive_holds_dir(archive, ""));
    CHECK(motech_archive_holds_dir(archive, "a"));
    CHECK(motech_archive_holds_dir(archive, "dir/sub"));
    CHECK(!motech_archive_holds_dir(archive, "di"));
    CHECK(!motech_archive_holds_dir(archive, "a-b"));
    motech_archive_close(archive);
}

static void test_verify_and_unchecked(void) {
    Image image;
    MoTechArchive *archive = nullptr;
    const char *bad = "";
    void *data = nullptr;
    size_t size = 0;
    const size_t list = build(&image, FILES, 2);
    CHECK_EQ(open_image(&image, &archive), MOTECH_OK);
    CHECK_EQ(motech_archive_verify(archive, &bad), MOTECH_OK);
    CHECK(bad == nullptr);
    image.fail_at = image.reads + 1; /* the content of the first file */
    CHECK_EQ(motech_archive_verify(archive, &bad), MOTECH_ERR_IO);
    image.fail_at = NOWHERE;
    image.bytes[list - 1] ^= 1u;
    CHECK_EQ(motech_archive_verify(archive, &bad), MOTECH_ERR_FORMAT);
    CHECK_STR(bad, FILES[1].name);
    CHECK_EQ(motech_archive_verify(archive, nullptr), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_archive_read_unchecked(archive, FILES[1].name, 99, &data, &size), MOTECH_OK);
    CHECK_EQ(size, 9u);
    motech_archive_free(data);
    CHECK_EQ(motech_archive_verify(nullptr, &bad), MOTECH_ERR_INVALID);
    motech_archive_close(archive);
}

/* The same archive from a file of the disk, mapped and read. */
static void test_opens_files(void) {
    static const char path[] = "test_pack_archive.zip";
    Image image;
    build(&image, FILES, 2);
    CHECK_EQ(motech_fs_host()->write(nullptr, path, image.bytes, image.size), MOTECH_OK);
    for (int map = 0; map < 2; map++) {
        MoTechArchive *archive = nullptr;
        void *data = nullptr;
        size_t size = 0;
        CHECK_EQ(motech_archive_open_file(path, map != 0, &archive), MOTECH_OK);
        CHECK_EQ(motech_archive_read(archive, FILES[1].name, 9, &data, &size), MOTECH_OK);
        CHECK_STR(data, "123456789");
        CHECK_EQ(motech_archive_verify(archive, nullptr), MOTECH_OK);
        motech_archive_free(data);
        motech_archive_close(archive);
    }
    MoTechFileView *view = nullptr;
    uint8_t byte[2] = {0};
    CHECK_EQ(motech_file_view_open(path, false, &view), MOTECH_OK);
    CHECK_EQ(motech_file_view_size(view), image.size);
    CHECK(motech_file_view_bytes(view) == nullptr);
    CHECK_EQ(motech_file_view_read(view, image.size - 1, byte, 2), MOTECH_ERR_INVALID);
    motech_file_view_close(view);
    motech_file_view_close(nullptr);
    CHECK_EQ(motech_fs_host()->remove_all(nullptr, path), MOTECH_OK);
    MoTechArchive *archive = nullptr;
    CHECK_EQ(motech_archive_open_file(path, true, &archive), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_archive_open_file(".", true, &archive), MOTECH_ERR_IO);
    CHECK_EQ(motech_archive_open_file(nullptr, true, &archive), MOTECH_ERR_INVALID);
    CHECK(archive == nullptr);
}

int main(void) {
    test_begin();
    test_reads_files();
    test_audits_a_file();
    test_empty();
    test_broken_content();
    test_refused_directories();
    test_refused_archives();
    test_lists_folders();
    test_verify_and_unchecked();
    test_opens_files();
    return test_finish();
}
