/* The strict JSON reader of the pack documents. */
#include "motech/json.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/** The widths and the bounds of the reader. */
enum : uint32_t { ESCAPE_DIGITS = 4, NUMBER_CAP = 64, FIRST_PRINTABLE = 0x20 };
/** The digits of an escape. The capital letters stand behind the small ones in kHexDigits. */
enum : uint32_t { HEX_BASE = 16, HEX_LETTERS = 6 };
/** The two halves of a pair of escapes, which name one character above the first plane. */
enum : uint32_t { HIGH_FIRST = 0xD800, LOW_FIRST = 0xDC00, LOW_LAST = 0xDFFF };
/** The bits that each half carries and the first character above the first plane. */
enum : uint32_t { HALF_BITS = 10, SECOND_PLANE = 0x10000 };
/** UTF-8: the most bytes, the bits of a byte that follows and its mark. */
enum : uint32_t { UTF8_MOST = 4, UTF8_BITS = 6, UTF8_MASK = 0x3F, UTF8_FOLLOWS = 0x80 };

static const char kSpace[] = " \t\r\n";
static const char kDigits[] = "0123456789";
static const char kHexDigits[] = "0123456789abcdefABCDEF";
static const char kEscapes[] = "\"\\/bfnrtu";

/** The place in the text, the nodes written so far and the first failure. */
typedef struct {
    const char *text;
    size_t size, pos;
    MoTechJsonNode *nodes;
    size_t room, count;
    uint32_t depth;
    int status;
} Reader;

/** Keeps the first failure. */
static void fail(Reader *r, int status) {
    if (r->status == MOTECH_OK) {
        r->status = status;
    }
}

/** Tells whether the next byte is one of a set. */
static bool next_is(const Reader *r, const char *set) {
    if (r->status != MOTECH_OK || r->pos >= r->size || r->text[r->pos] == 0) {
        return false;
    }
    return strchr(set, r->text[r->pos]) != nullptr;
}

/** Passes the next byte when it is one of a set. */
static bool accept(Reader *r, const char *set) {
    const bool there = next_is(r, set);
    r->pos += there ? 1 : 0;
    return there;
}

/** Passes one byte of a set, which must be there. */
static void expect(Reader *r, const char *set) {
    if (!accept(r, set)) {
        fail(r, MOTECH_ERR_FORMAT);
    }
}

/** Passes every byte of a set and returns how many there were. */
static size_t pass_all(Reader *r, const char *set) {
    const size_t start = r->pos;
    while (accept(r, set)) {
    }
    return r->pos - start;
}

/**
 * Takes the next node for a value that starts here. No value starts at the end of the text, so each
 * node has a byte of its own and a text never needs more nodes than bytes.
 */
static size_t open_node(Reader *r, MoTechJsonKind kind) {
    if (r->pos >= r->size) {
        fail(r, MOTECH_ERR_FORMAT);
    }
    if (r->status != MOTECH_OK || r->count >= r->room) {
        fail(r, MOTECH_ERR_FULL);
        return 0;
    }
    r->nodes[r->count] = (MoTechJsonNode){.kind = kind, .at = (uint32_t)r->pos};
    return r->count++;
}

/** Ends a node at this place of the text. */
static void close_node(Reader *r, size_t node) {
    if (r->status == MOTECH_OK) {
        r->nodes[node].size = (uint32_t)r->pos - r->nodes[node].at;
        r->nodes[node].next = (uint32_t)r->count;
    }
}

/** Passes what follows a backslash. */
static void read_escape(Reader *r) {
    const bool wide = next_is(r, "u");
    expect(r, kEscapes);
    for (uint32_t i = 0; wide && i < ESCAPE_DIGITS; i++) {
        expect(r, kHexDigits);
    }
}

