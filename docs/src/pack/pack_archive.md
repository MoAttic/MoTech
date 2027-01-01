<!-- motech:generated, do not edit by hand -->
[Prev](mesh_reader.md) | [Up](../../Home.md) | [Next](pack_audit.md)

# pack_archive

The reader of a stored ZIP archive, such as a pack. It opens a file of the disk, which it maps into memory where the system allows it, or reads through a seam of the caller. A compressed, encrypted, split or 64 bit archive is refused, and so is a name that could leave its folder.

- Module: `pack`
- Header: `include/motech/pack_archive.h`
- Source: `src/pack/pack_archive.c`

## Types

- `MoTechArchiveSource`: Copies size bytes from an offset of the archive to out and returns MOTECH_OK.
- `MoTechArchive`: Holds the sorted names of its files, a hash table over them and where each lies.

## Functions

- `motech_archive_open`: Reads the directory at the end of the archive. A folder entry is passed over.
- `motech_archive_open_file`: As motech_archive_open. With map the file is mapped into memory where the system gives it, and else each read asks the disk. The archive owns the file.
- `motech_archive_close`: Frees the directory and closes a file that it owns. The source of the caller stays.
- `motech_archive_count`: Returns the number of files in the archive.
- `motech_archive_name`: Returns the path at the index, in the order of the bytes of the names.
- `motech_archive_holds`: Returns true when the archive holds the path, found by its hash.
- `motech_archive_read`: Writes a new buffer with the bytes and one NUL byte after them, and the size without it.
- `motech_archive_read_unchecked`: As motech_archive_read, at the cost of the copy alone. It is for an archive that was proven, such as by motech_archive_verify.
- `motech_archive_holds_dir`: Returns true when a file lies below the folder. "" is the root, which always stands.
- `motech_archive_list`: Gives the name of each file and folder directly below dir once, "" for the root, in the order of the names of the files. A name that is a file and a folder is given once.
- `motech_archive_verify`: Checks the own head, the bounds and the checksum of each file.
- `motech_archive_free`: Frees the bytes.

---

## Related

- Module: `pack`
- Uses:
  - [file_view](../../include/motech/file_view.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [fs](../core/fs.md)
- Used By:
  - [installer](../installer/installer.md)
  - [pack_audit](pack_audit.md)
