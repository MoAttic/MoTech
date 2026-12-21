#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../core/internal.h"
#include "motech/pack.h"

#define FULL_PATH_MAX 4096

typedef struct Layer {
    char *name;
    char *dir;
} Layer;

struct MoTechVfs {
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
    return (MoTechVfs *)calloc(1, sizeof(MoTechVfs));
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

static int is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir) {
    if (!vfs || !name || !*name || !dir || !*dir) {
        return MOTECH_ERR_INVALID;
    }
    if (!is_dir(dir)) {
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
    l->name = motech_strdup(name);
    l->dir = motech_strdup(dir);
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
        if (is_file(full)) {
            if (out) {
                if (strlen(full) >= out_size) {
                    return MOTECH_ERR_INVALID;
                }
                strcpy(out, full);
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
    FILE *f = fopen(full, "rb");
    if (!f) {
        return MOTECH_ERR_IO;
    }
    size_t cap = 4096;
    size_t len = 0;
    unsigned char *buf = (unsigned char *)malloc(cap + 1);
    while (buf) {
        size_t got = fread(buf + len, 1, cap - len, f);
        len += got;
        if (len < cap) {
            break;
        }
        cap *= 2;
        unsigned char *bigger = (unsigned char *)realloc(buf, cap + 1);
        if (!bigger) {
            free(buf);
            buf = nullptr;
        } else {
            buf = bigger;
        }
    }
    int failed = ferror(f);
    fclose(f);
    if (!buf) {
        return MOTECH_ERR_NOMEM;
    }
    if (failed) {
        free(buf);
        return MOTECH_ERR_IO;
    }
    buf[len] = 0;
    *data = buf;
    *size = len;
    return MOTECH_OK;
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
    char *copy = motech_strdup(rel);
    if (!copy) {
        return MOTECH_ERR_NOMEM;
    }
    list->items[list->count].path = copy;
    list->items[list->count].layer = layer;
    list->count++;
    return MOTECH_OK;
}

/* rel is the path below the layer root, empty for the root itself. */
static int walk(FoundList *list, const char *dir, const char *rel, size_t layer) {
    DIR *d = opendir(dir);
    if (!d) {
        return MOTECH_ERR_IO;
    }
    int rc = MOTECH_OK;
    struct dirent *ent;
    while (rc == MOTECH_OK && (ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.') {
            continue; /* ".", ".." and hidden files */
        }
        char full[FULL_PATH_MAX];
        char sub[FULL_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int)sizeof(full) ||
            snprintf(sub, sizeof(sub), "%s%s%s", rel, *rel ? "/" : "", ent->d_name) >=
                (int)sizeof(sub)) {
            continue;
        }
        if (is_dir(full)) {
            rc = walk(list, full, sub, layer);
        } else if (is_file(full)) {
            rc = add_found(list, sub, layer);
        }
    }
    closedir(d);
    return rc;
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
        rc = walk(&all, vfs->layers[i].dir, "", i);
    }
    if (rc == MOTECH_OK) {
        qsort(all.items, all.count, sizeof(Found), found_cmp);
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
