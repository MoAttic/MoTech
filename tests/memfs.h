#ifndef MOTECH_TEST_MEMFS_H
#define MOTECH_TEST_MEMFS_H

#include "check.h"
#include "motech/fs.h"

/* An in memory MoTechFs for unit tests. No test reads or writes the real disk. */
constexpr size_t MEMFS_ENTRIES = 128;
constexpr size_t MEMFS_PATH = 256;

typedef struct MemEntry {
    char path[MEMFS_PATH];
    unsigned char *data;
    size_t size;
    bool dir;
} MemEntry;

typedef struct MemFs {
    MoTechFs api;
    MemEntry entries[MEMFS_ENTRIES];
    size_t count;
    int writes;
    int fail_writes; /* when nonzero, every write fails with MOTECH_ERR_IO */
    int full_from;   /* the write from which on the disk is full, 0 for never */
    int moves;
    int stuck_from; /* the move from which on every one fails with MOTECH_ERR_IO, 0 for never */
} MemFs;

static inline MemEntry *memfs_find(MemFs *m, const char *path) {
    for (size_t i = 0; i < m->count; i++) {
        if (strcmp(m->entries[i].path, path) == 0) {
            return &m->entries[i];
        }
    }
    return nullptr;
}

static inline bool memfs_has_child(const MemFs *m, const char *path) {
    size_t n = strlen(path);
    for (size_t i = 0; i < m->count; i++) {
        const char *p = m->entries[i].path;
        if (strncmp(p, path, n) == 0 && p[n] == '/') {
            return true;
        }
    }
    return false;
}

static inline MoTechFsKind memfs_kind(void *self, const char *path) {
    MemFs *m = (MemFs *)self;
    const MemEntry *e = memfs_find(m, path);
    if (e != nullptr) {
        return e->dir ? MOTECH_FS_DIR : MOTECH_FS_FILE;
    }
    return memfs_has_child(m, path) ? MOTECH_FS_DIR : MOTECH_FS_MISSING;
}

/* The parent folder of `path` must exist, a path without a parent always qualifies. */
static inline bool memfs_parent_ok(MemFs *m, const char *path) {
    char parent[MEMFS_PATH];
    test_format(parent, sizeof(parent), "%s", path);
    char *slash = strrchr(parent, '/');
    if (slash == nullptr || slash == parent) {
        return true;
    }
    *slash = 0;
    return memfs_kind(m, parent) == MOTECH_FS_DIR;
}

static inline int memfs_put(MemFs *m, const char *path, const void *data, size_t size, bool dir) {
    if (strlen(path) >= MEMFS_PATH || !memfs_parent_ok(m, path)) {
        return MOTECH_ERR_IO;
    }
    MemEntry *e = memfs_find(m, path);
    if (e == nullptr) {
        if (m->count == MEMFS_ENTRIES) {
            return MOTECH_ERR_FULL;
        }
        e = &m->entries[m->count++];
        memset(e, 0, sizeof(*e));
        test_format(e->path, sizeof(e->path), "%s", path);
    }
    free(e->data);
    e->data = nullptr;
    e->size = size;
    e->dir = dir;
    if (!dir) {
        e->data = (unsigned char *)malloc(size + 1);
        if (e->data == nullptr) {
            return MOTECH_ERR_NOMEM;
        }
        if (size > 0) {
            memcpy(e->data, data, size);
        }
        e->data[size] = 0;
    }
    return MOTECH_OK;
}

