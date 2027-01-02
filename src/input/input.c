#include "motech/input.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NAME_MAX_LEN 48

/** A source bound to an action and its last value. */
typedef struct ActionBinding {
    MoTechInputSource source;
    float value;
} ActionBinding;

/** A named on or off control with its bindings and edges. */
typedef struct Action {
    int used;
    char name[NAME_MAX_LEN];
    ActionBinding bindings[MOTECH_INPUT_MAX_BINDINGS];
    size_t binding_count;
    int down;
    int pressed;
    int released;
} Action;

/** A source bound to an axis, with its scale and dead zone. */
typedef struct AxisBinding {
    MoTechInputSource source;
    float scale;
    float dead_zone;
    float value; /* last button or axis value, or motion sum this frame */
} AxisBinding;

/** A named analog control with its bindings. */
typedef struct Axis {
    int used;
    int clamp_unit;
    char name[NAME_MAX_LEN];
    AxisBinding bindings[MOTECH_INPUT_MAX_BINDINGS];
    size_t binding_count;
} Axis;

/** Every action and axis slot of one map. */
struct MoTechInputMap {
    Action actions[MOTECH_INPUT_MAX_ACTIONS];
    Axis axes[MOTECH_INPUT_MAX_AXES];
};

const MoTechInputApi *motech_input_sensors(const MoTechPluginInfo *info) {
    if (!info || info->kind != MOTECH_PLUGIN_INPUT || !info->api) {
        return nullptr;
    }
    if (info->api_size < MOTECH_TABLE_BYTES_THROUGH(MoTechInputApi, set_sensor_enabled)) {
        return nullptr;
    }
    const MoTechInputApi *api = (const MoTechInputApi *)info->api;
    return api->poll_sensor && api->set_sensor_enabled ? api : nullptr;
}

MoTechInputMap *motech_input_create(void) {
    return (MoTechInputMap *)calloc(1, sizeof(MoTechInputMap));
}

void motech_input_destroy(MoTechInputMap *map) {
    free(map);
}

/** Tells whether a name is not empty and fits a name field. */
static int name_ok(const char *name) {
    return name && *name && strlen(name) < NAME_MAX_LEN;
}

