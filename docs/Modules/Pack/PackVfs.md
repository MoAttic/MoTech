<!-- cakeunbake:generated, do not edit by hand -->

# PackVfs

Source: `src/pack/vfs.c`

## struct Layer

```c
struct Layer
```

No docblock yet.

## struct MoTechVfs

```c
struct MoTechVfs
```

No docblock yet.

## struct Found

```c
struct Found
```

No docblock yet.

## struct FoundList

```c
struct FoundList
```

No docblock yet.

## motech_vfs_create

```c
MoTechVfs *motech_vfs_create(void);
```

No docblock yet.

## motech_vfs_set_fs

```c
void motech_vfs_set_fs(MoTechVfs *vfs, const MoTechFs *fs);
```

No docblock yet.

## motech_vfs_destroy

```c
void motech_vfs_destroy(MoTechVfs *vfs);
```

No docblock yet.

## is_dir

```c
static bool is_dir(const MoTechFs *fs, const char *path);
```

No docblock yet.

## is_file

```c
static bool is_file(const MoTechFs *fs, const char *path);
```

No docblock yet.

## motech_vfs_add_layer

```c
int motech_vfs_add_layer(MoTechVfs *vfs, const char *name, const char *dir);
```

No docblock yet.

## motech_vfs_mount

```c
int motech_vfs_mount(MoTechVfs *vfs, const char *root, const char *const *mods, size_t mod_count);
```

No docblock yet.

## motech_vfs_layer_count

```c
size_t motech_vfs_layer_count(const MoTechVfs *vfs);
```

No docblock yet.

## motech_vfs_layer_name

```c
const char *motech_vfs_layer_name(const MoTechVfs *vfs, size_t layer);
```

No docblock yet.

## motech_vfs_resolve

```c
int motech_vfs_resolve(const MoTechVfs *vfs, const char *path, char *out, size_t out_size, size_t *layer);
```

No docblock yet.

## motech_vfs_exists

```c
bool motech_vfs_exists(const MoTechVfs *vfs, const char *path);
```

No docblock yet.

## motech_vfs_read

```c
int motech_vfs_read(const MoTechVfs *vfs, const char *path, void **data, size_t *size);
```

No docblock yet.

## motech_vfs_free

```c
void motech_vfs_free(void *data);
```

No docblock yet.

## add_found

```c
static int add_found(FoundList *list, const char *rel, size_t layer);
```

No docblock yet.

## struct Walk

```c
struct Walk
```

No docblock yet.

## walk_entry

```c
static int walk_entry(void *user, const char *name);
```

No docblock yet.

## walk

```c
static int walk(const MoTechFs *fs, FoundList *list, const char *dir, const char *rel, size_t layer);
```

No docblock yet.

## found_cmp

```c
static int found_cmp(const void *a, const void *b);
```

No docblock yet.

## free_found

```c
static void free_found(FoundList *list);
```

No docblock yet.

## merged

```c
static int merged(const MoTechVfs *vfs, const char *prefix, FoundList *out);
```

No docblock yet.

## motech_vfs_list

```c
int motech_vfs_list(const MoTechVfs *vfs, const char *prefix, MoTechVfsListFn fn, void *user);
```

No docblock yet.

## motech_vfs_validate

```c
int motech_vfs_validate(const MoTechVfs *vfs, MoTechVfsReportFn report, void *user, size_t *problems);
```

No docblock yet.

## api_exists

```c
static int api_exists(void *self, const char *path);
```

No docblock yet.

## api_read

```c
static int api_read(void *self, const char *path, void **data, size_t *size);
```

No docblock yet.

## api_release

```c
static void api_release(void *self, void *data);
```

No docblock yet.

## motech_vfs_pack_api

```c
void motech_vfs_pack_api(MoTechVfs *vfs, MoTechPackApi *out);
```

No docblock yet.
