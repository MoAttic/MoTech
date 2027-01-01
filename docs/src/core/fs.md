<!-- motech:generated, do not edit by hand -->
[Prev](frame_ring.md) | [Up](../../Home.md) | [Next](fs_posix.md)

# fs

The file system seam. Every disk access of the engine MUST go through one table.

- Module: `contracts`
- Header: `include/motech/fs.h`
- Source: `src/core/fs.c`

## Types

- `MoTechFsKind`: Tells a missing path, a file, a folder and a symbolic link apart.
- `MoTechFs`: Bundles the file operations of the engine behind one function table.

## Functions

- `motech_fs_host`: Returns the table that reads and writes the real file system.
- `motech_fs_contained`: Returns true when every existing component of `<root>/<rel>` below the root is not a link. A component that does not exist yet passes. The root itself is not checked.
- `motech_fs_mkdirs`: Makes the whole folder chain and succeeds when it already exists. A drive root such as `C:/` counts as present and is never created.
- `motech_fs_write_file`: Stores the bytes in one file below the root. Below an existing root only the folders of `rel` are created, so a root behind a junction or a mounted folder takes files. A missing root is created with its parents.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [achievement_observer](../../include/motech/achievement_observer.md)
  - [config](config.md)
  - [conformance](conformance.md)
  - [engine](engine.md)
  - [fs_posix](fs_posix.md)
  - [fs_win32](fs_win32.md)
  - [achievement](../pack/achievement.md)
  - [catalog](../pack/catalog.md)
  - [pack_archive](../pack/pack_archive.md)
  - [pack_install](../pack/pack_install.md)
  - [vfs](../pack/vfs.md)