int motech_input_find_action(const MoTechInputMap *map, const char *name) {
    if (map && name) {
        for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
            if (map->actions[i].used && strcmp(map->actions[i].name, name) == 0) {
                return i;
            }
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

int motech_input_find_axis(const MoTechInputMap *map, const char *name) {
    if (map && name) {
        for (int i = 0; i < MOTECH_INPUT_MAX_AXES; i++) {
            if (map->axes[i].used && strcmp(map->axes[i].name, name) == 0) {
                return i;
            }
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

int motech_input_define_action(MoTechInputMap *map, const char *name) {
    if (!map || !name_ok(name)) {
        return MOTECH_ERR_INVALID;
    }
    int id = motech_input_find_action(map, name);
    if (id >= 0) {
        return id;
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
        if (!map->actions[i].used) {
            memset(&map->actions[i], 0, sizeof(Action));
            map->actions[i].used = 1;
            memcpy(map->actions[i].name, name, strlen(name) + 1);
            return i;
        }
    }
    return MOTECH_ERR_FULL;
}

int motech_input_define_axis(MoTechInputMap *map, const char *name, int clamp_unit) {
    if (!map || !name_ok(name)) {
        return MOTECH_ERR_INVALID;
    }
    int id = motech_input_find_axis(map, name);
    if (id >= 0) {
        return id;
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_AXES; i++) {
        if (!map->axes[i].used) {
            memset(&map->axes[i], 0, sizeof(Axis));
            map->axes[i].used = 1;
            map->axes[i].clamp_unit = clamp_unit != 0;
            memcpy(map->axes[i].name, name, strlen(name) + 1);
            return i;
        }
    }
    return MOTECH_ERR_FULL;
}

/** Tells whether the id names a defined action. */
static bool action_ok(const MoTechInputMap *map, int id) {
    bool ranged = map && id >= 0 && id < MOTECH_INPUT_MAX_ACTIONS;
    return ranged && map->actions[id].used;
}

/** Tells whether the id names a defined axis. */
static bool axis_ok(const MoTechInputMap *map, int id) {
    bool ranged = map && id >= 0 && id < MOTECH_INPUT_MAX_AXES;
    return ranged && map->axes[id].used;
}

/** Returns the action to change, or nullptr. */
static Action *action_at(MoTechInputMap *map, int id) {
    return action_ok(map, id) ? &map->actions[id] : nullptr;
}

/** Returns the axis to change, or nullptr. */
static Axis *axis_at(MoTechInputMap *map, int id) {
    return axis_ok(map, id) ? &map->axes[id] : nullptr;
}

/** Tells whether the device and type of a source are known ones. */
static int source_ok(MoTechInputSource s) {
    bool device = s.device >= MOTECH_DEVICE_KEYBOARD && s.device <= MOTECH_DEVICE_TOUCH;
    bool type = s.type >= MOTECH_INPUT_BUTTON && s.type <= MOTECH_INPUT_MOTION;
    return device && type;
}

/** Tells whether an axis can bind the source with this scale and dead zone. */
static bool axis_args_ok(MoTechInputSource source, float scale, float dead_zone) {
    bool shaped = isfinite(scale) && dead_zone >= 0.0f;
    bool planar = source.type != MOTECH_INPUT_MOTION || source.code <= MOTECH_MOTION_Y;
    return source_ok(source) && shaped && planar;
}

/** A value that a backend lost, a NaN or an infinity, reads as rest. */
static float finite_or_rest(float v) {
    return isfinite(v) ? v : 0.0f;
}

/** Holds a sum or a product of finite values in the float range. */
static float saturated(float v) {
    return fminf(fmaxf(v, -FLT_MAX), FLT_MAX);
}

/** Tells whether two sources have the same device, type and code. */
static int same_source(MoTechInputSource a, MoTechInputSource b) {
    return a.device == b.device && a.type == b.type && a.code == b.code;
}

int motech_input_bind_action(MoTechInputMap *map, int id, MoTechInputSource source) {
    Action *a = action_at(map, id);
    if (!a || !source_ok(source) || source.type == MOTECH_INPUT_MOTION) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < a->binding_count; i++) {
        if (same_source(a->bindings[i].source, source)) {
            return MOTECH_ERR_EXISTS;
        }
    }
    if (a->binding_count == MOTECH_INPUT_MAX_BINDINGS) {
        return MOTECH_ERR_FULL;
    }
    a->bindings[a->binding_count].source = source;
    a->bindings[a->binding_count].value = 0.0f;
    a->binding_count++;
    return MOTECH_OK;
}

int motech_input_clear_action(MoTechInputMap *map, int id) {
    Action *a = action_at(map, id);
    if (!a) {
        return MOTECH_ERR_INVALID;
    }
    a->binding_count = 0;
    if (a->down) {
        a->down = 0;
        a->released = 1;
    }
    return MOTECH_OK;
}

int motech_input_rebind_action(MoTechInputMap *map, int id, MoTechInputSource source) {
    if (!action_ok(map, id) || !source_ok(source) || source.type == MOTECH_INPUT_MOTION) {
        return MOTECH_ERR_INVALID;
    }
    motech_input_clear_action(map, id);
    return motech_input_bind_action(map, id, source);
}

int motech_input_bind_axis(MoTechInputMap *map, int id, MoTechInputSource source, float scale,
                           float dead_zone) {
    Axis *a = axis_at(map, id);
    if (!a || !axis_args_ok(source, scale, dead_zone)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < a->binding_count; i++) {
        if (same_source(a->bindings[i].source, source)) {
            return MOTECH_ERR_EXISTS;
        }
    }
    if (a->binding_count == MOTECH_INPUT_MAX_BINDINGS) {
        return MOTECH_ERR_FULL;
    }
    AxisBinding *b = &a->bindings[a->binding_count++];
    b->source = source;
    b->scale = scale;
    b->dead_zone = dead_zone;
    b->value = 0.0f;
    return MOTECH_OK;
}

int motech_input_clear_axis(MoTechInputMap *map, int id) {
    Axis *a = axis_at(map, id);
    if (!a) {
        return MOTECH_ERR_INVALID;
    }
    a->binding_count = 0;
    return MOTECH_OK;
}

int motech_input_rebind_axis(MoTechInputMap *map, int id, MoTechInputSource source, float scale,
                             float dead_zone) {
    if (!axis_ok(map, id) || !axis_args_ok(source, scale, dead_zone)) {
        return MOTECH_ERR_INVALID;
    }
    motech_input_clear_axis(map, id);
    return motech_input_bind_axis(map, id, source, scale, dead_zone);
}

/** Drops the motion summed on an axis in the frame that ends. */
static void reset_motion(Axis *a) {
    for (size_t j = 0; j < a->binding_count; j++) {
        if (a->bindings[j].source.type == MOTECH_INPUT_MOTION) {
            a->bindings[j].value = 0.0f;
        }
    }
}

void motech_input_begin_frame(MoTechInputMap *map) {
    if (!map) {
        return;
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
        map->actions[i].pressed = 0;
        map->actions[i].released = 0;
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_AXES; i++) {
        reset_motion(&map->axes[i]);
    }
}

/** Tells whether a value is at least half way, which counts as held. */
static int is_active(float v) {
    return fabsf(v) >= 0.5f;
}

/** Stores the value on every binding of the action that the event names. */
static void store_action_value(Action *a, const MoTechInputEvent *ev, float value) {
    const MoTechInputSource from = {ev->device, ev->type, ev->code};
    for (size_t j = 0; j < a->binding_count; j++) {
        if (same_source(a->bindings[j].source, from)) {
            a->bindings[j].value = value;
        }
    }
}

/** Sets the held state from the bindings and records the press or release edge. */
static void update_edges(Action *a) {
    int down = 0;
    for (size_t j = 0; j < a->binding_count; j++) {
        down = down || is_active(a->bindings[j].value);
    }
    if (down && !a->down) {
        a->pressed = 1;
    } else if (!down && a->down) {
        a->released = 1;
    }
    a->down = down;
}

/** Feeds one event to one axis. Motion adds up, a button or an axis keeps the last value. */
static void apply_to_axis(Axis *a, const MoTechInputEvent *ev, float value) {
    for (size_t j = 0; j < a->binding_count; j++) {
        AxisBinding *b = &a->bindings[j];
        if (b->source.device != ev->device || b->source.type != ev->type) {
            continue;
        }
        if (ev->type == MOTECH_INPUT_MOTION) {
            float delta = b->source.code == MOTECH_MOTION_X ? ev->dx : ev->dy;
            b->value = saturated(b->value + finite_or_rest(delta));
        } else if (b->source.code == ev->code) {
            b->value = value;
        }
    }
}

void motech_input_handle_event(MoTechInputMap *map, const MoTechInputEvent *ev) {
    if (!map || !ev) {
        return;
    }
    const float value = finite_or_rest(ev->value);
    for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
        Action *a = &map->actions[i];
        if (a->used) {
            store_action_value(a, ev, value);
            update_edges(a);
        }
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_AXES; i++) {
        Axis *a = &map->axes[i];
        if (a->used) {
            apply_to_axis(a, ev, value);
        }
    }
}

bool motech_input_action_down(const MoTechInputMap *map, int id) {
    return action_ok(map, id) && map->actions[id].down;
}

void motech_input_held(const MoTechInputMap *map, const int *actions, size_t count,
                       uint64_t *held) {
    if (!actions || !held) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        const size_t word = i / MOTECH_INPUT_HELD_WORD_BITS;
        const size_t bit = i % MOTECH_INPUT_HELD_WORD_BITS;
        if (bit == 0) {
            held[word] = 0;
        }
        if (motech_input_action_down(map, actions[i])) {
            held[word] |= UINT64_C(1) << bit;
        }
    }
}

bool motech_input_action_pressed(const MoTechInputMap *map, int id) {
    return action_ok(map, id) && map->actions[id].pressed;
}

bool motech_input_action_released(const MoTechInputMap *map, int id) {
    return action_ok(map, id) && map->actions[id].released;
}

float motech_input_axis_value(const MoTechInputMap *map, int id) {
    if (!axis_ok(map, id)) {
        return 0.0f;
    }
    const Axis *a = &map->axes[id];
    float sum = 0.0f;
    for (size_t j = 0; j < a->binding_count; j++) {
        const AxisBinding *b = &a->bindings[j];
        if (b->source.type != MOTECH_INPUT_MOTION && fabsf(b->value) < b->dead_zone) {
            continue;
        }
        sum = saturated(sum + saturated(b->value * b->scale));
    }
    if (a->clamp_unit) {
        if (sum < -1.0f) {
            sum = -1.0f;
        } else if (sum > 1.0f) {
            sum = 1.0f;
        }
    }
    return sum;
}

/* ---- the part of the tick state ---- */

/** What a walk over the words of a map does with them. */
typedef enum WalkMode { WALK_COUNT, WALK_SAVE, WALK_RESTORE, WALK_HASH } WalkMode;

/** A walk over every word that a later tick reads, always in the same order. */
typedef struct Walk {
    WalkMode mode;
    uint8_t *out;
    const uint8_t *in;
    size_t bytes;
    uint64_t hash;
    bool bad;
} Walk;

/** Handles one 4 byte value of the map. */
static void walk_word(Walk *w, void *value) {
    uint32_t word = 0;
    uint8_t text[sizeof(word)];
    memcpy(&word, value, sizeof(word));
    if (w->mode == WALK_SAVE) {
        motech_state_put_u32(w->out + w->bytes, word);
    } else if (w->mode == WALK_RESTORE) {
        word = motech_state_get_u32(w->in + w->bytes);
        memcpy(value, &word, sizeof(word));
    } else if (w->mode == WALK_HASH) {
        motech_state_put_u32(text, word);
        w->hash = motech_state_mix(w->hash, text, sizeof(text));
    }
    w->bytes += sizeof(word);
}

/** Handles a binding count and refuses one that has no room. */
static void walk_count(Walk *w, size_t *count) {
    uint32_t word = (uint32_t)*count;
    walk_word(w, &word);
    w->bad = w->bad || word > MOTECH_INPUT_MAX_BINDINGS;
    *count = w->bad ? 0 : word;
}

/** Handles the three words that name a source. */
static void walk_source(Walk *w, MoTechInputSource *source) {
    walk_word(w, &source->device);
    walk_word(w, &source->type);
    walk_word(w, &source->code);
}

/** Tells whether a flag word is 0 or 1. */
static bool flag_ok(int flag) {
    return flag == 0 || flag == 1;
}

/** Tells whether an earlier binding of an action has the source of binding i. */
static bool action_source_repeats(const Action *a, size_t i) {
    for (size_t k = 0; k < i; k++) {
        if (same_source(a->bindings[k].source, a->bindings[i].source)) {
            return true;
        }
    }
    return false;
}

/** Tells whether an earlier binding of an axis has the source of binding i. */
static bool axis_source_repeats(const Axis *a, size_t i) {
    for (size_t k = 0; k < i; k++) {
        if (same_source(a->bindings[k].source, a->bindings[i].source)) {
            return true;
        }
    }
    return false;
}

/** Tells whether a binding of an action has a source and a value that a map accepts, once. */
static bool action_binding_ok(const Action *a, size_t i) {
    const ActionBinding *b = &a->bindings[i];
    bool bound = source_ok(b->source) && b->source.type != MOTECH_INPUT_MOTION;
    return bound && isfinite(b->value) && !action_source_repeats(a, i);
}

/** Tells whether an action could have come from a map: flags, sources and values. It is down
 * exactly when a binding is held, and a press that is over has left its release edge. */
static bool action_state_ok(const Action *a) {
    bool ok = flag_ok(a->down) && flag_ok(a->pressed) && flag_ok(a->released);
    bool held = false;
    for (size_t i = 0; i < a->binding_count; i++) {
        ok = ok && action_binding_ok(a, i);
        held = held || is_active(a->bindings[i].value);
    }
    bool latched = !a->pressed || a->down || a->released;
    return ok && (a->down != 0) == held && latched;
}

/** Tells whether the bindings of an axis pass the checks of motech_input_bind_axis. */
static bool axis_state_ok(const Axis *a) {
    bool ok = true;
    for (size_t i = 0; i < a->binding_count; i++) {
        const AxisBinding *b = &a->bindings[i];
        bool bound = ok && axis_args_ok(b->source, b->scale, b->dead_zone);
        ok = bound && isfinite(b->value) && !axis_source_repeats(a, i);
    }
    return ok;
}

/** Handles one action. A place without a binding counts as zero. */
static void walk_action(Walk *w, Action *a) {
    walk_count(w, &a->binding_count);
    walk_word(w, &a->down);
    walk_word(w, &a->pressed);
    walk_word(w, &a->released);
    for (size_t i = 0; i < MOTECH_INPUT_MAX_BINDINGS; i++) {
        ActionBinding *b = &a->bindings[i];
        if (i >= a->binding_count) {
            *b = (ActionBinding){0};
        }
        walk_source(w, &b->source);
        walk_word(w, &b->value);
    }
    bool broken = !w->bad && w->mode == WALK_RESTORE && !action_state_ok(a);
    w->bad = w->bad || broken;
}

/** Handles one axis. A place without a binding counts as zero. */
static void walk_axis(Walk *w, Axis *a) {
    walk_count(w, &a->binding_count);
    for (size_t i = 0; i < MOTECH_INPUT_MAX_BINDINGS; i++) {
        AxisBinding *b = &a->bindings[i];
        if (i >= a->binding_count) {
            *b = (AxisBinding){0};
        }
        walk_source(w, &b->source);
        walk_word(w, &b->scale);
        walk_word(w, &b->dead_zone);
        walk_word(w, &b->value);
    }
    bool broken = !w->bad && w->mode == WALK_RESTORE && !axis_state_ok(a);
    w->bad = w->bad || broken;
}

/** Handles every action and axis that is defined. */
static void walk_map(Walk *w, MoTechInputMap *map) {
    for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
        if (map->actions[i].used) {
            walk_action(w, &map->actions[i]);
        }
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_AXES; i++) {
        if (map->axes[i].used) {
            walk_axis(w, &map->axes[i]);
        }
    }
}

/** The bytes that a map saves, which its defined actions and axes alone decide. */
static size_t map_bytes(MoTechInputMap *map) {
    Walk w = {.mode = WALK_COUNT};
    walk_map(&w, map);
    return w.bytes;
}

/** Saves the values and the bindings of a map. */
static int save_map(void *self, void *bytes, size_t capacity, size_t *size) {
    if (map_bytes(self) > capacity) {
        return MOTECH_ERR_FULL;
    }
    Walk w = {.mode = WALK_SAVE, .out = bytes};
    walk_map(&w, self);
    *size = w.bytes;
    return MOTECH_OK;
}

/** Restores the values and the bindings of a map. */
static int restore_map(void *self, const void *bytes, size_t size) {
    if (map_bytes(self) != size) {
        return MOTECH_ERR_FORMAT;
    }
    /* restored into a copy, so that a refused state changes nothing */
    MoTechInputMap next = *(const MoTechInputMap *)self;
    Walk w = {.mode = WALK_RESTORE, .in = bytes};
    walk_map(&w, &next);
    if (w.bad) {
        return MOTECH_ERR_FORMAT;
    }
    *(MoTechInputMap *)self = next;
    return MOTECH_OK;
}

/** Digests the values and the bindings of a map. */
static int hash_map(void *self, uint64_t *out) {
    Walk w = {.mode = WALK_HASH, .hash = MOTECH_STATE_HASH_START};
    walk_map(&w, self);
    *out = w.hash;
    return MOTECH_OK;
}

int motech_input_state_part(MoTechInputMap *map, MoTechStatePart *out) {
    if (!map || !out) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechStatePart){.name = "input",
                             .self = map,
                             .max_bytes = sizeof(*map),
                             .save = save_map,
                             .restore = restore_map,
                             .hash = hash_map};
    return MOTECH_OK;
}
