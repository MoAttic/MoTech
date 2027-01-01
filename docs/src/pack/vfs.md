<!-- motech:generated, do not edit by hand -->
[Prev](validate.md) | [Up](../../Home.md) | [Next](../participant/move_cmd.md)

# vfs

The canonical editable pack layout and the layered virtual file system. An asset path MUST pass motech_pack_validate_path.

- Module: `pack`
- Header: `include/motech/pack.h`
- Source: `src/pack/vfs.c`

## Types

- `MoTechAssetKind`: Classifies a file by its canonical folder and extension.
- `MoTechPackApi`: Lets a plugin answer whether a path exists, read it and release the data.
- `MoTechDigest`: Holds the 32 bytes of one SHA-256 result.
- `MoTechDigestStream`: Holds the state, the part of a block that is not full yet and the bytes taken so far.
- `MoTechVfs`: Merges ordered layers into one view where later layers override earlier ones.
- `MoTechVfsReloadFn`: Lets a subsystem drop what it cached from the old packs.

## Functions

- `motech_pack_name_valid`: Returns true when the name is valid as a mod name.
- `motech_pack_path_valid`: Returns true for a relative, lowercase path that uses '/' and the canonical characters.
- `motech_pack_asset_dir`: Returns the first folder name that holds files of the kind, such as images for a png.
- `motech_pack_prefix_valid`: Returns true for a canonical pack folder followed by one slash, such as "images/".
- `motech_pack_classify`: Returns the asset kind of the path from its folder and extension.
- `motech_pack_validate_data`: Returns MOTECH_OK for a valid asset and MOTECH_ERR_FORMAT on failure.
- `motech_pack_validate_path`: Returns MOTECH_OK for a canonical path and an error status otherwise.
- `motech_pack_max_bytes`: Returns the largest size in bytes that a file of the kind can have.
- `motech_pack_sha256`: Writes the SHA-256 digest of the bytes.
- `motech_pack_digest_start`: Sets the stream to the digest of no bytes.
- `motech_pack_digest_add`: Takes the bytes after the ones that came before.
- `motech_pack_digest_end`: Writes the SHA-256 digest of every byte that was added.
- `motech_pack_digest_hex`: Writes 64 lowercase hex digits and a NUL byte, so `out` holds 65 bytes.
- `motech_pack_digest_equal`: Returns true when all 32 bytes match, in time that does not depend on the bytes.
- `motech_vfs_create`: Returns a vfs with no layer, or nullptr on failure.
- `motech_vfs_destroy`: Frees the vfs and its layer list.
- `motech_vfs_set_fs`: Routes every later disk access of the vfs through the table.
- `motech_vfs_add_layer`: Appends the folder as the topmost layer under the name.
- `motech_vfs_mount`: Mounts a game: the base layer and then each mod layer.
- `motech_vfs_clear`: Empties the layer list so a new pack set can be mounted without a restart.
- `motech_vfs_remount`: Mounts <root>/base and each mod like motech_vfs_mount into a staging list, then replaces every layer at once and runs the reload callback.
- `motech_vfs_set_reload`: Makes every later clear and remount call the function.
- `motech_vfs_generation`: Returns how many times clear or remount changed the layers.
- `motech_vfs_layer_count`: Returns the number of layers.
- `motech_vfs_layer_name`: Returns the name of the layer at the index.
- `motech_vfs_resolve`: Resolves a pack path to the file of the topmost layer that holds it.
- `motech_vfs_exists`: Returns true when some layer holds the path.
- `motech_vfs_read`: Refuses a path that motech_pack_validate_path refuses, reads at most motech_pack_max_bytes of the kind, then refuses bytes that motech_pack_validate_data refuses with MOTECH_ERR_FORMAT. A symbolic link below a layer is never followed.
- `motech_vfs_read_layer`: Does what motech_vfs_read does with the file of that layer alone, whether or not a higher layer has one too.
- `motech_vfs_free`: Releases the buffer.
- `motech_vfs_list`: Calls the visitor for every visible path under the prefix.
- `motech_vfs_validate`: Checks each visible file and calls the report for each failure.
- `motech_vfs_manifest`: Hashes, for each visible path in sorted order, the path, one zero byte and the SHA-256 of the validated file. Peers compare the result to prove they hold the same content.
- `motech_vfs_pack_api`: Fills the table so the vfs serves as the Pack plugin.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [fs](../core/fs.md)
- Used By:
  - [music_catalog](../audio/music_catalog.md)
  - [character_pack](../character/character_pack.md)
  - [record](../character/record.md)
  - [conformance](../core/conformance.md)
  - [engine](../core/engine.md)
  - [cursor](../cursor/cursor.md)
  - [nav](../nav/nav.md)
  - [catalog](catalog.md)
  - [manifest](manifest.md)
  - [mesh_reader](mesh_reader.md)
  - [pack_audit](pack_audit.md)
  - [pack_cues](pack_cues.md)
  - [pack_envelope](pack_envelope.md)
  - [pack_install](pack_install.md)
  - [pack_switch](pack_switch.md)
  - [validate](validate.md)
  - [handshake](../session/handshake.md)
  - [replication](../sim/replication.md)
