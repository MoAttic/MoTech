#ifndef MOTECH_PACK_H
#define MOTECH_PACK_H

#include <stddef.h>

#include "motech/fs.h"
#include "motech/status.h"

/**
 * @module The canonical editable pack layout and the layered virtual file system.
 */

/*
 * Canonical editable pack layout. Every file is plain, editable data:
 *   images (png)   audio (wav)   music (mid)   data (json)   models (glb)
 * Paths are relative, lowercase, use '/' and the characters a-z 0-9 '_' '-' '.'.
 * A game is the directory "base" plus ordered directories "mods/<name>".
 */
#define MOTECH_PACK_BASE_DIR "base"
#define MOTECH_PACK_MODS_DIR "mods"

/**
 * The kind of a pack asset.
 * @behavior Classifies a file by its canonical folder and extension.
 * @invariant MOTECH_ASSET_UNKNOWN is 0 and means the path is not canonical.
 */
typedef enum MoTechAssetKind {
    MOTECH_ASSET_UNKNOWN = 0,
    MOTECH_ASSET_IMAGE,
    MOTECH_ASSET_SOUND,
    MOTECH_ASSET_MUSIC,
    MOTECH_ASSET_DATA,
    MOTECH_ASSET_MODEL,  /* glb files in the models or levels folder */
    MOTECH_ASSET_TEXT,   /* utf-8 text index files in images or data */
    MOTECH_ASSET_BINARY  /* binary table or level section files in data or levels */
} MoTechAssetKind;

/**
 * Pack plugin contract.
 * @behavior Lets a plugin answer whether a path exists, read it and release the data.
 * @invariant Data returned by read is handed back through release.
 */
typedef struct MoTechPackApi {
    void *self;
    int (*exists)(void *self, const char *path); /* 1 or 0 */
    int (*read)(void *self, const char *path, void **data, size_t *size);
    void (*release)(void *self, void *data);
} MoTechPackApi;

/**
 * Checks a mod name.
 * @behavior Returns true when the name is valid as a mod name.
 * @invariant The check reads the text only and touches no file.
 */
bool motech_pack_name_valid(const char *name);
/**
 * Checks a pack path.
 * @behavior Returns true for a relative, lowercase path that uses '/' and the canonical characters.
 * @invariant The check reads the text only and touches no file.
 */
bool motech_pack_path_valid(const char *path);
/**
 * The canonical folder of an asset kind.
 * @behavior Returns the folder name that holds files of the kind.
 * @invariant The result is a read only string.
 */
const char *motech_pack_asset_dir(MoTechAssetKind kind);
/**
 * Classifies a path.
 * @behavior Returns the asset kind of the path from its folder and extension.
 * @invariant A path that is not canonical gives MOTECH_ASSET_UNKNOWN.
 */
MoTechAssetKind motech_pack_classify(const char *path);

/**
 * Checks the file header or syntax of one asset.
 * @behavior Returns MOTECH_OK for a valid asset and MOTECH_ERR_FORMAT on failure.
 * @invariant The data is read only and never read out of bounds.
 */
int motech_pack_validate_data(MoTechAssetKind kind, const void *data, size_t size);
/**
 * Path rules plus a canonical directory and extension.
 * @behavior Returns MOTECH_OK for a canonical path and an error status otherwise.
 * @invariant A path that passes is classified as a known asset kind.
 */
int motech_pack_validate_path(const char *path);

/**
 * The virtual file system.
 * @behavior Merges ordered layers into one view where later layers override earlier ones.
 * @invariant Resolution is deterministic for the same layers.
 */
typedef struct MoTechVfs MoTechVfs;

/**
 * Creates an empty vfs.
 * @behavior Returns a vfs with no layer, or nullptr on failure.
 * @invariant It reads the real disk until a file system seam is set.
 */
[[nodiscard]] MoTechVfs *motech_vfs_create(void);
/**
 * Destroys a vfs.
 * @behavior Frees the vfs and its layer list.
 * @invariant No file system seam is freed.
 */
void motech_vfs_destroy(MoTechVfs *vfs);
/**
 * Selects the file system seam, nullptr selects the real disk.
 * @behavior Routes every later disk access of the vfs through the table.
 * @invariant The table must outlive the vfs.
 */
void motech_vfs_set_fs(MoTechVfs *vfs, const MoTechFs *fs);

/**
 * Adds a layer. Later layers override earlier ones. `dir` must be an existing directory.
 * @behavior Appends the folder as the topmost layer under the name.
 * @invariant A refused call leaves the layer list unchanged.
 */
int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir);
/**
 * Adds <root>/base, then <root>/mods/<mod> for each name in order.
 * @behavior Mounts a game: the base layer and then each mod layer.
 * @invariant The order of the layers is the order of the names.
 */
int motech_vfs_mount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count);
/**
 * Counts layers.
 * @behavior Returns the number of layers.
 * @invariant The count never decreases while the vfs lives.
 */
size_t motech_vfs_layer_count(const MoTechVfs *vfs);
/**
 * Names a layer.
 * @behavior Returns the name of the layer at the index.
 * @invariant The layer index is below the layer count.
 */
const char *motech_vfs_layer_name(const MoTechVfs *vfs, size_t layer);

/**
 * Finds the winning layer for `path` and writes its full file path when `out` is set.
 * @behavior Resolves a pack path to the file of the topmost layer that holds it.
 * @invariant The topmost layer always wins.
 */
int motech_vfs_resolve(const MoTechVfs *vfs, const char *path, char *out, size_t out_size,
                       size_t *layer);
/**
 * Tests a path.
 * @behavior Returns true when some layer holds the path.
 * @invariant The vfs is not changed.
 */
bool motech_vfs_exists(const MoTechVfs *vfs, const char *path);
/**
 * Reads the winning file. The buffer has one extra NUL byte. Free with motech_vfs_free.
 * @behavior Returns the bytes of the file of the topmost layer.
 * @invariant The buffer always ends with one NUL byte beyond the size.
 */
int motech_vfs_read(const MoTechVfs *vfs, const char *path, void **data, size_t *size);
/**
 * Frees a buffer from motech_vfs_read.
 * @behavior Releases the buffer.
 * @invariant Only buffers from motech_vfs_read are valid input.
 */
void motech_vfs_free(void *data);

typedef void (*MoTechVfsListFn)(void *user, const char *path, size_t layer);
/**
 * Lists the merged view sorted by path, each path once with its winning layer.
 * @behavior Calls the visitor for every visible path under the prefix.
 * @invariant A path appears once, with the layer that wins.
 */
int motech_vfs_list(const MoTechVfs *vfs, const char *prefix, MoTechVfsListFn fn, void *user);

typedef void (*MoTechVfsReportFn)(void *user, const char *path, size_t layer, int status);
/**
 * Validates every visible file. Reports each failure and counts them.
 * @behavior Checks each visible file and calls the report for each failure.
 * @invariant The problem count equals the number of reports.
 */
int motech_vfs_validate(const MoTechVfs *vfs, MoTechVfsReportFn report, void *user,
                        size_t *problems);

/**
 * Exposes the vfs as a Pack plugin table.
 * @behavior Fills the table so the vfs serves as the Pack plugin.
 * @invariant The vfs must outlive the table.
 */
void motech_vfs_pack_api(MoTechVfs *vfs, MoTechPackApi *out);

#endif
