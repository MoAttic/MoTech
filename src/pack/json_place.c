/* The parts that the readers of the pack documents share. */
#include "json_place.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static constexpr float UNIT_SLACK = 0.001f;
static constexpr size_t SCHEMA_CAP = 64;

/** Counts the nodes that a text can need. Each value but the first follows one of four marks. */
static size_t nodes_of(const char *text, size_t size) {
    size_t count = 1;
    for (size_t i = 0; i < size; i++) {
        const bool opens = text[i] == '[' || text[i] == '{';
        const bool parts = text[i] == ',' || text[i] == ':';
        count += opens || parts ? 1 : 0;
    }
    return count;
}

bool motech_pack_refuse(MoTechPackFault *fault, const char *format, ...) {
    if (fault == nullptr || fault->text[0] != 0) {
        return false;
    }
    va_list values;
    va_start(values, format);
    const int length = vsnprintf(fault->text, sizeof fault->text, format, values);
    va_end(values);
    if (length < 0) {
        fault->text[0] = 0;
    }
    return false;
}

/** Checks the member schema of a document. */
static int check_schema(const MoTechJson *json, const char *schema, MoTechPackFault *fault) {
    char held[SCHEMA_CAP];
    if (!motech_json_text(json, motech_json_member(json, 0, "schema"), held, sizeof held)) {
        return MOTECH_ERR_FORMAT;
    }
    if (strcmp(held, schema) == 0) {
        return MOTECH_OK;
    }
    (void)motech_pack_refuse(fault, "is %s and the game reads %s, install the pack again", held,
                             schema);
    return MOTECH_ERR_VERSION;
}

int motech_json_open(const void *bytes, size_t size, const char *schema, MoTechJsonFile *out) {
    return motech_json_open_told(bytes, size, schema, nullptr, out);
}

int motech_json_open_told(const void *bytes, size_t size, const char *schema,
                          MoTechPackFault *fault, MoTechJsonFile *out) {
    const size_t room = nodes_of(bytes, size);
    MoTechJsonNode *nodes = calloc(room, sizeof *nodes);
    if (nodes == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechJson json = {0};
    int status = motech_json_read(bytes, size, (MoTechJsonRoom){nodes, room}, &json);
    if (status == MOTECH_OK && schema != nullptr) {
        status = check_schema(&json, schema, fault);
    }
    if (status != MOTECH_OK) {
        free(nodes);
        if (schema != nullptr) {
            (void)motech_pack_refuse(fault, "not a %s document with its members and no other",
                                     schema);
        }
        return status;
    }
    *out = (MoTechJsonFile){.json = json, .nodes = nodes};
    return MOTECH_OK;
}

void motech_json_close(MoTechJsonFile *file) {
    free(file->nodes);
    *file = (MoTechJsonFile){0};
}

/** Reads a number of a range. */
static bool ranged(const MoTechJson *json, uint32_t node, MoTechJsonRange range, double *out) {
    if (!motech_json_number(json, node, out)) {
        return false;
    }
    return *out >= range.low && *out <= range.high;
}

bool motech_json_number_in(const MoTechJson *json, uint32_t node, MoTechJsonRange range,
                           float *out) {
    double value = 0.0;
    if (!ranged(json, node, range, &value)) {
        return false;
    }
    *out = (float)value;
    return true;
}

bool motech_json_whole_in(const MoTechJson *json, uint32_t node, MoTechJsonRange range,
                          int64_t *out) {
    double value = 0.0;
    if (!ranged(json, node, range, &value) || floor(value) < value) {
        return false;
    }
    *out = (int64_t)value;
    return true;
}

bool motech_json_numbers(const MoTechJson *json, uint32_t list, double most, float *out,
                         uint32_t count) {
    if (!motech_json_is(json, list, MOTECH_JSON_ARRAY) || motech_json_count(json, list) != count) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t node = motech_json_item(json, list, i);
        if (!motech_json_number_in(json, node, (MoTechJsonRange){-most, most}, &out[i])) {
            return false;
        }
    }
    return true;
}

bool motech_json_position(const MoTechJson *json, uint32_t object, double most, MoTechVec3 *out) {
    float at[MOTECH_VEC3_FLOATS];
    if (!motech_json_numbers(json, motech_json_member(json, object, "position"), most, at,
                             MOTECH_VEC3_FLOATS)) {
        return false;
    }
    *out = motech_vec3(at[0], at[1], at[2]);
    return true;
}

bool motech_json_unit(MoTechQuat turn) {
    const float squares = turn.x * turn.x + turn.y * turn.y + turn.z * turn.z + turn.w * turn.w;
    return fabsf(sqrtf(squares) - 1.0f) <= UNIT_SLACK;
}

bool motech_json_rotation(const MoTechJson *json, uint32_t object, MoTechQuat *out) {
    float turn[MOTECH_VEC4_FLOATS];
    if (!motech_json_numbers(json, motech_json_member(json, object, "rotation"), 1.0, turn,
                             MOTECH_VEC4_FLOATS)) {
        return false;
    }
    enum { X, Y, Z, W };
    *out = (MoTechQuat){turn[X], turn[Y], turn[Z], turn[W]};
    return motech_json_unit(*out);
}