/** Reads a string. A member name holds no escape, so equal names have equal bytes. */
static void read_string(Reader *r, bool name) {
    expect(r, "\"");
    const size_t node = open_node(r, MOTECH_JSON_STRING);
    while (r->status == MOTECH_OK && !next_is(r, "\"")) {
        const bool more = r->pos < r->size && (unsigned char)r->text[r->pos] >= FIRST_PRINTABLE;
        const bool escape = accept(r, "\\");
        const bool refused = escape && name;
        if (!more || refused) {
            fail(r, MOTECH_ERR_FORMAT);
        } else if (escape) {
            read_escape(r);
        } else {
            r->pos++;
        }
    }
    close_node(r, node);
    expect(r, "\"");
}

/** Passes digits, of which at least one must be there. */
static void read_digits(Reader *r) {
    if (pass_all(r, kDigits) == 0) {
        fail(r, MOTECH_ERR_FORMAT);
    }
}

/** Converts the text of a number node. The text of a node has no NUL, so it is copied first. */
static bool to_number(const char *text, size_t size, double *out) {
    char copy[NUMBER_CAP];
    if (size >= sizeof copy) {
        return false;
    }
    memcpy(copy, text, size);
    copy[size] = 0;
    const double value = strtod(copy, nullptr);
    if (!(fabs(value) <= DBL_MAX)) {
        return false;
    }
    *out = value;
    return true;
}

/** Reads a number in the grammar of JSON, which has no leading zero and no bare point. */
static void read_number(Reader *r) {
    const size_t node = open_node(r, MOTECH_JSON_NUMBER);
    const size_t start = r->pos;
    accept(r, "-");
    if (!accept(r, "0")) {
        read_digits(r);
    }
    if (accept(r, ".")) {
        read_digits(r);
    }
    if (accept(r, "eE")) {
        accept(r, "+-");
        read_digits(r);
    }
    close_node(r, node);
    double value = 0.0;
    if (r->status == MOTECH_OK && !to_number(r->text + start, r->pos - start, &value)) {
        fail(r, MOTECH_ERR_FORMAT);
    }
}

/** Reads one of the three words. */
static void read_word(Reader *r, const char *word, MoTechJsonKind kind) {
    const size_t node = open_node(r, kind);
    const size_t length = strlen(word);
    if (r->status != MOTECH_OK) {
        return;
    }
    if (length > r->size - r->pos || memcmp(r->text + r->pos, word, length) != 0) {
        fail(r, MOTECH_ERR_FORMAT);
        return;
    }
    r->pos += length;
    close_node(r, node);
}

/** Tells whether two string nodes hold the same bytes. */
static bool same_text(const Reader *r, const MoTechJsonNode *a, const MoTechJsonNode *b) {
    return a->size == b->size && memcmp(r->text + a->at, r->text + b->at, a->size) == 0;
}

/** Refuses an object whose newest member has the name of an earlier one. */
static void check_name(Reader *r, size_t object, size_t name) {
    size_t at = object + 1;
    while (r->status == MOTECH_OK && at < name) {
        if (same_text(r, &r->nodes[at], &r->nodes[name])) {
            fail(r, MOTECH_ERR_FORMAT);
        }
        at = r->nodes[at + 1].next;
    }
}

static void read_value(Reader *r);

/** Reads the name of a member and the colon after it. */
static void read_name(Reader *r, size_t object) {
    pass_all(r, kSpace);
    const size_t name = r->count;
    read_string(r, true);
    check_name(r, object, name);
    pass_all(r, kSpace);
    expect(r, ":");
}

/** Reads an array or an object with all that it holds. */
static void read_container(Reader *r, MoTechJsonKind kind, const char *closing) {
    const size_t node = open_node(r, kind);
    r->pos++;
    r->depth++;
    if (r->depth > MOTECH_JSON_DEPTH_MAX) {
        fail(r, MOTECH_ERR_FORMAT);
    }
    pass_all(r, kSpace);
    bool more = r->status == MOTECH_OK && !next_is(r, closing);
    while (more) {
        if (kind == MOTECH_JSON_OBJECT) {
            read_name(r, node);
        }
        read_value(r);
        r->nodes[node].count++;
        more = accept(r, ",");
    }
    expect(r, closing);
    r->depth--;
    close_node(r, node);
}

