<!-- cakeunbake:generated, do not edit by hand -->

# PackValidate

Source: `src/pack/validate.c`

## name_char

```c
static int name_char(char c);
```

No docblock yet.

## motech_pack_name_valid

```c
bool motech_pack_name_valid(const char *name);
```

No docblock yet.

## motech_pack_path_valid

```c
bool motech_pack_path_valid(const char *path);
```

No docblock yet.

## motech_pack_asset_dir

```c
const char *motech_pack_asset_dir(MoTechAssetKind kind);
```

No docblock yet.

## motech_pack_classify

```c
MoTechAssetKind motech_pack_classify(const char *path);
```

No docblock yet.

## motech_pack_validate_path

```c
int motech_pack_validate_path(const char *path);
```

No docblock yet.

## be32

```c
static uint32_t be32(const unsigned char *p);
```

No docblock yet.

## check_png

```c
static int check_png(const unsigned char *d, size_t n);
```

No docblock yet.

## check_wav

```c
static int check_wav(const unsigned char *d, size_t n);
```

No docblock yet.

## check_mid

```c
static int check_mid(const unsigned char *d, size_t n);
```

No docblock yet.

## struct Json

```c
struct Json
```

No docblock yet.

## skip_ws

```c
static void skip_ws(Json *j);
```

No docblock yet.

## json_literal

```c
static int json_literal(Json *j, const char *word);
```

No docblock yet.

## json_string

```c
static int json_string(Json *j);
```

No docblock yet.

## digits

```c
static int digits(Json *j);
```

No docblock yet.

## json_number

```c
static int json_number(Json *j);
```

No docblock yet.

## json_container

```c
static int json_container(Json *j, int depth, unsigned char close, int keyed);
```

No docblock yet.

## json_value

```c
static int json_value(Json *j, int depth);
```

No docblock yet.

## check_json

```c
static int check_json(const unsigned char *d, size_t n);
```

No docblock yet.

## motech_pack_validate_data

```c
int motech_pack_validate_data(MoTechAssetKind kind, const void *data, size_t size);
```

No docblock yet.
