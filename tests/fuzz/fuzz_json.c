#include <math.h>
#include <stdlib.h>

#include "fuzz.h"
#include "motech/json.h"

/* The strict JSON reader of the packs, on any bytes. */

constexpr size_t TEXT_CAP = 64;

/* The rules of one node that was read. */
static const char *broken_node(const MoTechJson *json, uint32_t at) {
    const MoTechJsonNode *node = &json->nodes[at];
    if (node->kind < MOTECH_JSON_NULL || node->kind > MOTECH_JSON_OBJECT) {
        return "a node has a kind";
    }
    if (node->at > json->size || node->size > json->size - node->at) {
        return "a node lies inside the text";
    }
    if (node->next <= at || node->next > json->count) {
        return "the next node comes later";
    }
    double number = 0.0;
    if (motech_json_number(json, at, &number) && !isfinite(number)) {
        return "a number is finite";
    }
    char text[TEXT_CAP];
    if (motech_json_text(json, at, text, sizeof text) != (text[0] != '\0')) {
        return "a text is empty exactly when it was refused";
    }
    if (motech_json_item(json, at, motech_json_count(json, at)) != MOTECH_JSON_NONE) {
        return "an array ends at its count";
    }
    return nullptr;
}

static const char *parse(const uint8_t *bytes, size_t size) {
    /* The one spare node keeps an empty text from asking for no memory. */
    MoTechJsonNode *nodes = (MoTechJsonNode *)calloc(size + 1, sizeof *nodes);
    if (nodes == nullptr) {
        abort();
    }
    MoTechJson json = {0};
    MoTechJsonRoom room = {.nodes = nodes, .count = size};
    int status = motech_json_read((const char *)bytes, size, room, &json);
    const char *broken =
        status == MOTECH_ERR_FULL ? "a text of n bytes needs at most n nodes" : nullptr;
    for (uint32_t at = 0; status == MOTECH_OK && broken == nullptr && at < json.count; at++) {
        broken = broken_node(&json, at);
    }
    free(nodes);
    return broken;
}

static const MoTechFuzzParser PARSER = {.parse = parse};
const MoTechFuzzTarget motech_fuzz_target = {.parser = &PARSER};
