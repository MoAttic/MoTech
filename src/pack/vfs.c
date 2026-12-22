#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/fs.h"
#include "motech/pack.h"

static char *vfs_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) {
        memcpy(p, s, n);
    }
    return p;
}

constexpr size_t FULL_PATH_MAX = 4096;
constexpr size_t MAX_ASSET_BYTES = (size_t)1 << 30;

typedef struct Layer {
    char *name;
    char *dir;
} Layer;

struct MoTechVfs {
    const MoTechFs *fs;
    Layer *layers;
    size_t count;
    size_t cap;
};

typedef struct Found {
    char *path;
    size_t layer;
} Found;

typedef struct FoundList {
    Found *items;
    size_t count;
    size_t cap;
    int error;
} FoundList;

MoTechVfs *motech_vfs_create(void) {
    MoTechVfs *vfs = (MoTechVfs *)calloc(1, sizeof(MoTechVfs));
    if (vfs != nullptr) {
        vfs->fs = motech_fs_posix();
    }
    return vfs;
}

void motech_vfs_set_fs(MoTechVfs *vfs, const MoTechFs *fs) {
    if (vfs != nullptr) {
        vfs->fs = fs != nullptr ? fs : motech_fs_posix();
    }
}

void motech_vfs_destroy(MoTechVfs *vfs) {
    if (!vfs) {
        return;
    }
    for (size_t i = 0; i < vfs->count; i++) {
        free(vfs->layers[i].name);
        free(vfs->layers[i].dir);
    }
    free(vfs->layers);
    free(vfs);
}

static bool is_dir(const MoTechFs *fs, const char *path) {
    return fs->kind(fs->self, path) == MOTECH_FS_DIR;
}

static bool is_file(const MoTechFs *fs, const char *path) {
    return fs->kind(fs->self, path) == MOTECH_FS_FILE;
}

int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir) {
    if (!vfs || !name || !*name || !dir || !*dir) {
        return MOTECH_ERR_INVALID;
    }
    if (!is_dir(vfs->fs, dir)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (vfs->count == vfs->cap) {
        size_t cap = vfs->cap ? vfs->cap * 2 : 8;
        Layer *layers = (Layer *)realloc(vfs->layers, cap * sizeof(Layer));
        if (!layers) {
            return MOTECH_ERR_NOMEM;
        }
        vfs->layers = layers;
        vfs->cap = cap;
    }
    Layer *l = &vfs->layers[vfs->count];
    l->name = vfs_strdup(name);
    l->dir = vfs_strdup(dir);
    if (!l->name || !l->dir) {
        free(l->name);
        free(l->dir);
        return MOTECH_ERR_NOMEM;
    }
    vfs->count++;
    return MOTECH_OK;
}

int motech_vfs_mount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count) {
    if (!vfs || !root || (mod_count && !mods)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < mod_count; i++) {
        if (!motech_pack_name_valid(mods[i])) {
            return MOTECH_ERR_INVALID;
        }
    }
    char dir[FULL_PATH_MAX];
    if (snprintf(dir, sizeof(dir), "%s/%s", root, MOTECH_PACK_BASE_DIR) >= (int)sizeof(dir)) {
        return MOTECH_ERR_INVALID;
    }
    size_t before = vfs->count;
    int rc = motech_vfs_add_layer(vfs, MOTECH_PACK_BASE_DIR, dir);
    for (size_t i = 0; rc == MOTECH_OK && i < mod_count; i++) {
        if (snprintf(dir, sizeof(dir), "%s/%s/%s", root, MOTECH_PACK_MODS_DIR, mods[i]) >=
            (int)sizeof(dir)) {
            rc = MOTECH_ERR_INVALID;
        } else {
            rc = motech_vfs_add_layer(vfs, mods[i], dir);
        }
    }
    if (rc != MOTECH_OK) {
        while (vfs->count > before) { /* keep the mount all or nothing */
            vfs->count--;
            free(vfs->layers[vfs->count].name);
            free(vfs->layers[vfs->count].dir);
        }
    }
    return rc;
}

size_t motech_vfs_layer_count(const MoTechVfs *vfs) {
    return vfs ? vfs->count : 0;
}

const char *motech_vfs_layer_name(const MoTechVfs *vfs, size_t layer) {
    return vfs && layer < vfs->count ? vfs->layers[layer].name : nullptr;
}

