#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include "motech/pack.h"

/**
 * @module The rules for pack names, paths, sizes and file contents. A content check MUST NOT read
 * past the given size.
 */

#define MAX_PATH_LEN 255
#define MAX_JSON_DEPTH 64

static const char kExtPng[] = ".png";
static const char kExtTxt[] = ".txt";
static const char kDirData[] = "data";
static const char kDirLevels[] = "levels";

static const struct {
    MoTechAssetKind kind;
    const char *dir;
    const char *ext;
} kLayout[] = {
    {MOTECH_ASSET_IMAGE, "images", kExtPng},   {MOTECH_ASSET_TEXT, "images", kExtTxt},
    {MOTECH_ASSET_IMAGE, "textures", kExtPng}, {MOTECH_ASSET_TEXT, "textures", kExtTxt},
    {MOTECH_ASSET_IMAGE, "fonts", kExtPng},    {MOTECH_ASSET_SOUND, "audio", ".wav"},
    {MOTECH_ASSET_MUSIC, "music", ".mid"},     {MOTECH_ASSET_MUSIC, "audio", ".mid"},
    {MOTECH_ASSET_DATA, kDirData, ".json"},    {MOTECH_ASSET_DATA, kDirLevels, ".json"},
    {MOTECH_ASSET_TEXT, kDirData, kExtTxt},    {MOTECH_ASSET_BINARY, kDirData, ".bin"},
    {MOTECH_ASSET_BINARY, kDirLevels, ".bin"}, {MOTECH_ASSET_TEXT, kDirData, ".cfg"},
    {MOTECH_ASSET_MODEL, "models", ".glb"},    {MOTECH_ASSET_MODEL, kDirLevels, ".glb"},
};

static int name_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool motech_pack_name_valid(const char *name) {
    if (!name || !*name || strlen(name) > 64) {
        return false;
    }
    for (const char *p = name; *p; p++) {
        if (!name_char(*p)) {
            return false;
        }
    }
    return true;
}

bool motech_pack_path_valid(const char *path) {
    if (!path || !*path || strlen(path) > MAX_PATH_LEN) {
        return false;
    }
    size_t seg = 0;
    for (const char *p = path;; p++) {
        if (*p == '/' || *p == 0) {
            if (seg == 0) {
                return false; /* empty segment, leading or trailing slash */
            }
            if (*p == 0) {
                return true;
            }
            seg = 0;
        } else {
            if (!name_char(*p) && !(*p == '.' && seg > 0)) {
                return false; /* bad character or hidden segment, which also rejects ".." */
            }
            seg++;
        }
    }
}

const char *motech_pack_asset_dir(MoTechAssetKind kind) {
    for (size_t i = 0; i < sizeof(kLayout) / sizeof(kLayout[0]); i++) {
        if (kLayout[i].kind == kind) {
            return kLayout[i].dir;
        }
    }
    return nullptr;
}

bool motech_pack_prefix_valid(const char *prefix) {
    size_t n = prefix ? strlen(prefix) : 0;
    if (n < 2 || prefix[n - 1] != '/') {
        return false;
    }
    for (size_t i = 0; i < sizeof(kLayout) / sizeof(kLayout[0]); i++) {
        if (strlen(kLayout[i].dir) == n - 1 && strncmp(prefix, kLayout[i].dir, n - 1) == 0) {
            return true;
        }
    }
    return false;
}

MoTechAssetKind motech_pack_classify(const char *path) {
    if (!motech_pack_path_valid(path)) {
        return MOTECH_ASSET_UNKNOWN;
    }
    size_t len = strlen(path);
    for (size_t i = 0; i < sizeof(kLayout) / sizeof(kLayout[0]); i++) {
        size_t dl = strlen(kLayout[i].dir);
        size_t el = strlen(kLayout[i].ext);
        if (len > dl + 1 + el && strncmp(path, kLayout[i].dir, dl) == 0 && path[dl] == '/' &&
            strcmp(path + len - el, kLayout[i].ext) == 0) {
            return kLayout[i].kind;
        }
    }
    return MOTECH_ASSET_UNKNOWN;
}

int motech_pack_validate_path(const char *path) {
    return motech_pack_classify(path) == MOTECH_ASSET_UNKNOWN ? MOTECH_ERR_FORMAT : MOTECH_OK;
}

constexpr size_t MIB = (size_t)1 << 20;

size_t motech_pack_max_bytes(MoTechAssetKind kind) {
    switch (kind) {
    case MOTECH_ASSET_IMAGE:
        return 32 * MIB;
    case MOTECH_ASSET_SOUND:
        return 64 * MIB;
    case MOTECH_ASSET_MUSIC:
        return 4 * MIB;
    case MOTECH_ASSET_DATA:
        return 8 * MIB;
    case MOTECH_ASSET_MODEL:
        return 64 * MIB;
    case MOTECH_ASSET_TEXT:
        return 1 * MIB;
    case MOTECH_ASSET_BINARY:
        return 32 * MIB;
    case MOTECH_ASSET_UNKNOWN:
    default:
        return 0;
    }
}

