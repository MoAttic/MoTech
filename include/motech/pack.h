#ifndef MOTECH_PACK_H
#define MOTECH_PACK_H

#include <stddef.h>

#include "motech/fs.h"
#include "motech/status.h"

/*
 * Canonical editable pack layout. Every file is plain, editable data:
 *   images (png)   audio (wav)   music (mid)   data (json)
 * Paths are relative, lowercase, use '/' and the characters a-z 0-9 '_' '-' '.'.
 * A game is the directory "base" plus ordered directories "mods/<name>".
 */
#define MOTECH_PACK_BASE_DIR "base"
#define MOTECH_PACK_MODS_DIR "mods"

typedef enum MoTechAssetKind {
    MOTECH_ASSET_UNKNOWN = 0,
    MOTECH_ASSET_IMAGE,
    MOTECH_ASSET_SOUND,
    MOTECH_ASSET_MUSIC,
    MOTECH_ASSET_DATA
} MoTechAssetKind;

/* Pack plugin contract. */
typedef struct MoTechPackApi {
    void *self;
    int (*exists)(void *self, const char *path); /* 1 or 0 */
    int (*read)(void *self, const char *path, void **data, size_t *size);
    void (*release)(void *self, void *data);
} MoTechPackApi;

bool motech_pack_name_valid(const char *name);
bool motech_pack_path_valid(const char *path);
const char *motech_pack_asset_dir(MoTechAssetKind kind);
MoTechAssetKind motech_pack_classify(const char *path);

/* Checks the file header or syntax of one asset. MOTECH_ERR_FORMAT on failure. */
int motech_pack_validate_data(MoTechAssetKind kind, const void *data, size_t size);
/* Path rules plus a canonical directory and extension. */
int motech_pack_validate_path(const char *path);

typedef struct MoTechVfs MoTechVfs;

[[nodiscard]] MoTechVfs *motech_vfs_create(void);
void motech_vfs_destroy(MoTechVfs *vfs);
/* Selects the file system seam, nullptr selects the real disk. It must outlive the vfs. */
void motech_vfs_set_fs(MoTechVfs *vfs, const MoTechFs *fs);

/* Later layers override earlier ones. `dir` must be an existing directory. */
int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir);
/* Adds <root>/base, then <root>/mods/<mod> for each name in order. */
int motech_vfs_mount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count);
size_t motech_vfs_layer_count(const MoTechVfs *vfs);
const char *motech_vfs_layer_name(const MoTechVfs *vfs, size_t layer);

/* Finds the winning layer for `path` and writes its full file path when `out` is set. */
int motech_vfs_resolve(const MoTechVfs *vfs, const char *path, char *out, size_t out_size,
                       size_t *layer);
bool motech_vfs_exists(const MoTechVfs *vfs, const char *path);
/* Reads the winning file. The buffer has one extra NUL byte. Free with motech_vfs_free. */
int motech_vfs_read(const MoTechVfs *vfs, const char *path, void **data, size_t *size);
void motech_vfs_free(void *data);

typedef void (*MoTechVfsListFn)(void *user, const char *path, size_t layer);
/* Lists the merged view sorted by path, each path once with its winning layer. */
int motech_vfs_list(const MoTechVfs *vfs, const char *prefix, MoTechVfsListFn fn, void *user);

typedef void (*MoTechVfsReportFn)(void *user, const char *path, size_t layer, int status);
/* Validates every visible file. Reports each failure and counts them. */
int motech_vfs_validate(const MoTechVfs *vfs, MoTechVfsReportFn report, void *user,
                        size_t *problems);

/* Exposes the vfs as a Pack plugin table. The vfs must outlive the table. */
void motech_vfs_pack_api(MoTechVfs *vfs, MoTechPackApi *out);

#endif
