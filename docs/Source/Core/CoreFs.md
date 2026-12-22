<!-- motech:generated, do not edit by hand -->
[Prev](CoreEngine) | [Up](Home) | [Next](CorePlugin)

# CoreFs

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
- Uses: [CoreStatus](CoreStatus)
- Used By: [CoreConfig](CoreConfig), [CoreConformance](CoreConformance), [CoreEngine](CoreEngine), [PackVfs](PackVfs)