/** Reads one value and the white space around it. */
static void read_value(Reader *r) {
    pass_all(r, kSpace);
    if (next_is(r, "{")) {
        read_container(r, MOTECH_JSON_OBJECT, "}");
    } else if (next_is(r, "[")) {
        read_container(r, MOTECH_JSON_ARRAY, "]");
    } else if (next_is(r, "\"")) {
        read_string(r, false);
    } else if (next_is(r, "t")) {
        read_word(r, "true", MOTECH_JSON_BOOL);
    } else if (next_is(r, "f")) {
        read_word(r, "false", MOTECH_JSON_BOOL);
    } else if (next_is(r, "n")) {
        read_word(r, "null", MOTECH_JSON_NULL);
    } else {
        read_number(r);
    }
    pass_all(r, kSpace);
}

int motech_json_read(const char *text, size_t size, MoTechJsonRoom room, MoTechJson *out) {
    const bool lent = text != nullptr && room.nodes != nullptr;
    if (!lent || out == nullptr || size > UINT32_MAX) {
        return MOTECH_ERR_INVALID;
    }
    Reader r = {.text = text, .size = size, .nodes = room.nodes, .room = room.count};
    read_value(&r);
    if (r.pos != size) {
        fail(&r, MOTECH_ERR_FORMAT);
    }
    if (r.status == MOTECH_OK) {
        *out = (MoTechJson){.text = text, .size = size, .nodes = room.nodes, .count = r.count};
    }
    return r.status;
}

bool motech_json_is(const MoTechJson *json, uint32_t node, MoTechJsonKind kind) {
    return node < json->count && json->nodes[node].kind == kind;
}

uint32_t motech_json_count(const MoTechJson *json, uint32_t node) {
    return node < json->count ? json->nodes[node].count : 0;
}

/** Tells whether a string node holds exactly a text. */
static bool node_says(const MoTechJson *json, uint32_t node, const char *text) {
    const MoTechJsonNode *held = &json->nodes[node];
    return held->size == strlen(text) && memcmp(json->text + held->at, text, held->size) == 0;
}

uint32_t motech_json_member(const MoTechJson *json, uint32_t object, const char *name) {
    if (!motech_json_is(json, object, MOTECH_JSON_OBJECT)) {
        return MOTECH_JSON_NONE;
    }
    uint32_t at = object + 1;
    for (uint32_t i = 0; i < json->nodes[object].count; i++) {
        if (node_says(json, at, name)) {
            return at + 1;
        }
        at = json->nodes[at + 1].next;
    }
    return MOTECH_JSON_NONE;
}

uint32_t motech_json_item(const MoTechJson *json, uint32_t array, uint32_t index) {
    if (!motech_json_is(json, array, MOTECH_JSON_ARRAY) || index >= json->nodes[array].count) {
        return MOTECH_JSON_NONE;
    }
    uint32_t at = array + 1;
    for (uint32_t i = 0; i < index; i++) {
        at = json->nodes[at].next;
    }
    return at;
}

bool motech_json_number(const MoTechJson *json, uint32_t node, double *out) {
    if (!motech_json_is(json, node, MOTECH_JSON_NUMBER)) {
        return false;
    }
    return to_number(json->text + json->nodes[node].at, json->nodes[node].size, out);
}

bool motech_json_bool(const MoTechJson *json, uint32_t node, bool *out) {
    if (!motech_json_is(json, node, MOTECH_JSON_BOOL)) {
        return false;
    }
    *out = json->text[json->nodes[node].at] == 't';
    return true;
}

/** A place in the text of a string whose escapes the reader found well formed. */
typedef struct {
    const char *at, *end;
} Letters;

