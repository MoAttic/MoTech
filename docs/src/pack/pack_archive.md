<!-- motech:generated, do not edit by hand -->
[Prev](mesh_reader.md) | [Up](../../Home.md) | [Next](pack_audit.md)

# pack_archive

The reader of a pack that is one stored ZIP archive. It reads through a seam of the caller, so a host maps the file, reads it from disk or holds it in memory. A compressed, encrypted, split or 64 bit archive is refused, and so is a name that is no pack path.

- Module: `pack`
- Header: `include/motech/pack_archive.h`
- Source: `src/pack/pack_archive.c`

## Types

- `MoTechArchiveSource`: Copies size bytes from an offset of the archive to out and returns MOTECH_OK.
- `MoTechArchive`: Holds the sorted names of its files and where each lies.

## Functions

- `motech_archive_open`: Reads the directory at the end of the archive. A folder entry is passed over.
- `motech_archive_close`: Frees the directory. The source stays with the caller.
- `motech_archive_count`: Returns the number of files in the archive.
- `motech_archive_name`: Returns the path at the index, in the order of the bytes of the names.
- `motech_archive_holds`: Returns true when the archive holds the path.
- `motech_archive_read`: Writes a new buffer with the bytes and one NUL byte after them, and the size without it.
- `motech_archive_free`: Frees the bytes.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vfs](vfs.md)
- Used By:
  - [installer](../installer/installer.md)
  - [pack_audit](pack_audit.md)
