#ifndef MOTECH_PACK_H
#define MOTECH_PACK_H

#include <stddef.h>
#include <stdint.h>

#include "motech/fs.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The canonical editable pack layout and the layered virtual file system. An asset path
 * MUST pass motech_pack_validate_path.
 */

/* The bytes of the id of a pack, the NUL included. */
constexpr size_t MOTECH_PACK_ID_MAX = 65;

/*
 * Canonical editable pack layout. Every file is plain, editable data:
 *   images (png)   audio (wav)   music (ogg, wav, mid)   data (json)   models (glb)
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
    MOTECH_ASSET_IMAGE, /* png files in the images, textures or fonts folder */
    MOTECH_ASSET_SOUND, /* wav files in the audio folder */
    MOTECH_ASSET_MUSIC, /* ogg, wav and mid files in music, ogg and mid files in audio */
    MOTECH_ASSET_DATA,
    MOTECH_ASSET_MODEL, /* glb files in the models or levels folder */
    MOTECH_ASSET_TEXT,  /* utf-8 text index and cfg script files in images, textures or data */
    MOTECH_ASSET_BINARY /* binary table or level section files in data or levels */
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
 * @behavior Returns the first folder name that holds files of the kind, such as images for a png.
 * @invariant The result is a read only string, or nullptr for MOTECH_ASSET_UNKNOWN.
 */
MOTECH_NULLABLE(const char *) motech_pack_asset_dir(MoTechAssetKind kind);
/**
 * Checks a folder prefix.
 * @behavior Returns true for a canonical pack folder followed by one slash, such as "images/".
 * @invariant The folders are those that motech_pack_classify accepts.
 */
bool motech_pack_prefix_valid(const char *prefix);
/**
 * Classifies a path.
 * @behavior Returns the asset kind of the path from its folder and extension.
 * @invariant A path that is not canonical gives MOTECH_ASSET_UNKNOWN.
 */
MoTechAssetKind motech_pack_classify(const char *path);

/**
 * Checks the file header or syntax of one asset.
 * @behavior Returns MOTECH_OK for a valid asset and MOTECH_ERR_FORMAT on failure.
 * @invariant The data is read only and never read out of bounds. Null data and
 * MOTECH_ASSET_UNKNOWN return MOTECH_ERR_INVALID.
 */
int motech_pack_validate_data(MoTechAssetKind kind, const void *data, size_t size);
/**
 * Path rules plus a canonical directory and extension.
 * @behavior Returns MOTECH_OK for a canonical path and an error status otherwise.
 * @invariant A path that passes is classified as a known asset kind. A refused path returns
 * MOTECH_ERR_FORMAT.
 */
int motech_pack_validate_path(const char *path);
/**
 * The byte cap of one asset of a kind.
 * @behavior Returns the largest size in bytes that a file of the kind can have.
 * @invariant The cap of MOTECH_ASSET_UNKNOWN is 0, and every other cap is at most 64 MiB.
 */
size_t motech_pack_max_bytes(MoTechAssetKind kind);

/* The bytes of a SHA-256 digest. */
constexpr size_t MOTECH_DIGEST_BYTES = 32;
/* The words of the state and the bytes of a block of a running digest. */
constexpr size_t MOTECH_DIGEST_STATE_WORDS = 8;
constexpr size_t MOTECH_DIGEST_BLOCK_BYTES = 64;

/**
 * A SHA-256 digest.
 * @behavior Holds the 32 bytes of one SHA-256 result.
 * @invariant The same input always gives the same bytes on every machine.
 */
typedef struct MoTechDigest {
    uint8_t bytes[MOTECH_DIGEST_BYTES];
} MoTechDigest;

/**
 * Hashes a buffer with SHA-256.
 * @behavior Writes the SHA-256 digest of the bytes.
 * @invariant A zero size is valid and gives the digest of the empty input.
 */
void motech_pack_sha256(const void *data, size_t size, MoTechDigest *out);
/**
 * A SHA-256 digest of bytes that come in pieces, such as a disc image that no memory holds whole.
 * @behavior Holds the state, the part of a block that is not full yet and the bytes taken so far.
 * @invariant motech_pack_digest_start comes first. A value is a plain copy that owns nothing.
 */
typedef struct MoTechDigestStream {
    uint32_t h[MOTECH_DIGEST_STATE_WORDS];
    uint8_t block[MOTECH_DIGEST_BLOCK_BYTES];
    size_t used;
    uint64_t total;
} MoTechDigestStream;

/**
 * Starts a running digest.
 * @behavior Sets the stream to the digest of no bytes.
 * @invariant Nothing of an earlier use of the stream stays.
 */
void motech_pack_digest_start(MoTechDigestStream *stream);
/**
 * Adds bytes to a running digest.
 * @behavior Takes the bytes after the ones that came before.
 * @invariant The pieces may have any size. The digest is that of all bytes in one piece.
 */
void motech_pack_digest_add(MoTechDigestStream *stream, const void *data, size_t size);
/**
 * Ends a running digest.
 * @behavior Writes the SHA-256 digest of every byte that was added.
 * @invariant The stream is spent afterwards and needs a new start.
 */
void motech_pack_digest_end(MoTechDigestStream *stream, MoTechDigest *out);
/**
 * Prints a digest.
 * @behavior Writes 64 lowercase hex digits and a NUL byte, so `out` holds 65 bytes.
 * @invariant The text of a digest is always 64 characters long.
 */
void motech_pack_digest_hex(const MoTechDigest *digest, char out[65]);
/**
 * Compares two digests.
 * @behavior Returns true when all 32 bytes match, in time that does not depend on the bytes.
 * @invariant A null digest never matches.
 */