static uint32_t be32(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/** Reads a little endian 32 bit value. */
static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int check_png(const unsigned char *d, size_t n) {
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    if (n < 33 || memcmp(d, sig, 8) != 0 || be32(d + 8) != 13 || memcmp(d + 12, "IHDR", 4) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    return be32(d + 16) > 0 && be32(d + 20) > 0 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/* The format chunk comes first, holds its 16 bytes and ends inside the file. */
static int check_wav(const unsigned char *d, size_t n) {
    if (n < 36 || memcmp(d, "RIFF", 4) != 0 || memcmp(d + 8, "WAVE", 4) != 0 ||
        memcmp(d + 12, "fmt ", 4) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t chunk = le32(d + 16);
    return chunk >= 16 && (size_t)chunk <= n - 20 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

static int check_mid(const unsigned char *d, size_t n) {
    return n >= 14 && memcmp(d, "MThd", 4) == 0 && be32(d + 4) == 6 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/* Binary glTF 2: a 12 byte header whose length is the file size, then a JSON chunk first. */
static int check_glb(const unsigned char *d, size_t n) {
    if (n < 20 || memcmp(d, "glTF", 4) != 0 || le32(d + 4) != 2 || le32(d + 8) != n ||
        memcmp(d + 16, "JSON", 4) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t chunk = le32(d + 12);
    return chunk > 0 && (size_t)chunk <= n - 20 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

typedef struct Json {
    const unsigned char *p;
    const unsigned char *end;
} Json;

static void skip_ws(Json *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
        j->p++;
    }
}

static int json_value(Json *j, int depth);

static int json_literal(Json *j, const char *word) {
    size_t n = strlen(word);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n) != 0) {
        return 0;
    }
    j->p += n;
    return 1;
}

static int json_string(Json *j) {
    j->p++; /* opening quote */
    while (j->p < j->end) {
        unsigned char c = *j->p++;
        if (c == '"') {
            return 1;
        }
        if (c < 0x20) {
            return 0;
        }
        if (c == '\\') {
            if (j->p >= j->end) {
                return 0;
            }
            unsigned char e = *j->p++;
            if (e == 'u') {
                for (int i = 0; i < 4; i++) {
                    if (j->p >= j->end || !isxdigit(*j->p)) {
                        return 0;
                    }
                    j->p++;
                }
            } else if (e == 0 || !strchr("\"\\/bfnrt", e)) {
                return 0;
            }
        }
    }
    return 0;
}

static int digits(Json *j) {
    const unsigned char *s = j->p;
    while (j->p < j->end && isdigit(*j->p)) {
        j->p++;
    }
    return j->p > s;
}

static int json_number(Json *j) {
    if (j->p < j->end && *j->p == '-') {
        j->p++;
    }
    if (j->p < j->end && *j->p == '0') {
        j->p++;
    } else if (!digits(j)) {
        return 0;
    }
    if (j->p < j->end && *j->p == '.') {
        j->p++;
        if (!digits(j)) {
            return 0;
        }
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) {
            j->p++;
        }
        if (!digits(j)) {
            return 0;
        }
    }
    return 1;
}

static int json_container(Json *j, int depth, unsigned char close, int keyed) {
    j->p++; /* opening bracket */
    skip_ws(j);
    if (j->p < j->end && *j->p == close) {
        j->p++;
        return 1;
    }
    for (;;) {
        skip_ws(j);
        if (keyed) {
            if (j->p >= j->end || *j->p != '"' || !json_string(j)) {
                return 0;
            }
            skip_ws(j);
            if (j->p >= j->end || *j->p != ':') {
                return 0;
            }
            j->p++;
        }
        if (!json_value(j, depth + 1)) {
            return 0;
        }
        skip_ws(j);
        if (j->p >= j->end) {
            return 0;
        }
        if (*j->p == close) {
            j->p++;
            return 1;
        }
        if (*j->p != ',') {
            return 0;
        }
        j->p++;
    }
}

static int json_value(Json *j, int depth) {
    if (depth > MAX_JSON_DEPTH) {
        return 0;
    }
    skip_ws(j);
    if (j->p >= j->end) {
        return 0;
    }
    switch (*j->p) {
    case '{':
        return json_container(j, depth, '}', 1);
    case '[':
        return json_container(j, depth, ']', 0);
    case '"':
        return json_string(j);
    case 't':
        return json_literal(j, "true");
    case 'f':
        return json_literal(j, "false");
    case 'n':
        return json_literal(j, "null");
    default:
        return json_number(j);
    }
}

static int check_json(const unsigned char *d, size_t n) {
    Json j = {d, d + n};
    if (!json_value(&j, 0)) {
        return MOTECH_ERR_FORMAT;
    }
    skip_ws(&j);
    return j.p == j.end ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

static int check_text(const unsigned char *d, size_t n) {
    return memchr(d, 0, n) == nullptr ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_pack_validate_data(MoTechAssetKind kind, const void *data, size_t size) {
    if (!data) {
        return MOTECH_ERR_INVALID;
    }
    const unsigned char *d = (const unsigned char *)data;
    switch (kind) {
    case MOTECH_ASSET_IMAGE:
        return check_png(d, size);
    case MOTECH_ASSET_SOUND:
        return check_wav(d, size);
    case MOTECH_ASSET_MUSIC:
        return check_mid(d, size);
    case MOTECH_ASSET_DATA:
        return check_json(d, size);
    case MOTECH_ASSET_MODEL:
        return check_glb(d, size);
    case MOTECH_ASSET_TEXT:
        return check_text(d, size);
    case MOTECH_ASSET_BINARY:
        return MOTECH_OK;
    case MOTECH_ASSET_UNKNOWN:
    default:
        return MOTECH_ERR_INVALID;
    }
}
