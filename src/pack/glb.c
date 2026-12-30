/* The container of a glTF binary file. */
#include "glb.h"

#include <string.h>

/** The marks and the places of the container, and the component types of glTF. */
enum : uint32_t {
    WORD_BYTES = 4,
    BYTE_BITS = 8,
    HEAD_BYTES = 12,
    CHUNK_BYTES = 8,
    VERSION_AT = 4,
    LENGTH_AT = 8,
    MAGIC = 0x46546c67,
    VERSION = 2,
    JSON_CHUNK = 0x4e4f534a,
    BINARY_CHUNK = 0x004e4942,
    FORM_I8 = 5120,
    FORM_U8 = 5121,
    FORM_I16 = 5122,
    FORM_U16 = 5123,
    FORM_U32 = 5125,
    FORM_F32 = 5126,
    MATRIX_WIDTH = 16
};

static constexpr float I8_MOST = 127.0f;
static constexpr float U8_MOST = 255.0f;
static constexpr float I16_MOST = 32767.0f;
static constexpr float U16_MOST = 65535.0f;
static constexpr size_t WORD_CAP = 16;

/** Reads a little endian number of some bytes. */
static uint32_t number_at(const uint8_t *bytes, uint32_t size) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < size; i++) {
        value |= (uint32_t)bytes[i] << (i * BYTE_BITS);
    }
    return value;
}

/** One chunk of the container. */
typedef struct {
    const uint8_t *bytes;
    size_t size;
} Part;

/** Takes the chunk of a kind at a place and moves the place past it. */
static bool take_chunk(const Part *whole, size_t *at, uint32_t kind, Part *out) {
    if (whole->size - *at < CHUNK_BYTES) {
        return false;
    }
    const size_t size = number_at(whole->bytes + *at, WORD_BYTES);
    const uint32_t found = number_at(whole->bytes + *at + WORD_BYTES, WORD_BYTES);
    if (found != kind || size > whole->size - *at - CHUNK_BYTES) {
        return false;
    }
    *out = (Part){whole->bytes + *at + CHUNK_BYTES, size};
    *at += CHUNK_BYTES + size;
    return true;
}

/** Tells whether the head of the container is that of a whole version 2 file. */
static bool head_valid(const Part *whole) {
    if (whole->size < HEAD_BYTES || number_at(whole->bytes, WORD_BYTES) != MAGIC) {
        return false;
    }
    return number_at(whole->bytes + VERSION_AT, WORD_BYTES) == VERSION &&
           number_at(whole->bytes + LENGTH_AT, WORD_BYTES) == whole->size;
}

int motech_glb_open(const void *bytes, size_t size, MoTechGlb *out) {
    const Part whole = {bytes, size};
    size_t at = HEAD_BYTES;
    Part document = {0};
    Part binary = {0};
    if (!head_valid(&whole) || !take_chunk(&whole, &at, JSON_CHUNK, &document)) {
        return MOTECH_ERR_FORMAT;
    }
    if (at < size && !take_chunk(&whole, &at, BINARY_CHUNK, &binary)) {
        return MOTECH_ERR_FORMAT;
    }
    MoTechGlb glb = {.bytes = binary.bytes, .size = binary.size};
    const int status = motech_json_open(document.bytes, document.size, nullptr, &glb.file);
    if (status != MOTECH_OK) {
        return status;
    }
    const uint32_t needs = motech_json_member(&glb.file.json, 0, "extensionsRequired");
    if (motech_json_count(&glb.file.json, needs) > 0) {
        motech_glb_close(&glb);
        return MOTECH_ERR_UNSUPPORTED;
    }
    *out = glb;
    return MOTECH_OK;
}

void motech_glb_close(MoTechGlb *glb) {
    motech_json_close(&glb->file);
    *glb = (MoTechGlb){0};
}

uint32_t motech_glb_entry(const MoTechGlb *glb, const char *list, int64_t index) {
    const uint32_t node = motech_json_member(&glb->file.json, 0, list);
    const bool inside = index >= 0 && index < motech_json_count(&glb->file.json, node);
    return inside ? motech_json_item(&glb->file.json, node, (uint32_t)index) : MOTECH_JSON_NONE;
}

bool motech_glb_index(const MoTechGlb *glb, uint32_t object, const char *name, const char *list,
                      int64_t *out) {
    const uint32_t node = motech_json_member(&glb->file.json, object, name);
    if (!motech_json_whole_in(&glb->file.json, node, (MoTechJsonRange){0.0, INT32_MAX}, out)) {
        return false;
    }
    return motech_glb_entry(glb, list, *out) != MOTECH_JSON_NONE;
}

/** Reads a whole number that may be left out, which then is 0. */
static bool optional(const MoTechGlb *glb, uint32_t object, const char *name, int64_t *out) {
    const uint32_t node = motech_json_member(&glb->file.json, object, name);
    *out = 0;
    return node == MOTECH_JSON_NONE ||
           motech_json_whole_in(&glb->file.json, node, (MoTechJsonRange){0.0, INT32_MAX}, out);
}

/** The bytes of a component type, 0 for one that glTF does not have. */
static uint32_t form_bytes(uint32_t form) {
    switch (form) {
    case FORM_I8:
    case FORM_U8:
        return 1;
    case FORM_I16:
    case FORM_U16:
        return 2;
    case FORM_U32:
    case FORM_F32:
        return WORD_BYTES;
    default:
        return 0;
    }
}