int motech_vfs_resolve(const MoTechVfs *vfs, const char *path, char *out, size_t out_size,
                       size_t *layer) {
    if (!vfs || !motech_pack_path_valid(path)) {
        return MOTECH_ERR_INVALID;
    }
    char full[FULL_PATH_MAX];
    for (size_t i = vfs->count; i-- > 0;) {
        if (snprintf(full, sizeof(full), "%s/%s", vfs->layers[i].dir, path) >= (int)sizeof(full)) {
            continue;
        }
        if (is_file(vfs->fs, full)) {
            if (out) {
                size_t len = strlen(full);
                if (len >= out_size) {
                    return MOTECH_ERR_INVALID;
                }
                memcpy(out, full, len + 1);
            }
            if (layer) {
                *layer = i;
            }
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

bool motech_vfs_exists(const MoTechVfs *vfs, const char *path) {
    return motech_vfs_resolve(vfs, path, nullptr, 0, nullptr) == MOTECH_OK;
}

int motech_vfs_read(const MoTechVfs *vfs, const char *path, void **data, size_t *size) {
    if (!data || !size) {
        return MOTECH_ERR_INVALID;
    }
    char full[FULL_PATH_MAX];
    int rc = motech_vfs_resolve(vfs, path, full, sizeof(full), nullptr);
    if (rc != MOTECH_OK) {
        return rc;
    }
    return vfs->fs->read(vfs->fs->self, full, MAX_ASSET_BYTES, data, size);
}

void motech_vfs_free(void *data) {
    free(data);
}

static int add_found(FoundList *list, const char *rel, size_t layer) {
    if (list->count == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : 64;
        Found *items = (Found *)realloc(list->items, cap * sizeof(Found));
        if (!items) {
            return MOTECH_ERR_NOMEM;
        }
        list->items = items;
        list->cap = cap;
    }
    char *copy = vfs_strdup(rel);
    if (!copy) {
        return MOTECH_ERR_NOMEM;
    }
    list->items[list->count].path = copy;
    list->items[list->count].layer = layer;
    list->count++;
    return MOTECH_OK;
}

typedef struct Walk {
    const MoTechFs *fs;
    FoundList *list;
    const char *dir;
    const char *rel;
    size_t layer;
} Walk;

static int walk(const MoTechFs *fs, FoundList *list, const char *dir, const char *rel,
                size_t layer);

static int walk_entry(void *user, const char *name) {
    const Walk *w = (const Walk *)user;
    if (name[0] == '.') {
        return MOTECH_OK; /* hidden files */
    }
    char full[FULL_PATH_MAX];
    char sub[FULL_PATH_MAX];
    if (snprintf(full, sizeof(full), "%s/%s", w->dir, name) >= (int)sizeof(full) ||
        snprintf(sub, sizeof(sub), "%s%s%s", w->rel, *w->rel ? "/" : "", name) >=
            (int)sizeof(sub)) {
        return MOTECH_OK;
    }
    if (is_dir(w->fs, full)) {
        return walk(w->fs, w->list, full, sub, w->layer);
    }
    if (is_file(w->fs, full)) {
        return add_found(w->list, sub, w->layer);
    }
    return MOTECH_OK;
}

/* rel is the path below the layer root, empty for the root itself. */
static int walk(const MoTechFs *fs, FoundList *list, const char *dir, const char *rel,
                size_t layer) {
    Walk w = {fs, list, dir, rel, layer};
    return fs->list(fs->self, dir, walk_entry, &w);
}

static int found_cmp(const void *a, const void *b) {
    const Found *x = (const Found *)a;
    const Found *y = (const Found *)b;
    int c = strcmp(x->path, y->path);
    if (c != 0) {
        return c;
    }
    return x->layer < y->layer ? -1 : (x->layer > y->layer ? 1 : 0);
}

static void free_found(FoundList *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].path);
    }
    free(list->items);
}

/* Builds the merged view: sorted by path, one entry per path, highest layer wins. */
static int merged(const MoTechVfs *vfs, const char *prefix, FoundList *out) {
    FoundList all = {0};
    int rc = MOTECH_OK;
    for (size_t i = 0; rc == MOTECH_OK && i < vfs->count; i++) {
        rc = walk(vfs->fs, &all, vfs->layers[i].dir, "", i);
    }
    if (rc == MOTECH_OK) {
        if (all.count > 1) {
            qsort(all.items, all.count, sizeof(Found), found_cmp);
        }
        size_t plen = prefix ? strlen(prefix) : 0;
        for (size_t i = 0; rc == MOTECH_OK && i < all.count; i++) {
            int last = i + 1 == all.count || strcmp(all.items[i].path, all.items[i + 1].path) != 0;
            if (last && strncmp(all.items[i].path, prefix ? prefix : "", plen) == 0) {
                rc = add_found(out, all.items[i].path, all.items[i].layer);
            }
        }
    }
    free_found(&all);
    if (rc != MOTECH_OK) {
        free_found(out);
        memset(out, 0, sizeof(*out));
    }
    return rc;
}

int motech_vfs_list(const MoTechVfs *vfs, const char *prefix, MoTechVfsListFn fn, void *user) {
    if (!vfs || !fn) {
        return MOTECH_ERR_INVALID;
    }
    FoundList list = {0};
    int rc = merged(vfs, prefix, &list);
    if (rc != MOTECH_OK) {
        return rc;
    }
    for (size_t i = 0; i < list.count; i++) {
        fn(user, list.items[i].path, list.items[i].layer);
    }
    free_found(&list);
    return MOTECH_OK;
}

int motech_vfs_validate(const MoTechVfs *vfs, MoTechVfsReportFn report, void *user,
                        size_t *problems) {
    if (!vfs) {
        return MOTECH_ERR_INVALID;
    }
    FoundList list = {0};
    int rc = merged(vfs, nullptr, &list);
    if (rc != MOTECH_OK) {
        return rc;
    }
    size_t bad = 0;
    for (size_t i = 0; i < list.count; i++) {
        const char *path = list.items[i].path;
        int status = motech_pack_validate_path(path);
        if (status == MOTECH_OK) {
            void *data = nullptr;
            size_t size = 0;
            status = motech_vfs_read(vfs, path, &data, &size);
            if (status == MOTECH_OK) {
                status = motech_pack_validate_data(motech_pack_classify(path), data, size);
                motech_vfs_free(data);
            }
        }
        if (status != MOTECH_OK) {
            bad++;
            if (report) {
                report(user, path, list.items[i].layer, status);
            }
        }
    }
    free_found(&list);
    if (problems) {
        *problems = bad;
    }
    return MOTECH_OK;
}

static int api_exists(void *self, const char *path) {
    return motech_vfs_exists((const MoTechVfs *)self, path);
}

static int api_read(void *self, const char *path, void **data, size_t *size) {
    return motech_vfs_read((const MoTechVfs *)self, path, data, size);
}

static void api_release(void *self, void *data) {
    (void)self;
    motech_vfs_free(data);
}

void motech_vfs_pack_api(MoTechVfs *vfs, MoTechPackApi *out) {
    out->self = vfs;
    out->exists = api_exists;
    out->read = api_read;
    out->release = api_release;
}