static inline int memfs_read(void *self, const char *path, size_t max, void **data, size_t *size) {
    MemFs *m = (MemFs *)self;
    const MemEntry *e = memfs_find(m, path);
    if (e == nullptr || e->dir) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (e->size > max) {
        return MOTECH_ERR_FORMAT;
    }
    unsigned char *copy = (unsigned char *)malloc(e->size + 1);
    if (copy == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(copy, e->data, e->size + 1);
    *data = copy;
    *size = e->size;
    return MOTECH_OK;
}

static inline int memfs_write(void *self, const char *path, const void *data, size_t size) {
    MemFs *m = (MemFs *)self;
    m->writes++;
    if (m->fail_writes != 0) {
        return MOTECH_ERR_IO;
    }
    if (m->full_from != 0 && m->writes >= m->full_from) {
        return MOTECH_ERR_FULL;
    }
    return memfs_put(m, path, data, size, false);
}

static inline int memfs_mkdir(void *self, const char *path) {
    MemFs *m = (MemFs *)self;
    if (memfs_kind(m, path) == MOTECH_FS_DIR) {
        return MOTECH_OK;
    }
    return memfs_put(m, path, nullptr, 0, true);
}

/* The first path segment of `rest`, copied to `out`. */
static inline void memfs_segment(const char *rest, char *out, size_t cap) {
    size_t n = strcspn(rest, "/");
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(out, rest, n);
    out[n] = 0;
}

static inline int memfs_list(void *self, const char *dir, MoTechFsNameFn fn, void *user) {
    MemFs *m = (MemFs *)self;
    if (memfs_kind(m, dir) != MOTECH_FS_DIR) {
        return MOTECH_ERR_NOT_FOUND;
    }
    size_t n = strlen(dir);
    for (size_t i = 0; i < m->count; i++) {
        const char *p = m->entries[i].path;
        if (strncmp(p, dir, n) != 0 || p[n] != '/') {
            continue;
        }
        char name[MEMFS_PATH];
        memfs_segment(p + n + 1, name, sizeof(name));
        bool seen = false;
        for (size_t j = 0; j < i && !seen; j++) {
            const char *q = m->entries[j].path;
            char other[MEMFS_PATH];
            if (strncmp(q, dir, n) == 0 && q[n] == '/') {
                memfs_segment(q + n + 1, other, sizeof(other));
                seen = strcmp(name, other) == 0;
            }
        }
        if (!seen) {
            int rc = fn(user, name);
            if (rc != MOTECH_OK) {
                return rc;
            }
        }
    }
    return MOTECH_OK;
}

static inline int memfs_remove_all(void *self, const char *path) {
    MemFs *m = (MemFs *)self;
    size_t n = strlen(path);
    size_t kept = 0;
    for (size_t i = 0; i < m->count; i++) {
        MemEntry *e = &m->entries[i];
        bool gone =
            strcmp(e->path, path) == 0 || (strncmp(e->path, path, n) == 0 && e->path[n] == '/');
        if (gone) {
            free(e->data);
        } else {
            m->entries[kept++] = *e;
        }
    }
    m->count = kept;
    return MOTECH_OK;
}

static inline int memfs_move(void *self, const char *from, const char *to) {
    MemFs *m = (MemFs *)self;
    m->moves++;
    if (m->stuck_from != 0 && m->moves >= m->stuck_from) {
        return MOTECH_ERR_IO;
    }
    if (memfs_kind(m, from) != MOTECH_FS_FILE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (memfs_kind(m, to) == MOTECH_FS_DIR || !memfs_parent_ok(m, to)) {
        return MOTECH_ERR_IO;
    }
    if (strcmp(from, to) != 0) {
        (void)memfs_remove_all(m, to);
        MemEntry *e = memfs_find(m, from);
        test_format(e->path, sizeof(e->path), "%s", to);
    }
    return MOTECH_OK;
}

static inline void memfs_init(MemFs *m) {
    memset(m, 0, sizeof(*m));
    m->api = (MoTechFs){
        .self = m,
        .kind = memfs_kind,
        .read = memfs_read,
        .write = memfs_write,
        .mkdir = memfs_mkdir,
        .list = memfs_list,
        .remove_all = memfs_remove_all,
        .write_private = memfs_write,
        .move = memfs_move,
    };
}

static inline void memfs_free(MemFs *m) {
    for (size_t i = 0; i < m->count; i++) {
        free(m->entries[i].data);
    }
    m->count = 0;
}

static inline void memfs_text(MemFs *m, const char *root, const char *rel, const char *text) {
    int rc = motech_fs_write_file(&m->api, root, rel, text, strlen(text));
    CHECK_EQ(rc, MOTECH_OK);
}

static inline void memfs_bytes(MemFs *m, const char *root, const char *rel, const void *data,
                               size_t size) {
    int rc = motech_fs_write_file(&m->api, root, rel, data, size);
    CHECK_EQ(rc, MOTECH_OK);
}

/* Smallest files that pass the canonical header checks. */
static inline void memfs_png(MemFs *m, const char *root, const char *rel) {
    static const unsigned char png[33] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0,
                                          13,   'I', 'H', 'D', 'R',  0,    0,    0,    1, 0, 0,
                                          0,    1,   8,   6,   0,    0,    0,    0,    0, 0, 0};
    memfs_bytes(m, root, rel, png, sizeof(png));
}

static inline void memfs_wav(MemFs *m, const char *root, const char *rel) {
    static const unsigned char wav[36] = {
        'R', 'I', 'F', 'F', 28, 0, 0,    0,    'W', 'A', 'V',  'E',  'f', 'm', 't', ' ', 16, 0,
        0,   0,   1,   0,   1,  0, 0x44, 0xac, 0,   0,   0x88, 0x58, 1,   0,   2,   0,   16, 0};
    memfs_bytes(m, root, rel, wav, sizeof(wav));
}

static inline void memfs_mid(MemFs *m, const char *root, const char *rel) {
    static const unsigned char mid[14] = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96};
    memfs_bytes(m, root, rel, mid, sizeof(mid));
}

#endif
