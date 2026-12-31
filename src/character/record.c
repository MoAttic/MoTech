/* The one reader of the objects that the character documents hold. */
#include "record.h"

#include "motech/pack.h"

bool motech_record_holds(const MoTechJson *json, uint32_t object, const MoTechRecord *record,
                         uint32_t beside) {
    uint32_t held = beside;
    for (size_t i = 0; i < record->count; i++) {
        const MoTechRecordField *field = &record->fields[i];
        if (motech_json_member(json, object, field->name) != MOTECH_JSON_NONE) {
            held++;
        } else if (!field->optional) {
            return false;
        }
    }
    /* No name stands twice in an object, so equal counts leave no room for an unknown one. */
    return motech_json_is(json, object, MOTECH_JSON_OBJECT) &&
           motech_json_count(json, object) == held;
}

size_t motech_record_fill(const MoTechJson *json, uint32_t object, const MoTechRecord *record,
                          void *out) {
    for (size_t i = 0; i < record->count; i++) {
        const MoTechRecordField *field = &record->fields[i];
        const uint32_t node = motech_json_member(json, object, field->name);
        const bool absent = node == MOTECH_JSON_NONE;
        if (absent && !field->optional) {
            return i;
        }
        const bool wanted = !absent && field->read != nullptr;
        if (wanted && !field->read(json, node, field, (uint8_t *)out + field->at)) {
            return i;
        }
    }
    return record->count;
}

bool motech_record_read(const MoTechJson *json, uint32_t object, const MoTechRecord *record,
                        void *out) {
    return motech_record_holds(json, object, record, 0) &&
           motech_record_fill(json, object, record, out) == record->count;
}

bool motech_record_items(const MoTechJson *json, uint32_t node, const MoTechRecordList *list,
                         void *items, size_t *count) {
    const uint32_t held = motech_json_count(json, node);
    const bool counted = held >= list->least && held <= list->most;
    if (!counted || !motech_json_is(json, node, MOTECH_JSON_ARRAY)) {
        return false;
    }
    for (uint32_t i = 0; i < held; i++) {
        void *item = (uint8_t *)items + i * list->stride;
        if (!motech_record_read(json, motech_json_item(json, node, i), list->item, item)) {
            return false;
        }
    }
    *count = held;
    return true;
}

bool motech_record_text(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                        void *place) {
    return motech_json_text(json, node, place, field->cap);
}

bool motech_record_model(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                         void *place) {
    return motech_json_text(json, node, place, field->cap) &&
           motech_pack_classify(place) == MOTECH_ASSET_MODEL;
}

bool motech_record_truth(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                         void *place) {
    return motech_json_bool(json, node, place);
}

bool motech_record_number(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                          void *place) {
    return motech_json_number_in(json, node, field->range, place);
}

bool motech_record_whole(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                         void *place) {
    int64_t value = 0;
    if (!motech_json_whole_in(json, node, field->range, &value)) {
        return false;
    }
    int32_t *out = place;
    *out = (int32_t)value;
    return true;
}

bool motech_record_position(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                            void *place) {
    float at[MOTECH_VEC3_FLOATS];
    if (!motech_json_numbers(json, node, field->range.high, at, MOTECH_VEC3_FLOATS)) {
        return false;
    }
    MoTechVec3 *out = place;
    *out = motech_vec3(at[0], at[1], at[2]);
    return true;
}

bool motech_record_rotation(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                            void *place) {
    enum { X, Y, Z, W };
    float turn[MOTECH_VEC4_FLOATS];
    if (!motech_json_numbers(json, node, 1.0, turn, MOTECH_VEC4_FLOATS)) {
        return false;
    }
    MoTechQuat *out = place;
    *out = motech_quat(turn[X], turn[Y], turn[Z], turn[W]);
    return motech_json_unit(*out);
}