/** The numbers of an element of a type, 0 for one that is not read. */
static uint32_t type_width(const char *type) {
    static const struct {
        const char *type;
        uint32_t width;
    } known[] = {{"SCALAR", 1},
                 {"VEC2", 2},
                 {"VEC3", MOTECH_VEC3_FLOATS},
                 {"VEC4", MOTECH_VEC4_FLOATS},
                 {"MAT4", MATRIX_WIDTH}};
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (strcmp(known[i].type, type) == 0) {
            return known[i].width;
        }
    }
    return 0;
}

/** Reads the layout of an accessor: its count, its form and its width. */
static bool read_layout(const MoTechGlb *glb, uint32_t entry, MoTechGlbNumbers *out) {
    const MoTechJson *json = &glb->file.json;
    const MoTechJsonRange some = {1.0, INT32_MAX};
    const uint32_t normalized = motech_json_member(json, entry, "normalized");
    int64_t count = 0;
    int64_t form = 0;
    char type[WORD_CAP];
    if (!motech_json_whole_in(json, motech_json_member(json, entry, "count"), some, &count) ||
        !motech_json_whole_in(json, motech_json_member(json, entry, "componentType"), some,
                              &form)) {
        return false;
    }
    if (!motech_json_text(json, motech_json_member(json, entry, "type"), type, sizeof type)) {
        return false;
    }
    *out = (MoTechGlbNumbers){
        .count = (size_t)count, .width = type_width(type), .form = (uint32_t)form};
    const bool marked =
        normalized == MOTECH_JSON_NONE || motech_json_bool(json, normalized, &out->normalized);
    return marked && out->width != 0 && form_bytes(out->form) != 0;
}

/** Finds the bytes of a view of the one buffer. */
static bool open_view(const MoTechGlb *glb, uint32_t view, Part *out, int64_t *stride) {
    const MoTechJson *json = &glb->file.json;
    const uint32_t length = motech_json_member(json, view, "byteLength");
    int64_t buffer = 0;
    int64_t start = 0;
    int64_t size = 0;
    if (!optional(glb, view, "buffer", &buffer) || !optional(glb, view, "byteOffset", &start)) {
        return false;
    }
    if (!motech_json_whole_in(json, length, (MoTechJsonRange){1.0, INT32_MAX}, &size) ||
        !optional(glb, view, "byteStride", stride)) {
        return false;
    }
    const bool inside = (size_t)start <= glb->size && (size_t)size <= glb->size - (size_t)start;
    if (buffer != 0 || !inside) {
        return false;
    }
    *out = (Part){glb->bytes + start, (size_t)size};
    return true;
}

int motech_glb_numbers(const MoTechGlb *glb, int64_t accessor, MoTechGlbNumbers *out) {
    const uint32_t entry = motech_glb_entry(glb, "accessors", accessor);
    int64_t view = 0;
    int64_t start = 0;
    int64_t stride = 0;
    Part bytes = {0};
    if (motech_json_member(&glb->file.json, entry, "sparse") != MOTECH_JSON_NONE) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (entry == MOTECH_JSON_NONE || !read_layout(glb, entry, out) ||
        !motech_glb_index(glb, entry, "bufferView", "bufferViews", &view)) {
        return MOTECH_ERR_FORMAT;
    }
    if (!optional(glb, entry, "byteOffset", &start) ||
        !open_view(glb, motech_glb_entry(glb, "bufferViews", view), &bytes, &stride)) {
        return MOTECH_ERR_FORMAT;
    }
    const size_t element = (size_t)out->width * form_bytes(out->form);
    out->stride = stride == 0 ? element : (size_t)stride;
    if (out->stride < element || (size_t)start > bytes.size) {
        return MOTECH_ERR_FORMAT;
    }
    const size_t room = bytes.size - (size_t)start;
    if (element > room || out->count - 1 > (room - element) / out->stride) {
        return MOTECH_ERR_FORMAT;
    }
    out->at = bytes.bytes + start;
    return MOTECH_OK;
}

/** Reads the raw bits of one number. */
static uint32_t raw(const MoTechGlbNumbers *numbers, size_t element, uint32_t part) {
    const uint32_t size = form_bytes(numbers->form);
    return number_at(numbers->at + element * numbers->stride + (size_t)part * size, size);
}

float motech_glb_float(const MoTechGlbNumbers *numbers, size_t element, uint32_t part) {
    const uint32_t bits = raw(numbers, element, part);
    float value = 0.0f;
    float most = 1.0f;
    switch (numbers->form) {
    case FORM_F32:
        memcpy(&value, &bits, sizeof value);
        return value;
    case FORM_I8:
        value = (float)(int8_t)bits;
        most = I8_MOST;
        break;
    case FORM_I16:
        value = (float)(int16_t)bits;
        most = I16_MOST;
        break;
    case FORM_U8:
        value = (float)bits;
        most = U8_MOST;
        break;
    case FORM_U16:
        value = (float)bits;
        most = U16_MOST;
        break;
    default:
        return (float)bits;
    }
    if (!numbers->normalized) {
        return value;
    }
    return value < -most ? -1.0f : value / most;
}

uint32_t motech_glb_whole(const MoTechGlbNumbers *numbers, size_t element, uint32_t part) {
    const bool plain = numbers->form == FORM_U8 || numbers->form == FORM_U16;
    return plain || numbers->form == FORM_U32 ? raw(numbers, element, part) : 0;
}
