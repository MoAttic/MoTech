<!-- motech:generated, do not edit by hand -->
[Prev](engine.md) | [Up](../../Home.md) | [Next](plugin.md)

# fs

The file system seam. Every disk access of the engine goes through one table.

- Module: `contracts`
- Header: `include/motech/fs.h`
- Source: `src/core/fs.c`

## Types

- `MoTechFsKind`: Tells a missing path, a file and a folder apart.
- `MoTechFs`: Bundles the file operations of the engine behind one function table.

## Functions

- `motech_fs_posix`: Returns the table that reads and writes the real file system.
- `motech_fs_mkdirs`: Makes the whole folder chain and succeeds when it already exists.
- `motech_fs_write_file`: Stores the bytes in one file below the root.

---

## Related

- Module: `contracts`
- Uses: [status](../../include/motech/status.md)
- Used By: [config](config.md), [conformance](conformance.md), [engine](engine.md), [vfs](../pack/vfs.md)
