<!-- cakeunbake:generated, do not edit by hand -->

# CoreFs

Source: `src/core/fs.c`

## posix_kind

```c
static MoTechFsKind posix_kind(void *self, const char *path);
```

No docblock yet.

## posix_read

```c
static int posix_read(void *self, const char *path, size_t max, void **data, size_t *size);
```

No docblock yet.

## posix_write

```c
static int posix_write(void *self, const char *path, const void *data, size_t size);
```

No docblock yet.

## posix_mkdir

```c
static int posix_mkdir(void *self, const char *path);
```

No docblock yet.

## posix_list

```c
static int posix_list(void *self, const char *dir, MoTechFsNameFn fn, void *user);
```

No docblock yet.

## remove_entry

```c
static int remove_entry(const char *path, [[maybe_unused]] const struct stat *sb, [[maybe_unused]] int flag, [[maybe_unused]] struct FTW *ftw);
```

No docblock yet.

## posix_remove_all

```c
static int posix_remove_all(void *self, const char *path);
```

No docblock yet.

## motech_fs_posix

```c
const MoTechFs *motech_fs_posix(void);
```

No docblock yet.

## motech_fs_mkdirs

```c
int motech_fs_mkdirs(const MoTechFs *fs, const char *path);
```

No docblock yet.

## motech_fs_write_file

```c
int motech_fs_write_file(const MoTechFs *fs, const char *root, const char *rel, const void *data, size_t size);
```

No docblock yet.
