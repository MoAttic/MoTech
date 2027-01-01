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
static const char kExtWav[] = ".wav";
static const char kDirAudio[] = "audio";
static const char kDirMusic[] = "music";
static const char kDirData[] = "data";
static const char kDirLevels[] = "levels";

/** The folder and extension that each asset kind may live under. */
static const struct {
    MoTechAssetKind kind;
    const char *dir;
    const char *ext;
} kLayout[] = {
    {MOTECH_ASSET_IMAGE, "images", kExtPng},   {MOTECH_ASSET_TEXT, "images", kExtTxt},
    {MOTECH_ASSET_IMAGE, "textures", kExtPng}, {MOTECH_ASSET_TEXT, "textures", kExtTxt},
    {MOTECH_ASSET_IMAGE, "fonts", kExtPng},    {MOTECH_ASSET_SOUND, kDirAudio, kExtWav},
    {MOTECH_ASSET_MUSIC, kDirMusic, ".ogg"},   {MOTECH_ASSET_MUSIC, kDirAudio, ".ogg"},
    {MOTECH_ASSET_MUSIC, kDirMusic, ".mid"},   {MOTECH_ASSET_MUSIC, kDirAudio, ".mid"},
    {MOTECH_ASSET_MUSIC, kDirMusic, kExtWav},  {MOTECH_ASSET_DATA, kDirData, ".json"},
    {MOTECH_ASSET_DATA, kDirLevels, ".json"},  {MOTECH_ASSET_TEXT, kDirData, kExtTxt},
    {MOTECH_ASSET_BINARY, kDirData, ".bin"},   {MOTECH_ASSET_BINARY, kDirLevels, ".bin"},
    {MOTECH_ASSET_TEXT, kDirData, ".cfg"},     {MOTECH_ASSET_MODEL, "models", ".glb"},
    {MOTECH_ASSET_MODEL, kDirLevels, ".glb"},
};

/** Tells whether c may appear in a pack or segment name. */
static int name_char(char c) {
    bool lower = c >= 'a' && c <= 'z';
    bool digit = c >= '0' && c <= '9';
    bool alnum = lower || digit;
    return alnum || c == '_' || c == '-';
}

constexpr size_t PACK_NAME_MAX_BYTES = 64;

bool motech_pack_name_valid(const char *name) {
    if (!name || !*name || strlen(name) > PACK_NAME_MAX_BYTES) {
        return false;
    }
    for (const char *p = name; *p; p++) {
        if (!name_char(*p)) {
            return false;
        }
    }
    return true;
}

/** Tells whether c may stand after len bytes of a segment, so that no segment is hidden. */
static bool segment_char(char c, size_t len) {
    bool inner_dot = c == '.' && len > 0; /* the leading dot also rejects ".." */
    return name_char(c) || inner_dot;
}

bool motech_pack_path_valid(const char *path) {
    if (!path || !*path || strlen(path) > MAX_PATH_LEN) {
        return false;
    }
    size_t seg = 0;
    for (const char *p = path; *p; p++) {
        if (*p == '/') {
            if (seg == 0 || p[-1] == '.') {
                return false; /* empty segment, leading slash or a dot that Windows drops */
            }
            seg = 0;
        } else if (segment_char(*p, seg)) {
            seg++;
        } else {
            return false;
        }
    }
    return seg > 0 && path[strlen(path) - 1] != '.'; /* no trailing slash or dot */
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
        bool in_dir =
            len > dl + 1 + el && strncmp(path, kLayout[i].dir, dl) == 0 && path[dl] == '/';
        if (in_dir && strcmp(path + len - el, kLayout[i].ext) == 0) {
            return kLayout[i].kind;
        }
    }
    return MOTECH_ASSET_UNKNOWN;
}

int motech_pack_validate_path(const char *path) {
    return motech_pack_classify(path) == MOTECH_ASSET_UNKNOWN ? MOTECH_ERR_FORMAT : MOTECH_OK;
}

constexpr size_t MIB_BYTES = (size_t)1 << 20;
constexpr size_t IMAGE_MAX_BYTES = 32 * MIB_BYTES;
constexpr size_t SOUND_MAX_BYTES = 64 * MIB_BYTES;
constexpr size_t MUSIC_MAX_BYTES = 64 * MIB_BYTES;
constexpr size_t DATA_MAX_BYTES = 8 * MIB_BYTES;
constexpr size_t MODEL_MAX_BYTES = 64 * MIB_BYTES;
constexpr size_t TEXT_MAX_BYTES = MIB_BYTES;
constexpr size_t BINARY_MAX_BYTES = 32 * MIB_BYTES;

