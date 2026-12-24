#include "motech/input.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NAME_MAX_LEN 48

typedef struct ActionBinding {
    MoTechInputSource source;
    float value;
} ActionBinding;

typedef struct Action {
    int used;
    char name[NAME_MAX_LEN];
    ActionBinding bindings[MOTECH_INPUT_MAX_BINDINGS];
    size_t binding_count;
    int down;
    int pressed;
    int released;
} Action;

typedef struct AxisBinding {
    MoTechInputSource source;
    float scale;
    float dead_zone;
    float value; /* last button or axis value, or motion sum this frame */
} AxisBinding;

typedef struct Axis {
    int used;
    int clamp_unit;
    char name[NAME_MAX_LEN];
    AxisBinding bindings[MOTECH_INPUT_MAX_BINDINGS];
    size_t binding_count;
} Axis;

struct MoTechInputMap {
    Action actions[MOTECH_INPUT_MAX_ACTIONS];
    Axis axes[MOTECH_INPUT_MAX_AXES];
};

MoTechInputMap *motech_input_create(void) {
    return (MoTechInputMap *)calloc(1, sizeof(MoTechInputMap));
}

void motech_input_destroy(MoTechInputMap *map) {
    free(map);
}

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

static const Action *action_get(const MoTechInputMap *map, int id) {
    return map && id >= 0 && id < MOTECH_INPUT_MAX_ACTIONS && map->actions[id].used
               ? &map->actions[id]
               : nullptr;
}

static const Axis *axis_get(const MoTechInputMap *map, int id) {
    return map && id >= 0 && id < MOTECH_INPUT_MAX_AXES && map->axes[id].used ? &map->axes[id]
                                                                              : nullptr;
}

static Action *action_at(MoTechInputMap *map, int id) {
    return map && id >= 0 && id < MOTECH_INPUT_MAX_ACTIONS && map->actions[id].used
               ? &map->actions[id]
               : nullptr;
}

static Axis *axis_at(MoTechInputMap *map, int id) {
    return map && id >= 0 && id < MOTECH_INPUT_MAX_AXES && map->axes[id].used ? &map->axes[id]
                                                                              : nullptr;
}

static int source_ok(MoTechInputSource s) {
    return s.device >= MOTECH_DEVICE_KEYBOARD && s.device <= MOTECH_DEVICE_TOUCH &&
           s.type >= MOTECH_INPUT_BUTTON && s.type <= MOTECH_INPUT_MOTION;
}

/** Tells whether an axis can bind the source with this scale and dead zone. */
static bool axis_args_ok(MoTechInputSource source, float scale, float dead_zone) {
    return source_ok(source) && isfinite(scale) && dead_zone >= 0.0f;
}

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
    if (!action_at(map, id) || !source_ok(source) || source.type == MOTECH_INPUT_MOTION) {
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
    if (!axis_at(map, id) || !axis_args_ok(source, scale, dead_zone)) {
        return MOTECH_ERR_INVALID;
    }
    motech_input_clear_axis(map, id);
    return motech_input_bind_axis(map, id, source, scale, dead_zone);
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
        Axis *a = &map->axes[i];
        for (size_t j = 0; j < a->binding_count; j++) {
            if (a->bindings[j].source.type == MOTECH_INPUT_MOTION) {
                a->bindings[j].value = 0.0f;
            }
        }
    }
}

static int is_active(float v) {
    return fabsf(v) >= 0.5f;
}

void motech_input_handle_event(MoTechInputMap *map, const MoTechInputEvent *ev) {
    if (!map || !ev) {
        return;
    }
    for (int i = 0; i < MOTECH_INPUT_MAX_ACTIONS; i++) {
        Action *a = &map->actions[i];
        if (!a->used) {
            continue;
        }
        for (size_t j = 0; j < a->binding_count; j++) {
            MoTechInputSource s = a->bindings[j].source;
            if (s.device == ev->device && s.type == ev->type && s.code == ev->code) {
                a->bindings[j].value = ev->value;
            }
        }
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
    for (int i = 0; i < MOTECH_INPUT_MAX_AXES; i++) {
        Axis *a = &map->axes[i];
        if (!a->used) {
            continue;
        }
        for (size_t j = 0; j < a->binding_count; j++) {
            AxisBinding *b = &a->bindings[j];
            if (b->source.device != ev->device || b->source.type != ev->type) {
                continue;
            }
            if (ev->type == MOTECH_INPUT_MOTION) {
                b->value += b->source.code == MOTECH_MOTION_X ? ev->dx : ev->dy;
            } else if (b->source.code == ev->code) {
                b->value = ev->value;
            }
        }
    }
}

bool motech_input_action_down(const MoTechInputMap *map, int id) {
    const Action *a = action_get(map, id);
    return a ? a->down : 0;
}

bool motech_input_action_pressed(const MoTechInputMap *map, int id) {
    const Action *a = action_get(map, id);
    return a ? a->pressed : 0;
}

bool motech_input_action_released(const MoTechInputMap *map, int id) {
    const Action *a = action_get(map, id);
    return a ? a->released : 0;
}

float motech_input_axis_value(const MoTechInputMap *map, int id) {
    const Axis *a = axis_get(map, id);
    if (!a) {
        return 0.0f;
    }
    float sum = 0.0f;
    for (size_t j = 0; j < a->binding_count; j++) {
        const AxisBinding *b = &a->bindings[j];
        if (b->source.type != MOTECH_INPUT_MOTION && fabsf(b->value) < b->dead_zone) {
            continue;
        }
        sum += b->value * b->scale;
    }
    if (a->clamp_unit) {
        sum = sum < -1.0f ? -1.0f : (sum > 1.0f ? 1.0f : sum);
    }
    return sum;
}
