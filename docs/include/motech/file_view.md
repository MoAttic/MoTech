<!-- motech:generated, do not edit by hand -->
[Prev](crt.md) | [Up](../../Home.md) | [Next](gamemode_hud.md)

# file_view

A file of the disk opened for reading at any place, mapped into memory where asked and the system allows it. It is for a file too large to read whole.

- Module: `unclassified`
- Header: `include/motech/file_view.h`

## Types

- `MoTechFileView`: Holds the file, its size and its mapping when it has one.

## Functions

- `motech_file_view_open`: Follows a symbolic link. With map the bytes are mapped into memory on a POSIX system that gives the mapping, and else every read asks the disk.
- `motech_file_view_close`: Unmaps and closes it.
- `motech_file_view_size`: Returns the bytes of the file when it was opened.
- `motech_file_view_bytes`: Returns every byte of the file, or nullptr when it is not mapped.
- `motech_file_view_read`: Copies size bytes from an offset of the file to out.

---

## Related

- Module: `unclassified`
- Uses:
  - [safety](safety.md)
  - [status](status.md)
- Used By:
  - [fs_posix](../../src/core/fs_posix.md)
  - [fs_win32](../../src/core/fs_win32.md)
  - [pack_archive](../../src/pack/pack_archive.md)