size_t motech_pack_max_bytes(MoTechAssetKind kind) {
    switch (kind) {
    case MOTECH_ASSET_IMAGE:
        return IMAGE_MAX_BYTES;
    case MOTECH_ASSET_SOUND:
        return SOUND_MAX_BYTES;
    case MOTECH_ASSET_MUSIC:
        return MUSIC_MAX_BYTES;
    case MOTECH_ASSET_DATA:
        return DATA_MAX_BYTES;
    case MOTECH_ASSET_MODEL:
        return MODEL_MAX_BYTES;
    case MOTECH_ASSET_TEXT:
        return TEXT_MAX_BYTES;
    case MOTECH_ASSET_BINARY:
        return BINARY_MAX_BYTES;
    case MOTECH_ASSET_UNKNOWN:
    default:
        return 0;
    }
}

constexpr unsigned BYTE_BITS = 8;
constexpr unsigned HALF_WORD_BITS = 16;
constexpr unsigned TOP_BYTE_BITS = 24;
constexpr size_t TOP_BYTE_OFF = 3;
constexpr size_t U32_BYTES = 4;
constexpr size_t TAG_BYTES = 4;

/** Reads a big endian 32 bit value. */
static uint32_t be32(const unsigned char *p) {
    return ((uint32_t)p[0] << TOP_BYTE_BITS) | ((uint32_t)p[1] << HALF_WORD_BITS) |
           ((uint32_t)p[2] << BYTE_BITS) | (uint32_t)p[TOP_BYTE_OFF];
}

/** Reads a little endian 32 bit value. */
static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << BYTE_BITS) | ((uint32_t)p[2] << HALF_WORD_BITS) |
           ((uint32_t)p[TOP_BYTE_OFF] << TOP_BYTE_BITS);
}

/* PNG: the signature, then the header chunk as length, tag, data and checksum. */
constexpr size_t PNG_SIG_BYTES = 8;
constexpr size_t PNG_IHDR_TAG_OFF = PNG_SIG_BYTES + U32_BYTES;
constexpr size_t PNG_WIDTH_OFF = PNG_IHDR_TAG_OFF + TAG_BYTES;
constexpr size_t PNG_HEIGHT_OFF = PNG_WIDTH_OFF + U32_BYTES;
constexpr uint32_t PNG_IHDR_DATA_BYTES = 13;
constexpr size_t PNG_MIN_BYTES = PNG_WIDTH_OFF + PNG_IHDR_DATA_BYTES + U32_BYTES;

