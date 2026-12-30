/* The reader and the path of motech.select-exit/1. */
#include "motech/select_exit.h"

#include <math.h>
#include <string.h>

#include "json_place.h"
#include "motech/pack.h"

/** The bounds of the numbers of a file. */
static constexpr double PLACE_MOST = 1000.0;
static constexpr double YAW_MOST = 36000.0;
static constexpr double RADIUS_LEAST = 0.001;
static constexpr double RADIUS_MOST = 100.0;
static constexpr size_t LEAST_KEYS = 2;

static const char kSchema[] = "motech.select-exit/1";
static const char kPosition[] = "position";
static const char kModelEnding[] = ".glb";

/** Reads one rolling part. */
static bool read_part(const MoTechJson *json, uint32_t node, MoTechSelectExitRolling *out) {
    static const char *const names[] = {"node", "radius"};
    static const MoTechJsonMembers members = {names, 2, 2};
    if (!motech_json_has_only(json, node, &members)) {
        return false;
    }
    const uint32_t radius = motech_json_member(json, node, "radius");
    return motech_json_text(json, motech_json_member(json, node, "node"), out->node,
                            sizeof out->node) &&
           motech_json_number_in(json, radius, (MoTechJsonRange){RADIUS_LEAST, RADIUS_MOST},
                                 &out->radius);
}

/** Reads the optional list of rolling parts. */
static bool read_rolling(const MoTechJson *json, uint32_t prop, MoTechSelectExit *out) {
    const uint32_t list = motech_json_member(json, prop, "rolling");
    if (list == MOTECH_JSON_NONE) {
        return true;
    }
    out->rolling_count = motech_json_count(json, list);
    const bool counted =
        out->rolling_count > 0 && out->rolling_count <= MOTECH_SELECT_EXIT_ROLLING_MAX;
    if (!counted || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return false;
    }
    for (uint32_t i = 0; i < out->rolling_count; i++) {
        if (!read_part(json, motech_json_item(json, list, i), &out->rolling[i])) {
            return false;
        }
    }
    return true;
}

/** Tells whether a path names a model of a pack. */
static bool model_path(const char *path) {
    const size_t length = strlen(path);
    const size_t ending = sizeof kModelEnding - 1;
    return motech_pack_classify(path) == MOTECH_ASSET_MODEL && length > ending &&
           strcmp(path + length - ending, kModelEnding) == 0;
}

/** Reads the optional prop. */
static bool read_prop(const MoTechJson *json, MoTechSelectExit *out) {
    static const char *const names[] = {"model", kPosition, "rotation", "rolling"};
    static const MoTechJsonMembers members = {names, 4, 3};
    const uint32_t prop = motech_json_member(json, 0, "prop");
    if (prop == MOTECH_JSON_NONE) {
        return true;
    }
    if (!motech_json_has_only(json, prop, &members)) {
        return false;
    }
    const uint32_t model = motech_json_member(json, prop, "model");
    const bool named = motech_json_text(json, model, out->prop_model, sizeof out->prop_model) &&
                       model_path(out->prop_model);
    const bool placed = motech_json_position(json, prop, PLACE_MOST, &out->prop_position) &&
                        motech_json_rotation(json, prop, &out->prop_rotation);
    return named && placed && read_rolling(json, prop, out);
}

/** Reads one key of the path. */
static bool read_key(const MoTechJson *json, uint32_t node, MoTechSelectExitKey *out) {
    static const char *const names[] = {"time", kPosition, "yaw"};
    static const MoTechJsonMembers members = {names, 3, 3};
    if (!motech_json_has_only(json, node, &members)) {
        return false;
    }
    const uint32_t time = motech_json_member(json, node, "time");
    const uint32_t yaw = motech_json_member(json, node, "yaw");
    const bool timed = motech_json_number_in(
        json, time, (MoTechJsonRange){0.0, MOTECH_SELECT_EXIT_SECONDS_MAX}, &out->seconds);
    return timed && motech_json_position(json, node, PLACE_MOST, &out->position) &&
           motech_json_number_in(json, yaw, (MoTechJsonRange){-YAW_MOST, YAW_MOST}, &out->yaw);
}

/** Tells whether a key stands where the path needs it: the first at 0 and each after the last. */
static bool in_order(const MoTechSelectExitKey *keys, size_t index) {
    if (index == 0) {
        return !(keys[0].seconds > 0.0f);
    }
    return keys[index].seconds > keys[index - 1].seconds;
}

/** Reads the path. */
static bool read_path(const MoTechJson *json, MoTechSelectExit *out) {
    const uint32_t list = motech_json_member(json, 0, "path");
    out->key_count = motech_json_count(json, list);
    const bool counted =
        out->key_count >= LEAST_KEYS && out->key_count <= MOTECH_SELECT_EXIT_KEYS_MAX;
    if (!counted || !motech_json_is(json, list, MOTECH_JSON_ARRAY)) {
        return false;
    }
    for (uint32_t i = 0; i < out->key_count; i++) {
        const uint32_t node = motech_json_item(json, list, i);
        if (!read_key(json, node, &out->keys[i]) || !in_order(out->keys, i)) {
            return false;
        }
    }
    return true;
}

/** Reads the members of the document. */
static int read_document(const MoTechJson *json, MoTechSelectExit *out) {
    static const char *const names[] = {"schema", "move", "loop", "path", "prop"};
    static const MoTechJsonMembers members = {names, 5, 4};
    if (!motech_json_has_only(json, 0, &members)) {
        return MOTECH_ERR_FORMAT;
    }
    const uint32_t move = motech_json_member(json, 0, "move");
    const bool played = motech_json_text(json, move, out->move, sizeof out->move) &&
                        motech_json_bool(json, motech_json_member(json, 0, "loop"), &out->loop);
    const bool whole = played && read_prop(json, out) && read_path(json, out);
    return whole ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

int motech_select_exit_read(const void *bytes, size_t size, MoTechSelectExit *out) {
    if (bytes == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechJsonFile file;
    int status = motech_json_open(bytes, size, kSchema, &file);
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechSelectExit read = {.prop_rotation = {0.0f, 0.0f, 0.0f, 1.0f}};
    status = read_document(&file.json, &read);
    motech_json_close(&file);
    if (status == MOTECH_OK) {
        *out = read;
    }
    return status;
}

float motech_select_exit_seconds(const MoTechSelectExit *exit) {
    return exit->keys[exit->key_count - 1].seconds;
}

/** The value a share of the way from one number to another. */
static float between(float from, float to, float share) {
    return from + (to - from) * share;
}

MoTechSelectExitPose motech_select_exit_at(const MoTechSelectExit *exit, float seconds) {
    const MoTechSelectExitKey *from = &exit->keys[0];
    MoTechSelectExitPose pose = {.position = from->position, .yaw = from->yaw};
    for (size_t i = 1; i < exit->key_count && seconds > from->seconds; i++) {
        const MoTechSelectExitKey *to = &exit->keys[i];
        const float share = fminf((seconds - from->seconds) / (to->seconds - from->seconds), 1.0f);
        const MoTechVec3 way =
            motech_vec3_scale(motech_vec3_sub(to->position, from->position), share);
        pose.position = motech_vec3_add(from->position, way);
        pose.yaw = between(from->yaw, to->yaw, share);
        pose.distance += motech_vec3_length(way);
        from = to;
    }
    pose.done = seconds >= motech_select_exit_seconds(exit);
    return pose;
}

float motech_select_exit_roll(const MoTechSelectExitRolling *part, float distance) {
    return distance / part->radius;
}
