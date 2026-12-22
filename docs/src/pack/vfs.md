<!-- motech:generated, do not edit by hand -->
[Prev](validate.md) | [Up](../../Home.md) | [Next](../physics/physics.md)

# vfs

The canonical editable pack layout and the layered virtual file system.

- Module: `pack`
- Header: `include/motech/pack.h`
- Source: `src/pack/vfs.c`

## Types

- `MoTechAssetKind`: Classifies a file by its canonical folder and extension.
- `MoTechPackApi`: Lets a plugin answer whether a path exists, read it and release the data.
- `MoTechVfs`: Merges ordered layers into one view where later layers override earlier ones.

## Functions

- `motech_pack_name_valid`: Returns true when the name is valid as a mod name.
- `motech_pack_path_valid`: Returns true for a relative, lowercase path that uses '/' and the canonical characters.
- `motech_pack_asset_dir`: Returns the folder name that holds files of the kind.
- `motech_pack_classify`: Returns the asset kind of the path from its folder and extension.
- `motech_pack_validate_data`: Returns MOTECH_OK for a valid asset and MOTECH_ERR_FORMAT on failure.
- `motech_pack_validate_path`: Returns MOTECH_OK for a canonical path and an error status otherwise.
- `motech_vfs_create`: Returns a vfs with no layer, or nullptr on failure.
- `motech_vfs_destroy`: Frees the vfs and its layer list.
- `motech_vfs_set_fs`: Routes every later disk access of the vfs through the table.
- `motech_vfs_add_layer`: Appends the folder as the topmost layer under the name.
- `motech_vfs_mount`: Mounts a game: the base layer and then each mod layer.
- `motech_vfs_layer_count`: Returns the number of layers.
- `motech_vfs_layer_name`: Returns the name of the layer at the index.
- `motech_vfs_resolve`: Resolves a pack path to the file of the topmost layer that holds it.
- `motech_vfs_exists`: Returns true when some layer holds the path.
- `motech_vfs_read`: Returns the bytes of the file of the topmost layer.
- `motech_vfs_free`: Releases the buffer.
- `motech_vfs_list`: Calls the visitor for every visible path under the prefix.
- `motech_vfs_validate`: Checks each visible file and calls the report for each failure.
- `motech_vfs_pack_api`: Fills the table so the vfs serves as the Pack plugin.

---

## Related

- Module: `pack`
- Uses: [status](../../include/motech/status.md), [fs](../core/fs.md)
- Used By: [conformance](../core/conformance.md), [engine](../core/engine.md), [validate](validate.md)
