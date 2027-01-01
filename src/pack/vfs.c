#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/fs.h"
#include "motech/pack.h"

/** Copies a string to the heap, or returns null when memory runs out. */
static char *vfs_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) {
        memcpy(p, s, n);
    }
    return p;
}

constexpr size_t FULL_PATH_MAX = 4096;
constexpr size_t LAYERS_FIRST_CAP = 8;
constexpr size_t FOUND_FIRST_CAP = 64;
/* The longest pack path. A folder past it holds no valid file, and the walk recurses. */
constexpr size_t FOLDER_PATH_MAX = 255;

/** One mounted folder and the name it is known by. */
typedef struct Layer {
    char *name;
    char *dir;
} Layer;

/** The layer stack, lowest first, with its filesystem and reload hook. */
struct MoTechVfs {
    const MoTechFs *fs;
    Layer *layers;
    size_t count;
    size_t cap;
    uint64_t generation;
    MoTechVfsReloadFn reload;
    void *reload_user;
};

/** One file that a walk met, with the layer that holds it. */
typedef struct Found {
    char *path;
    size_t layer;
} Found;

/** A growing array of found files. */
typedef struct FoundList {
    Found *items;
    size_t count;
    size_t cap;
    int error;
} FoundList;

MoTechVfs *motech_vfs_create(void) {
    MoTechVfs *vfs = (MoTechVfs *)calloc(1, sizeof(MoTechVfs));
    if (vfs != nullptr) {
        vfs->fs = motech_fs_host();
    }
    return vfs;
}

void motech_vfs_set_fs(MoTechVfs *vfs, const MoTechFs *fs) {
    if (vfs != nullptr) {
        vfs->fs = fs != nullptr ? fs : motech_fs_host();
    }
}

/** Releases the strings of one layer. */
static void free_layer(Layer *layer) {
    free(layer->name);
    free(layer->dir);
}

/** Releases every layer and the array that holds them. */
static void drop_layers(Layer *layers, size_t count) {
    for (size_t i = 0; i < count; i++) {
        free_layer(&layers[i]);
    }
    free(layers);
}

void motech_vfs_destroy(MoTechVfs *vfs) {
    if (!vfs) {
        return;
    }
    drop_layers(vfs->layers, vfs->count);
    free(vfs);
}

/** Counts a change of the layer stack and tells the reload hook. */
static void swapped(MoTechVfs *vfs) {
    vfs->generation++;
    if (vfs->reload) {
        vfs->reload(vfs->reload_user, vfs);
    }
}

void motech_vfs_clear(MoTechVfs *vfs) {
    if (!vfs) {
        return;
    }
    drop_layers(vfs->layers, vfs->count);
    vfs->layers = nullptr;
    vfs->count = 0;
    vfs->cap = 0;
    swapped(vfs);
}

void motech_vfs_set_reload(MoTechVfs *vfs, MoTechVfsReloadFn fn, void *user) {
    if (vfs) {
        vfs->reload = fn;
        vfs->reload_user = fn ? user : nullptr;
    }
}

uint64_t motech_vfs_generation(const MoTechVfs *vfs) {
    return vfs ? vfs->generation : 0;
}

/** Tells whether the path names a folder. */
static bool is_dir(const MoTechFs *fs, const char *path) {
    return fs->kind(fs->self, path) == MOTECH_FS_DIR;
}

/** Tells whether the path names a regular file. */
static bool is_file(const MoTechFs *fs, const char *path) {
    return fs->kind(fs->self, path) == MOTECH_FS_FILE;
}

/** Tells whether a byte of a path separates two components. */
static bool is_separator(char c) {
    return c == '/' || c == '\\';
}

/**
 * Writes `<dir>/<name>` of a dir that is not empty, with no second slash after a dir that ends in
 * one. Returns false when the path does not fit, or when the join makes it start with two
 * separators that the dir does not have, which Windows reads as the name of a server.
 */