/** Checks the signature and header chunk of a PNG image. */
static int check_png(const unsigned char *d, size_t n) {
    static const unsigned char sig[PNG_SIG_BYTES] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    bool unsigned_file = n < PNG_MIN_BYTES || memcmp(d, sig, PNG_SIG_BYTES) != 0;
    if (unsigned_file || be32(d + PNG_SIG_BYTES) != PNG_IHDR_DATA_BYTES ||
        memcmp(d + PNG_IHDR_TAG_OFF, "IHDR", TAG_BYTES) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    return be32(d + PNG_WIDTH_OFF) > 0 && be32(d + PNG_HEIGHT_OFF) > 0 ? MOTECH_OK
                                                                       : MOTECH_ERR_FORMAT;
}

/* WAV: the RIFF tag and size, the WAVE tag, then the format chunk. */
constexpr size_t WAV_FORM_OFF = TAG_BYTES + U32_BYTES;
constexpr size_t WAV_FMT_TAG_OFF = WAV_FORM_OFF + TAG_BYTES;
constexpr size_t WAV_FMT_LEN_OFF = WAV_FMT_TAG_OFF + TAG_BYTES;
constexpr size_t WAV_FMT_BODY_OFF = WAV_FMT_LEN_OFF + U32_BYTES;
constexpr size_t WAV_FMT_MIN_BYTES = 16;
constexpr size_t WAV_MIN_BYTES = WAV_FMT_BODY_OFF + WAV_FMT_MIN_BYTES;

/** Tells whether a file has both tags of a WAV file and room for a format chunk. */
static bool is_wav(const unsigned char *d, size_t n) {
    return n >= WAV_MIN_BYTES && memcmp(d, "RIFF", TAG_BYTES) == 0 &&
           memcmp(d + WAV_FORM_OFF, "WAVE", TAG_BYTES) == 0;
}

/** Checks that the format chunk comes first, holds its minimum size and ends inside the file. */
static int check_wav(const unsigned char *d, size_t n) {
    if (!is_wav(d, n) || memcmp(d + WAV_FMT_TAG_OFF, "fmt ", TAG_BYTES) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t chunk = le32(d + WAV_FMT_LEN_OFF);
    return chunk >= WAV_FMT_MIN_BYTES && (size_t)chunk <= n - WAV_FMT_BODY_OFF ? MOTECH_OK
                                                                               : MOTECH_ERR_FORMAT;
}

/* MIDI: the header tag, its length, then the header body. */
constexpr size_t MID_LEN_OFF = TAG_BYTES;
constexpr uint32_t MID_HEADER_BODY_BYTES = 6;
constexpr size_t MID_MIN_BYTES = MID_LEN_OFF + U32_BYTES + MID_HEADER_BODY_BYTES;

/** Checks the header tag and length of a MIDI file. */
static int check_mid(const unsigned char *d, size_t n) {
    return n >= MID_MIN_BYTES && memcmp(d, "MThd", TAG_BYTES) == 0 &&
                   be32(d + MID_LEN_OFF) == MID_HEADER_BODY_BYTES
               ? MOTECH_OK
               : MOTECH_ERR_FORMAT;
}

/* Ogg: the tag, a version of 0, flags, then at the end of the header the count of segment sizes. */
constexpr size_t OGG_VERSION_OFF = TAG_BYTES;
constexpr size_t OGG_FLAGS_OFF = OGG_VERSION_OFF + 1;
constexpr size_t OGG_SEGMENTS_OFF = 26;
constexpr size_t OGG_HEADER_BYTES = OGG_SEGMENTS_OFF + 1;
constexpr unsigned char OGG_FIRST_PAGE = 2;

/** Checks that a file starts with the first page of an Ogg stream and its segment sizes. */
static bool is_ogg(const unsigned char *d, size_t n) {
    if (n < OGG_HEADER_BYTES || memcmp(d, "OggS", TAG_BYTES) != 0) {
        return false;
    }
    bool first = d[OGG_VERSION_OFF] == 0 && (d[OGG_FLAGS_OFF] & OGG_FIRST_PAGE) != 0;
    return first && d[OGG_SEGMENTS_OFF] <= n - OGG_HEADER_BYTES;
}

/**
 * Checks the header of a song by its own tag, whatever the ending of its name. A WAV song may have
 * other chunks before its format, as music programs write them.
 */
static int check_music(const unsigned char *d, size_t n) {
    return is_ogg(d, n) || is_wav(d, n) ? MOTECH_OK : check_mid(d, n);
}

/* Binary glTF: tag, version and file size, then the length and tag of the first chunk. */
constexpr uint32_t GLB_VERSION = 2;
constexpr size_t GLB_VERSION_OFF = TAG_BYTES;
constexpr size_t GLB_SIZE_OFF = GLB_VERSION_OFF + U32_BYTES;
constexpr size_t GLB_CHUNK_LEN_OFF = GLB_SIZE_OFF + U32_BYTES;
constexpr size_t GLB_CHUNK_TAG_OFF = GLB_CHUNK_LEN_OFF + U32_BYTES;
constexpr size_t GLB_CHUNK_BODY_OFF = GLB_CHUNK_TAG_OFF + TAG_BYTES;

/** Checks that the header length is the file size and that a JSON chunk comes first. */
static int check_glb(const unsigned char *d, size_t n) {
    bool not_gltf = n < GLB_CHUNK_BODY_OFF || memcmp(d, "glTF", TAG_BYTES) != 0;
    bool misframed =
        not_gltf || le32(d + GLB_VERSION_OFF) != GLB_VERSION || le32(d + GLB_SIZE_OFF) != n;
    if (misframed || memcmp(d + GLB_CHUNK_TAG_OFF, "JSON", TAG_BYTES) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    uint32_t chunk = le32(d + GLB_CHUNK_LEN_OFF);
    return chunk > 0 && (size_t)chunk <= n - GLB_CHUNK_BODY_OFF ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

constexpr unsigned char JSON_FIRST_PRINTABLE_BYTE = 0x20;
constexpr int JSON_UNICODE_ESCAPE_DIGITS = 4;

/** The unread part of a JSON text. */
typedef struct Json {
    const unsigned char *p;
    const unsigned char *end;
} Json;

/** Steps over any run of JSON white space. */
static void skip_ws(Json *j) {
    while (j->p < j->end) {
        bool space = *j->p == ' ' || *j->p == '\t' || *j->p == '\n';
        if (!space && *j->p != '\r') {
            break;
        }
        j->p++;
    }
}

/** Tells whether a next byte exists and equals c. */
static int json_peek(const Json *j, unsigned char c) {
    return j->p < j->end && *j->p == c;
}

/** Steps over the next byte only when it equals c. */
static int json_take(Json *j, unsigned char c) {
    if (!json_peek(j, c)) {
        return 0;
    }
    j->p++;
    return 1;
}

/** Reads one value of any type at the given nesting depth. */
static int json_value(Json *j, int depth);

/** Reads one of the fixed words true, false or null. */
static int json_literal(Json *j, const char *word) {
    size_t n = strlen(word);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n) != 0) {
        return 0;
    }
    j->p += n;
    return 1;
}

/** Reads the hexadecimal digits of a unicode escape. */
static int json_hex_digits(Json *j) {
    for (int i = 0; i < JSON_UNICODE_ESCAPE_DIGITS; i++) {
        if (j->p >= j->end || !isxdigit(*j->p)) {
            return 0;
        }
        j->p++;
    }
    return 1;
}

/** Reads the part of a string escape that follows the backslash. */
static int json_escape(Json *j) {
    if (j->p >= j->end) {
        return 0;
    }
    unsigned char e = *j->p++;
    if (e == 'u') {
        return json_hex_digits(j);
    }
    return e != 0 && strchr("\"\\/bfnrt", e) != nullptr;
}

/** Reads a quoted string, starting at its opening quote. */
static int json_string(Json *j) {
    j->p++; /* opening quote */
    while (j->p < j->end) {
        unsigned char c = *j->p++;
        if (c == '"') {
            return 1;
        }
        bool refused = c < JSON_FIRST_PRINTABLE_BYTE;
        if (!refused) {
            refused = c == '\\' && !json_escape(j);
        }
        if (refused) {
            return 0;
        }
    }
    return 0;
}

/** Reads a run of decimal digits and requires at least one. */
static int digits(Json *j) {
    const unsigned char *s = j->p;
    while (j->p < j->end && isdigit(*j->p)) {
        j->p++;
    }
    return j->p > s;
}

/** Reads the optional fraction of a number. */
static int json_fraction(Json *j) {
    return !json_take(j, '.') || digits(j);
}

/** Reads the optional exponent of a number. */
static int json_exponent(Json *j) {
    if (!json_take(j, 'e') && !json_take(j, 'E')) {
        return 1;
    }
    if (!json_take(j, '+')) {
        (void)json_take(j, '-');
    }
    return digits(j);
}

/** Reads a number, whose integer part has no leading zero. */
static int json_number(Json *j) {
    (void)json_take(j, '-');
    bool whole = json_take(j, '0') || digits(j);
    return whole && json_fraction(j) && json_exponent(j);
}

/** Reads the name of an object member and the colon after it. */
static int json_key(Json *j) {
    if (!json_peek(j, '"') || !json_string(j)) {
        return 0;
    }
    skip_ws(j);
    return json_take(j, ':');
}

/** Reads one entry of an array, or of an object when keyed. */
static int json_member(Json *j, int depth, int keyed) {
    skip_ws(j);
    if (keyed && !json_key(j)) {
        return 0;
    }
    return json_value(j, depth + 1);
}

/** Reads an array or an object, starting at its opening bracket. */
static int json_container(Json *j, int depth, unsigned char close, int keyed) {
    j->p++; /* opening bracket */
    skip_ws(j);
    if (json_take(j, close)) {
        return 1;
    }
    do {
        if (!json_member(j, depth, keyed)) {
            return 0;
        }
        skip_ws(j);
    } while (json_take(j, ','));
    return json_take(j, close);
}

/** Reads one value of any type and refuses nesting past the depth limit. */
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

/** Checks that the bytes hold exactly one JSON value. */
static int check_json(const unsigned char *d, size_t n) {
    Json j = {d, d + n};
    if (!json_value(&j, 0)) {
        return MOTECH_ERR_FORMAT;
    }
    skip_ws(&j);
    return j.p == j.end ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Checks that a text asset holds no NUL byte. */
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
        return check_music(d, size);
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
