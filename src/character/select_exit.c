/* The reader and the path of motech.select-exit/1. */
#include "motech/select_exit.h"

#include <math.h>

#include "record.h"

static constexpr MoTechJsonRange PLACE = {-1000.0, 1000.0};
static constexpr MoTechJsonRange YAW = {-36000.0, 36000.0};
static constexpr MoTechJsonRange RADIUS = {0.001, 100.0};
static constexpr MoTechJsonRange SECONDS = {0.0, MOTECH_SELECT_EXIT_SECONDS_MAX};
static const char kPosition[] = "position";

/* ---- the document, from its smallest objects up ---- */

static const MoTechRecordField ROLLING_FIELDS[] = {
    {.name = "node",
     .read = motech_record_text,
     .at = offsetof(MoTechSelectExitRolling, node),
     .cap = MOTECH_SELECT_EXIT_NAME_MAX},
    {.name = "radius",
     .read = motech_record_number,
     .at = offsetof(MoTechSelectExitRolling, radius),
     .range = RADIUS},
};
static const MoTechRecord ROLLING = {ROLLING_FIELDS, 2};
static const MoTechRecordList ROLLING_LIST = {&ROLLING, 1, MOTECH_SELECT_EXIT_ROLLING_MAX,
                                              sizeof(MoTechSelectExitRolling)};

static const MoTechRecordField KEY_FIELDS[] = {
    {.name = "time",
     .read = motech_record_number,
     .at = offsetof(MoTechSelectExitKey, seconds),
     .range = SECONDS},
    {.name = kPosition,
     .read = motech_record_position,
     .at = offsetof(MoTechSelectExitKey, position),
     .range = PLACE},
    {.name = "yaw",
     .read = motech_record_number,
     .at = offsetof(MoTechSelectExitKey, yaw),
     .range = YAW},
};
static const MoTechRecord KEY = {KEY_FIELDS, 3};
static const MoTechRecordList KEY_LIST = {&KEY, 2, MOTECH_SELECT_EXIT_KEYS_MAX,
                                          sizeof(MoTechSelectExitKey)};

/** Reads the rolling parts of the prop into the exit. */
static bool read_rolling(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                         void *place) {
    MoTechSelectExit *exit = place;
    return motech_record_items(json, node, &ROLLING_LIST, exit->rolling, &exit->rolling_count);
}

static const MoTechRecordField PROP_FIELDS[] = {
    {.name = "model",
     .read = motech_record_model,
     .at = offsetof(MoTechSelectExit, prop_model),
     .cap = MOTECH_SELECT_EXIT_PATH_MAX},
    {.name = kPosition,
     .read = motech_record_position,
     .at = offsetof(MoTechSelectExit, prop_position),
     .range = PLACE},
    {.name = "rotation",
     .read = motech_record_rotation,
     .at = offsetof(MoTechSelectExit, prop_rotation)},
    {.name = "rolling", .read = read_rolling, .optional = true},
};
static const MoTechRecord PROP = {PROP_FIELDS, 4};

/** Reads the prop into the exit. */
static bool read_prop(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                      void *place) {
    return motech_record_read(json, node, &PROP, place);
}

/** Reads the path into the exit. It starts at 0 seconds and its times rise. */
static bool read_path(const MoTechJson *json, uint32_t node, const MoTechRecordField *,
                      void *place) {
    MoTechSelectExit *exit = place;
    if (!motech_record_items(json, node, &KEY_LIST, exit->keys, &exit->key_count)) {
        return false;
    }
    bool rising = !(exit->keys[0].seconds > 0.0f);
    for (size_t i = 1; i < exit->key_count; i++) {
        rising = rising && exit->keys[i].seconds > exit->keys[i - 1].seconds;
    }
    return rising;
}

static const MoTechRecordField EXIT_FIELDS[] = {
    {.name = "schema"},
    {.name = "move",
     .read = motech_record_text,
     .at = offsetof(MoTechSelectExit, move),
     .cap = MOTECH_SELECT_EXIT_NAME_MAX},
    {.name = "loop", .read = motech_record_truth, .at = offsetof(MoTechSelectExit, loop)},
    {.name = "path", .read = read_path},
    {.name = "prop", .read = read_prop, .optional = true},
};
static const MoTechRecord EXIT = {EXIT_FIELDS, 5};

int motech_select_exit_read(const void *bytes, size_t size, MoTechSelectExit *out) {
    if (bytes == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    const int status = motech_json_open(bytes, size, "motech.select-exit/1", &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechSelectExit exit = {.prop_rotation = motech_quat_identity()};
    const bool sound = motech_record_read(&file.json, 0, &EXIT, &exit);
    motech_json_close(&file);
    if (!sound) {
        return MOTECH_ERR_FORMAT;
    }
    *out = exit;
    return MOTECH_OK;
}

/* ---- the way it goes ---- */

float motech_select_exit_seconds(const MoTechSelectExit *exit) {
    return exit->keys[exit->key_count - 1].seconds;
}

MoTechSelectExitPose motech_select_exit_at(const MoTechSelectExit *exit, float seconds) {
    MoTechSelectExitPose pose = {.position = exit->keys[0].position,
                                 .yaw = exit->keys[0].yaw,
                                 .done = seconds >= motech_select_exit_seconds(exit)};
    for (size_t i = 1; i < exit->key_count && seconds > exit->keys[i - 1].seconds; i++) {
        const MoTechSelectExitKey *from = &exit->keys[i - 1];
        const MoTechSelectExitKey *to = &exit->keys[i];
        const float share = fminf((seconds - from->seconds) / (to->seconds - from->seconds), 1.0f);
        const MoTechVec3 leg = motech_vec3_sub(to->position, from->position);
        const MoTechVec3 gone = motech_vec3_scale(leg, share);
        pose.position = motech_vec3_add(from->position, gone);
        pose.yaw = from->yaw + (to->yaw - from->yaw) * share;
        pose.distance += motech_vec3_length(gone);
    }
    return pose;
}

float motech_select_exit_roll(const MoTechSelectExitRolling *part, float distance) {
    return distance / part->radius;
}