static bool join_path(char out[FULL_PATH_MAX], const char *dir, const char *name) {
    const char *slash = dir[strlen(dir) - 1] == '/' ? "" : "/";
    if (snprintf(out, FULL_PATH_MAX, "%s%s%s", dir, slash, name) >= (int)FULL_PATH_MAX) {
        return false;
    }
    bool server = is_separator(out[0]) && is_separator(out[1]);
    if (!server) {
        return true;
    }
    return is_separator(dir[0]) && is_separator(dir[1]);
}

int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir) {
    bool unnamed = !vfs || !name || !*name;
    if (unnamed || !dir || !*dir) {
        return MOTECH_ERR_INVALID;
    }
    if (!is_dir(vfs->fs, dir)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (vfs->count == vfs->cap) {
        size_t cap = vfs->cap ? vfs->cap * 2 : LAYERS_FIRST_CAP;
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
        free_layer(l);
        return MOTECH_ERR_NOMEM;
    }
    vfs->count++;
    return MOTECH_OK;
}

/** Tells whether every mod name may name a folder. */
static bool mods_valid(const char *const *mods, size_t mod_count) {
    for (size_t i = 0; i < mod_count; i++) {
        if (!motech_pack_name_valid(mods[i])) {
            return false;
        }
    }
    return true;
}

/** Adds the layer of one mod below the mods folder of the root. */
static int add_mod_layer(MoTechVfs *vfs, const char *root, const char *mod) {
    char mods[FULL_PATH_MAX];
    char dir[FULL_PATH_MAX];
    if (!join_path(mods, root, MOTECH_PACK_MODS_DIR) || !join_path(dir, mods, mod)) {
        return MOTECH_ERR_INVALID;
    }
    return motech_vfs_add_layer(vfs, mod, dir);
}

/** Removes the layers above the first keep ones. */
static void truncate_layers(MoTechVfs *vfs, size_t keep) {
    while (vfs->count > keep) {
        vfs->count--;
        free_layer(&vfs->layers[vfs->count]);
    }
}

int motech_vfs_mount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count) {
    bool mods_missing = mod_count && !mods;
    bool rootless = !vfs || !root || !*root;
    if (rootless || mods_missing || !mods_valid(mods, mod_count)) {
        return MOTECH_ERR_INVALID;
    }
    char dir[FULL_PATH_MAX];
    if (!join_path(dir, root, MOTECH_PACK_BASE_DIR)) {
        return MOTECH_ERR_INVALID;
    }
    size_t before = vfs->count;
    int rc = motech_vfs_add_layer(vfs, MOTECH_PACK_BASE_DIR, dir);
    for (size_t i = 0; rc == MOTECH_OK && i < mod_count; i++) {
        rc = add_mod_layer(vfs, root, mods[i]);
    }
    if (rc != MOTECH_OK) {
        truncate_layers(vfs, before); /* keep the mount all or nothing */
    }
    return rc;
}

int motech_vfs_remount(MoTechVfs *vfs, const char *root, const char *const *mods,
                       size_t mod_count) {
    if (!vfs) {
        return MOTECH_ERR_INVALID;
    }
    MoTechVfs stage = {.fs = vfs->fs};
    int rc = motech_vfs_mount(&stage, root, mods, mod_count);
    if (rc != MOTECH_OK) {
        drop_layers(stage.layers, stage.count);
        return rc;
    }
    drop_layers(vfs->layers, vfs->count);
    vfs->layers = stage.layers;
    vfs->count = stage.count;
    vfs->cap = stage.cap;
    swapped(vfs);
    return MOTECH_OK;
}

size_t motech_vfs_layer_count(const MoTechVfs *vfs) {
    return vfs ? vfs->count : 0;
}

const char *motech_vfs_layer_name(const MoTechVfs *vfs, size_t layer) {
    return vfs && layer < vfs->count ? vfs->layers[layer].name : nullptr;
}

/** Tells whether the layer folder really holds the file that full names. */
static bool layer_holds(const MoTechFs *fs, const char *dir, const char *full, const char *path) {
    return is_file(fs, full) && is_dir(fs, dir) && motech_fs_contained(fs, dir, path);
}