/** Reads the four digits of an escape. */
static uint32_t read_unit(Letters *from) {
    uint32_t unit = 0;
    for (uint32_t i = 0; i < ESCAPE_DIGITS; i++, from->at++) {
        const uint32_t place = (uint32_t)(strchr(kHexDigits, *from->at) - kHexDigits);
        unit = unit * HEX_BASE + (place < HEX_BASE ? place : place - HEX_LETTERS);
    }
    return unit;
}

/** Reads the character of a wide escape, which may take two of them. Gives 0 for half a pair. */
static uint32_t read_wide(Letters *from) {
    static const char next[] = "\\u";
    const size_t mark = sizeof next - 1;
    const uint32_t high = read_unit(from);
    if (high < HIGH_FIRST || high > LOW_LAST) {
        return high;
    }
    const bool more = (size_t)(from->end - from->at) >= mark + ESCAPE_DIGITS;
    if (high >= LOW_FIRST || !more || memcmp(from->at, next, mark) != 0) {
        return 0;
    }
    from->at += mark;
    const uint32_t low = read_unit(from);
    if (low < LOW_FIRST || low > LOW_LAST) {
        return 0;
    }
    return SECOND_PLANE + ((high - HIGH_FIRST) << HALF_BITS) + (low - LOW_FIRST);
}

/** Writes a character in UTF-8 and returns its bytes. */
static size_t put_utf8(uint32_t code, char out[UTF8_MOST]) {
    static const uint32_t past[] = {0x80, 0x800, SECOND_PLANE};
    static const uint32_t marks[] = {0, 0xC0, 0xE0, 0xF0};
    size_t follow = 0;
    while (follow < sizeof past / sizeof past[0] && code >= past[follow]) {
        follow++;
    }
    for (size_t i = follow; i > 0; i--) {
        out[i] = (char)(UTF8_FOLLOWS | (code & UTF8_MASK));
        code >>= UTF8_BITS;
    }
    out[0] = (char)(marks[follow] | code);
    return follow + 1;
}

/** Reads one letter. Returns its bytes, 0 for one that no text may hold. */
static size_t read_letter(Letters *from, char out[UTF8_MOST]) {
    out[0] = *from->at++;
    if (out[0] != '\\') {
        return 1;
    }
    out[0] = *from->at++;
    if (out[0] == 'u') {
        const uint32_t code = read_wide(from);
        return code < FIRST_PRINTABLE ? 0 : put_utf8(code, out);
    }
    /* The other escapes name control characters. */
    return strchr("\"\\/", out[0]) != nullptr ? 1 : 0;
}

bool motech_json_text(const MoTechJson *json, uint32_t node, char *out, size_t cap) {
    if (cap == 0) {
        return false;
    }
    out[0] = 0;
    if (!motech_json_is(json, node, MOTECH_JSON_STRING)) {
        return false;
    }
    const MoTechJsonNode *held = &json->nodes[node];
    Letters from = {json->text + held->at, json->text + held->at + held->size};
    size_t used = 0;
    while (from.at < from.end) {
        char letter[UTF8_MOST];
        const size_t size = read_letter(&from, letter);
        if (size == 0 || size >= cap - used) {
            out[0] = 0;
            return false;
        }
        memcpy(out + used, letter, size);
        used += size;
    }
    out[used] = 0;
    return used > 0;
}

bool motech_json_has_only(const MoTechJson *json, uint32_t object,
                          const MoTechJsonMembers *members) {
    if (!motech_json_is(json, object, MOTECH_JSON_OBJECT)) {
        return false;
    }
    uint32_t known = 0;
    for (size_t i = 0; i < members->count; i++) {
        const bool there = motech_json_member(json, object, members->names[i]) != MOTECH_JSON_NONE;
        if (!there && i < members->required) {
            return false;
        }
        known += there ? 1 : 0;
    }
    return known == json->nodes[object].count;
}