bool motech_pack_digest_equal(const MoTechDigest *a, const MoTechDigest *b);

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
[[nodiscard]] MOTECH_NULLABLE(MoTechVfs *) motech_vfs_create(void);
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
 * @invariant A refused call leaves the layer list unchanged. A null or empty argument returns
 * MOTECH_ERR_INVALID, a `dir` that is no folder MOTECH_ERR_NOT_FOUND and no memory
 * MOTECH_ERR_NOMEM.
 */
int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir);
/**
 * Adds <root>/base, then <root>/mods/<mod> for each name in order.
 * @behavior Mounts a game: the base layer and then each mod layer.
 * @invariant The order of the layers is the order of the names. A null or empty root and a bad
 * mod name return MOTECH_ERR_INVALID and a missing folder MOTECH_ERR_NOT_FOUND. A refused call
 * adds no layer.
 */
int motech_vfs_mount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count);
/**
 * Removes every layer.
 * @behavior Empties the layer list so a new pack set can be mounted without a restart.
 * @invariant The file system seam and the reload callback are kept. The generation grows by one
 * and the reload callback runs.
 */
void motech_vfs_clear(MoTechVfs *vfs);
/**
 * Swaps the mounted packs for a new game and mod set in one step.
 * @behavior Mounts <root>/base and each mod like motech_vfs_mount into a staging list, then
 * replaces every layer at once and runs the reload callback.
 * @invariant A refused call leaves the old layers and the generation untouched.
 */
int motech_vfs_remount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count);
/**
 * Called after the layers changed through clear or remount.
 * @behavior Lets a subsystem drop what it cached from the old packs.
 * @invariant The vfs already holds the new layers when the callback runs.
 */
typedef void (*MoTechVfsReloadFn)(void *user, const MoTechVfs *vfs);
/**
 * Installs the reload callback. A null function removes it.
 * @behavior Makes every later clear and remount call the function.
 * @invariant A vfs holds one callback at a time.
 */
void motech_vfs_set_reload(MoTechVfs *vfs, MoTechVfsReloadFn fn, void *user);
/**
 * Counts layer swaps.
 * @behavior Returns how many times clear or remount changed the layers.
 * @invariant The value never decreases while the vfs lives.
 */
uint64_t motech_vfs_generation(const MoTechVfs *vfs);
/**
 * Counts layers.
 * @behavior Returns the number of layers.
 * @invariant The count only changes through add, mount, clear and remount.
 */
size_t motech_vfs_layer_count(const MoTechVfs *vfs);
/**
 * Names a layer.
 * @behavior Returns the name of the layer at the index.
 * @invariant The layer index is below the layer count.
 */
const char *motech_vfs_layer_name(const MoTechVfs *vfs MOTECH_BORROWED, size_t layer);

/**
 * Finds the winning layer for `path` and writes its full file path when `out` is set.
 * @behavior Resolves a pack path to the file of the topmost layer that holds it.
 * @invariant The topmost layer always wins. A path that fails motech_pack_path_valid and an `out`
 * that is too small return MOTECH_ERR_INVALID. A path that no layer holds returns
 * MOTECH_ERR_NOT_FOUND.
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
 * @behavior Refuses a path that motech_pack_validate_path refuses, reads at most
 * motech_pack_max_bytes of the kind, then refuses bytes that motech_pack_validate_data refuses
 * with MOTECH_ERR_FORMAT. A symbolic link below a layer is never followed.
 * @invariant The buffer always ends with one NUL byte beyond the size. Only a validated asset
 * is returned.
 */
int motech_vfs_read(const MoTechVfs *vfs, const char *path, void **data, size_t *size);
/**
 * Reads the file of one layer, for a document that the layers add to instead of replacing it.
 * @behavior Does what motech_vfs_read does with the file of that layer alone, whether or not a
 * higher layer has one too.
 * @invariant A layer without the file returns MOTECH_ERR_NOT_FOUND. A null argument, a path that
 * fails motech_pack_path_valid and a layer past the last one return MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_vfs_read_layer(const MoTechVfs *vfs, size_t layer, const char *path,
                                        void **data, size_t *size);
/**
 * Frees a buffer from motech_vfs_read or motech_vfs_read_layer.
 * @behavior Releases the buffer.
 * @invariant Only buffers from these two calls are valid input.
 */
void motech_vfs_free(void *data);

typedef void (*MoTechVfsListFn)(void *user, const char *path, size_t layer);
/**
 * Lists the merged view sorted by path, each path once with its winning layer.
 * @behavior Calls the visitor for every visible path under the prefix.
 * @invariant A path appears once, with the layer that wins. A folder path over 255 bytes inside a
 * layer fails this call, motech_vfs_validate and motech_vfs_manifest with MOTECH_ERR_INVALID.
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
 * Computes the manifest checksum of the merged view.
 * @behavior Hashes, for each visible path in sorted order, the path, one zero byte and the
 * SHA-256 of the validated file. Peers compare the result to prove they hold the same content.
 * @invariant The result depends on the visible paths and bytes only, never on the layer
 * names or the order of the layers. Any unreadable or invalid file fails the call.
 */
int motech_vfs_manifest(const MoTechVfs *vfs, MoTechDigest *out);

/**
 * Exposes the vfs as a Pack plugin table.
 * @behavior Fills the table so the vfs serves as the Pack plugin.
 * @invariant The vfs must outlive the table.
 */
void motech_vfs_pack_api(MoTechVfs *vfs, MoTechPackApi *out);

#endif