/** Copies full into out when the caller asked for it, refusing a buffer that is too small. */
static int copy_path(const char *full, char *out, size_t out_size) {
    if (!out) {
        return MOTECH_OK;
    }
    size_t len = strlen(full);
    if (len >= out_size) {
        return MOTECH_ERR_INVALID;
    }
    memcpy(out, full, len + 1);
    return MOTECH_OK;
}

int motech_vfs_resolve(const MoTechVfs *vfs, const char *path, char *out, size_t out_size,
                       size_t *layer) {
    if (!vfs || !motech_pack_path_valid(path)) {
        return MOTECH_ERR_INVALID;
    }
    char full[FULL_PATH_MAX];
    for (size_t i = vfs->count; i-- > 0;) {
        const char *dir = vfs->layers[i].dir;
        if (!join_path(full, dir, path)) {
            return MOTECH_ERR_INVALID; /* a skipped layer would show the file below it */
        }
        if (layer_holds(vfs->fs, dir, full, path)) {
            int rc = copy_path(full, out, out_size);
            if (rc == MOTECH_OK && layer) {
                *layer = i;
            }
            return rc;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

bool motech_vfs_exists(const MoTechVfs *vfs, const char *path) {
    return motech_vfs_resolve(vfs, path, nullptr, 0, nullptr) == MOTECH_OK;
}

/** Reads the file that full names and checks it as the asset that path names. */
static int read_asset(const MoTechVfs *vfs, const char *full, const char *path, void **data,
                      size_t *size) {
    int rc = motech_pack_validate_path(path);
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechAssetKind kind = motech_pack_classify(path);
    void *bytes = nullptr;
    size_t len = 0;
    rc = vfs->fs->read(vfs->fs->self, full, motech_pack_max_bytes(kind), &bytes, &len);
    if (rc != MOTECH_OK) {
        return rc;
    }
    rc = motech_pack_validate_data(kind, bytes, len);
    if (rc != MOTECH_OK) {
        free(bytes);
        return rc;
    }
    *data = bytes;
    *size = len;
    return MOTECH_OK;
}

int motech_vfs_read(const MoTechVfs *vfs, const char *path, void **data, size_t *size) {
    if (!data || !size) {
        return MOTECH_ERR_INVALID;
    }
    char full[FULL_PATH_MAX];
    int rc = motech_vfs_resolve(vfs, path, full, sizeof(full), nullptr);
    return rc == MOTECH_OK ? read_asset(vfs, full, path, data, size) : rc;
}

int motech_vfs_read_layer(const MoTechVfs *vfs, size_t layer, const char *path, void **data,
                          size_t *size) {
    bool given = data && size && motech_pack_path_valid(path);
    if (!given || layer >= motech_vfs_layer_count(vfs)) {
        return MOTECH_ERR_INVALID;
    }
    char full[FULL_PATH_MAX];
    const char *dir = vfs->layers[layer].dir;
    if (!join_path(full, dir, path)) {
        return MOTECH_ERR_INVALID;
    }
    return layer_holds(vfs->fs, dir, full, path) ? read_asset(vfs, full, path, data, size)
                                                 : MOTECH_ERR_NOT_FOUND;
}

void motech_vfs_free(void *data) {
    free(data);
}

/** Appends a copy of one found file to the list, growing it as needed. */
static int add_found(FoundList *list, const char *rel, size_t layer) {
    if (list->count == list->cap) {
        size_t cap = list->cap ? list->cap * 2 : FOUND_FIRST_CAP;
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

/** What one folder listing needs to record and descend into its entries. */
typedef struct Walk {
    const MoTechFs *fs;
    FoundList *list;
    const char *dir;
    const char *rel;
    size_t layer;
} Walk;

static int walk(const MoTechFs *fs, FoundList *list, const char *dir, const char *rel,
                size_t layer);

/** Writes name below rel, which is empty at the layer root, and tells whether all of it fitted. */
static bool join_rel(char out[FULL_PATH_MAX], const char *rel, const char *name) {
    const char *slash = *rel ? "/" : "";
    return snprintf(out, FULL_PATH_MAX, "%s%s%s", rel, slash, name) < (int)FULL_PATH_MAX;
}

/** Records one listed file, or walks into one listed folder. */
static int walk_entry(void *user, const char *name) {
    const Walk *w = (const Walk *)user;
    if (name[0] == '.') {
        return MOTECH_OK; /* hidden files */
    }
    char full[FULL_PATH_MAX];
    char sub[FULL_PATH_MAX];
    if (!join_path(full, w->dir, name) || !join_rel(sub, w->rel, name)) {
        return MOTECH_ERR_INVALID; /* a skipped file would pass the validation */
    }
    if (is_dir(w->fs, full)) {
        if (strlen(sub) > FOLDER_PATH_MAX) {
            return MOTECH_ERR_INVALID;
        }
        return walk(w->fs, w->list, full, sub, w->layer);
    }
    if (is_file(w->fs, full)) {
        return add_found(w->list, sub, w->layer);
    }
    return MOTECH_OK;
}

/** Lists a folder of one layer, where rel is the path below the layer root, empty for the root. */
static int walk(const MoTechFs *fs, FoundList *list, const char *dir, const char *rel,
                size_t layer) {
    Walk w = {fs, list, dir, rel, layer};
    return fs->list(fs->self, dir, walk_entry, &w);
}

/** Orders found files by path and then by layer. */
static int found_cmp(const void *a, const void *b) {
    const Found *x = (const Found *)a;
    const Found *y = (const Found *)b;
    int c = strcmp(x->path, y->path);
    if (c != 0) {
        return c;
    }
    return (x->layer > y->layer) - (x->layer < y->layer);
}

/** Releases every path and the array of a found list. */
static void free_found(FoundList *list) {
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].path);
    }
    free(list->items);
}

/** Copies to out the highest layer entry of each sorted path that starts with prefix. */
static int keep_winners(const FoundList *all, const char *prefix, FoundList *out) {
    const char *want = prefix ? prefix : "";
    size_t want_len = strlen(want);
    int rc = MOTECH_OK;
    for (size_t i = 0; rc == MOTECH_OK && i < all->count; i++) {
        const char *path = all->items[i].path;
        bool last = i + 1 == all->count || strcmp(path, all->items[i + 1].path) != 0;
        if (last && strncmp(path, want, want_len) == 0) {
            rc = add_found(out, path, all->items[i].layer);
        }
    }
    return rc;
}

/** Builds the merged view, sorted by path with one entry per path from the highest layer. */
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
        rc = keep_winners(&all, prefix, out);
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

/** Judges one listed file by its path rules and then by its bytes. */
static int file_status(const MoTechVfs *vfs, const char *path) {
    int status = motech_pack_validate_path(path);
    if (status != MOTECH_OK) {
        return status;
    }
    void *data = nullptr;
    size_t size = 0;
    status = motech_vfs_read(vfs, path, &data, &size); /* read also validates the bytes */
    if (status == MOTECH_OK) {
        motech_vfs_free(data);
    }
    return status;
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
        int status = file_status(vfs, path);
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

/** Answers the pack API existence query from the VFS. */
static int api_exists(void *self, const char *path) {
    return motech_vfs_exists((const MoTechVfs *)self, path);
}

/** Answers the pack API read from the VFS. */
static int api_read(void *self, const char *path, void **data, size_t *size) {
    return motech_vfs_read((const MoTechVfs *)self, path, data, size);
}

/** Frees bytes that the pack API read handed out. */
static void api_release(void *self, void *data) {
    (void)self;
    motech_vfs_free(data);
}

void motech_vfs_pack_api(MoTechVfs *vfs, MoTechPackApi *out) {
    if (!out) {
        return;
    }
    out->self = vfs;
    out->exists = api_exists;
    out->read = api_read;
    out->release = api_release;
}
