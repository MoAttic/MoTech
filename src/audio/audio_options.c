#include "motech/audio_options.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "motech/audio.h"
#include "motech/text.h"

constexpr float VOLUME_STEP = 0.05f;

/** One row of the table. Its address is stable, so it serves as the observer user. */
typedef struct Slot {
    MoTechAudioOptions *owner;
    MoTechAudioOptionDesc desc;
    const MoTechCvar *cvar; /* the cvar of desc once it exists, nullptr for a row without one */
} Slot;

/** The table with the state of the engine options. */
struct MoTechAudioOptions {
    MoTechCvarRegistry *cvars;
    MoTechAudioOutputApi output;
    char device[MOTECH_AUDIO_OPTION_TEXT_MAX];
    uint32_t speakers;
    uint32_t latency;
    bool spatial;
    bool mute_unfocused;
    bool focused;
    bool muted;
    bool reverting; /* set while a refused cvar gets its old text back */
    MoTechAudioRefusedFn refused;
    void *refused_user;
    size_t count;
    Slot slots[MOTECH_AUDIO_OPTIONS_MAX];
};

static const char *const SPEAKER_KEYS[MOTECH_SPEAKERS_COUNT] = {"auto", "headphones", "stereo",
                                                                "surround51", "surround71"};
static const char *const SPEAKER_LABELS[MOTECH_SPEAKERS_COUNT] = {"Auto", "Headphones", "Stereo",
                                                                  "5.1 Surround", "7.1 Surround"};
static const char *const LATENCY_KEYS[MOTECH_AUDIO_LATENCY_COUNT] = {"low", "balanced", "safe"};
static const char *const LATENCY_LABELS[MOTECH_AUDIO_LATENCY_COUNT] = {"Low Delay", "Balanced",
                                                                       "Safe"};

/** True when a text can be saved and read back: not empty, short, no quote or line break. */
static bool saveable(const char *text) {
    if (!text || !text[0]) {
        return false;
    }
    size_t length = strlen(text);
    return length < MOTECH_AUDIO_OPTION_TEXT_MAX && strcspn(text, "\"\r\n") == length;
}

/** True when every callback of the backend is set. */
static bool output_complete(const MoTechAudioOutputApi *api) {
    bool devices = api && api->device_count && api->device_key;
    bool layouts = devices && api->device_label && api->speaker_layouts;
    return layouts && api->apply && api->set_muted;
}

/** The index of a device key in the live list, or the count of the list when it is absent. */
static size_t device_index(const MoTechAudioOutputApi *api, const char *key) {
    size_t count = api->device_count(api->self);
    for (size_t i = 0; i < count; i++) {
        const char *listed = api->device_key(api->self, i);
        if (listed && strcmp(listed, key) == 0) {
            return i;
        }
    }
    return count;
}

/** Reopens the output with a changed config and keeps the change only when the backend took it. */
static int reopen(MoTechAudioOptions *o, const char *device, MoTechAudioOutputConfig config) {
    char key[MOTECH_AUDIO_OPTION_TEXT_MAX];
    int status = motech_text_format(key, sizeof(key), "%s", device);
    if (status != MOTECH_OK) {
        return status;
    }
    config.device = key;
    status = o->output.apply(o->output.self, &config);
    if (status != MOTECH_OK) {
        return status;
    }
    memcpy(o->device, key, sizeof(key));
    o->speakers = config.speakers;
    o->spatial = config.spatial;
    o->latency = config.latency;
    return MOTECH_OK;
}

/** The config that the output is open with. */
static MoTechAudioOutputConfig opened_config(const MoTechAudioOptions *o) {
    return (MoTechAudioOutputConfig){o->device, o->speakers, o->spatial, o->latency};
}

/** Mutes or unmutes the output when focus and the toggle ask for a change, or when forced. */
static int update_mute(MoTechAudioOptions *o, bool force) {
    bool wanted = !o->focused && o->mute_unfocused;
    if (wanted == o->muted && !force) {
        return MOTECH_OK;
    }
    int status = o->output.set_muted(o->output.self, wanted);
    if (status == MOTECH_OK) {
        o->muted = wanted;
    }
    return status;
}

/** Reads a volume from its cvar. The user of a volume slider is its cvar. */
static float volume_get(void *user) {
    const Slot *slot = (const Slot *)user;
    return slot->cvar->value; /* add_volumes made sure that it exists */
}

/** Writes a volume to its cvar, where the mixer reads it at the next mix. */
static int volume_set(void *user, float value) {
    const Slot *slot = (const Slot *)user;
    char text[MOTECH_AUDIO_OPTION_TEXT_MAX];
    int status = motech_text_format(text, sizeof(text), "%.6g", (double)value);
    return status != MOTECH_OK ? status
                               : motech_cvar_set(slot->owner->cvars, slot->desc.cvar, text);
}

/** The number of listed output devices. */
static size_t device_count(void *user) {
    const MoTechAudioOptions *o = (const MoTechAudioOptions *)user;
    return o->output.device_count(o->output.self);
}

/** The saved key of one output device. */
static const char *device_key(void *user, size_t index) {
    const MoTechAudioOptions *o = (const MoTechAudioOptions *)user;
    return o->output.device_key(o->output.self, index);
}

/** The shown name of one output device. */
static const char *device_label(void *user, size_t index) {
    const MoTechAudioOptions *o = (const MoTechAudioOptions *)user;
    return o->output.device_label(o->output.self, index);
}

/** The index of the open device, or the count when it left the list. */
static size_t device_get(void *user) {
    const MoTechAudioOptions *o = (const MoTechAudioOptions *)user;
    return device_index(&o->output, o->device);
}

/** Moves the output to another listed device. */
static int device_set(void *user, size_t index) {
    MoTechAudioOptions *o = (MoTechAudioOptions *)user;
    const char *key = o->output.device_key(o->output.self, index);
    if (!saveable(key)) {
        return MOTECH_ERR_CONTRACT;
    }
    return reopen(o, key, opened_config(o));
}

/** The layout at a position among the layouts that the backend renders. */
static uint32_t layout_at(const MoTechAudioOptions *o, size_t index) {
    uint32_t mask = o->output.speaker_layouts(o->output.self);
    for (uint32_t layout = 0; layout < MOTECH_SPEAKERS_COUNT; layout++) {
        if ((mask & (1u << layout)) == 0) {
            continue;
        }
        if (index == 0) {
            return layout;
        }
        index--;
    }
    return MOTECH_SPEAKERS_COUNT;
}

/** The number of speaker layouts that the backend renders. */
static size_t speakers_count(void *user) {
    size_t count = 0;
    while (layout_at((const MoTechAudioOptions *)user, count) < MOTECH_SPEAKERS_COUNT) {
        count++;
    }
    return count;
}

/** The saved key of one rendered speaker layout. */
static const char *speakers_key(void *user, size_t index) {
    uint32_t layout = layout_at((const MoTechAudioOptions *)user, index);
    return layout < MOTECH_SPEAKERS_COUNT ? SPEAKER_KEYS[layout] : nullptr;
}

/** The shown name of one rendered speaker layout. */
static const char *speakers_label(void *user, size_t index) {
    uint32_t layout = layout_at((const MoTechAudioOptions *)user, index);
    return layout < MOTECH_SPEAKERS_COUNT ? SPEAKER_LABELS[layout] : nullptr;
}

/** The position of the open layout, or the count when the backend no longer renders it. */
static size_t speakers_get(void *user) {
    const MoTechAudioOptions *o = (const MoTechAudioOptions *)user;
    size_t index = 0;
    for (; layout_at(o, index) < MOTECH_SPEAKERS_COUNT; index++) {
        if (layout_at(o, index) == o->speakers) {
            break;
        }
    }
    return index;
}

/** Reopens the output for another speaker layout. */
static int speakers_set(void *user, size_t index) {
    MoTechAudioOptions *o = (MoTechAudioOptions *)user;
    MoTechAudioOutputConfig config = opened_config(o);
    config.speakers = layout_at(o, index);
    if (config.speakers >= MOTECH_SPEAKERS_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    return reopen(o, o->device, config);
}

/** True while spatial audio is on. */
static bool spatial_get(void *user) {
    return ((const MoTechAudioOptions *)user)->spatial;
}

/** Reopens the output with spatial audio on or off. */
static int spatial_set(void *user, bool on) {
    MoTechAudioOptions *o = (MoTechAudioOptions *)user;
    MoTechAudioOutputConfig config = opened_config(o);
    config.spatial = on;
    return reopen(o, o->device, config);
}

/** True while the output is muted without focus. */
static bool mute_get(void *user) {
    return ((const MoTechAudioOptions *)user)->mute_unfocused;
}

/** Turns mute on focus loss on or off and applies it to the current focus state. */
static int mute_set(void *user, bool on) {
    MoTechAudioOptions *o = (MoTechAudioOptions *)user;
    bool old = o->mute_unfocused;
    o->mute_unfocused = on;
    int status = update_mute(o, false);
    if (status != MOTECH_OK) {
        o->mute_unfocused = old;
    }
    return status;
}

/** The number of buffer modes. */
static size_t latency_count(void *user) {
    (void)user;
    return MOTECH_AUDIO_LATENCY_COUNT;
}

/** The saved key of one buffer mode. */
static const char *latency_key(void *user, size_t index) {
    (void)user;
    return index < MOTECH_AUDIO_LATENCY_COUNT ? LATENCY_KEYS[index] : nullptr;
}

/** The shown name of one buffer mode. */
static const char *latency_label(void *user, size_t index) {
    (void)user;
    return index < MOTECH_AUDIO_LATENCY_COUNT ? LATENCY_LABELS[index] : nullptr;
}

/** The open buffer mode. */
static size_t latency_get(void *user) {
    return ((const MoTechAudioOptions *)user)->latency;
}

/** Reopens the output with another buffer mode. */
static int latency_set(void *user, size_t index) {
    MoTechAudioOptions *o = (MoTechAudioOptions *)user;
    if (index >= MOTECH_AUDIO_LATENCY_COUNT) {
        return MOTECH_ERR_INVALID;
    }
    MoTechAudioOutputConfig config = opened_config(o);
    config.latency = (uint32_t)index;
    return reopen(o, o->device, config);
}

/** True when a slider has a usable range and callbacks. */
static bool slider_valid(const MoTechAudioSlider *s) {
    bool wired = s->get && s->set;
    bool finite = isfinite(s->min) && isfinite(s->max) && isfinite(s->step);
    bool ranged = s->min < s->max && s->step > 0.0f;
    return wired && finite && ranged;
}

/** True when every callback of a choice is set. */
static bool choice_valid(const MoTechAudioChoice *c) {
    bool listed = c->count && c->key && c->label;
    return listed && c->get && c->set;
}

/** True when the control of a descriptor is complete. */
static bool control_valid(const MoTechAudioOptionDesc *desc) {
    switch ((MoTechAudioOptionKind)desc->kind) {
    case MOTECH_AUDIO_OPTION_SLIDER:
        return slider_valid(&desc->slider);
    case MOTECH_AUDIO_OPTION_TOGGLE:
        return desc->toggle.get && desc->toggle.set;
    case MOTECH_AUDIO_OPTION_CHOICE:
        return choice_valid(&desc->choice);
    default:
        return false;
    }
}

/** Reads the live value of a row, or MOTECH_ERR_NOT_FOUND for a choice with no picked entry. */
static int live_value(const MoTechAudioOptionDesc *desc, float *out) {
    if (desc->kind == MOTECH_AUDIO_OPTION_SLIDER) {
        *out = desc->slider.get(desc->user);
        return MOTECH_OK;
    }
    if (desc->kind == MOTECH_AUDIO_OPTION_TOGGLE) {
        *out = desc->toggle.get(desc->user) ? 1.0f : 0.0f;
        return MOTECH_OK;
    }
    size_t index = desc->choice.get(desc->user);
    if (index >= desc->choice.count(desc->user)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = (float)index;
    return MOTECH_OK;
}

/** True when a value is one that the control of a row can take. */
static bool in_control(const MoTechAudioOptionDesc *desc, float value) {
    if (!isfinite(value)) {
        return false;
    }
    if (desc->kind == MOTECH_AUDIO_OPTION_SLIDER) {
        return value >= desc->slider.min && value <= desc->slider.max;
    }
    if (desc->kind == MOTECH_AUDIO_OPTION_TOGGLE) {
        return value == 0.0f || value == 1.0f;
    }
    size_t count = desc->choice.count(desc->user);
    return value >= 0.0f && value < (float)count && value == floorf(value);
}

/** Hands a value that is already known to fit its control to the setter. */
static int call_setter(const MoTechAudioOptionDesc *desc, float value) {
    if (desc->kind == MOTECH_AUDIO_OPTION_SLIDER) {
        return desc->slider.set(desc->user, value);
    }
    if (desc->kind == MOTECH_AUDIO_OPTION_TOGGLE) {
        return desc->toggle.set(desc->user, value != 0.0f);
    }
    return desc->choice.set(desc->user, (size_t)value);
}

/** Writes the saved form of a value. A choice saves the key of its entry. */
static int format_value(const MoTechAudioOptionDesc *desc, float value, char *out) {
    if (desc->kind != MOTECH_AUDIO_OPTION_CHOICE) {
        return motech_text_format(out, MOTECH_AUDIO_OPTION_TEXT_MAX, "%.6g", (double)value);
    }
    const char *key = desc->choice.key(desc->user, (size_t)value);
    if (!saveable(key)) {
        return MOTECH_ERR_CONTRACT;
    }
    return motech_text_format(out, MOTECH_AUDIO_OPTION_TEXT_MAX, "%s", key);
}

/** Finds the entry of a choice that has a saved key. */
static int parse_key(const MoTechAudioOptionDesc *desc, const char *text, float *out) {
    size_t count = desc->choice.count(desc->user);
    for (size_t i = 0; i < count; i++) {
        const char *key = desc->choice.key(desc->user, i);
        if (key && strcmp(key, text) == 0) {
            *out = (float)i;
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

/** Reads the saved form of a value and refuses anything that the control cannot take. */
static int parse_value(const MoTechAudioOptionDesc *desc, const char *text, float *out) {
    if (desc->kind == MOTECH_AUDIO_OPTION_CHOICE) {
        return parse_key(desc, text, out);
    }
    char *end = nullptr;
    float value = strtof(text, &end);
    if (end == text || *end != '\0' || !in_control(desc, value)) {
        return MOTECH_ERR_INVALID;
    }
    *out = value;
    return MOTECH_OK;
}

/** Puts a saved or typed text live, and leaves a value that is already live alone. */
static int apply_text(const MoTechAudioOptionDesc *desc, const char *text) {
    float value = 0.0f;
    int status = parse_value(desc, text, &value);
    if (status != MOTECH_OK) {
        return status;
    }
    float live = 0.0f;
    if (live_value(desc, &live) == MOTECH_OK && live == value) {
        return MOTECH_OK;
    }
    return call_setter(desc, value);
}

/** Puts a changed cvar live. A refused text is reported and the old text comes back. */
static void on_cvar(void *user, const MoTechCvar *cvar, const char *old_value) {
    const Slot *slot = (const Slot *)user;
    MoTechAudioOptions *o = slot->owner;
    if (o->reverting) {
        return;
    }
    int status = apply_text(&slot->desc, cvar->string);
    if (status == MOTECH_OK) {
        return;
    }
    o->refused(o->refused_user, slot->desc.id, cvar->string, status);
    o->reverting = true;
    (void)motech_cvar_set(o->cvars, slot->desc.cvar, old_value);
    o->reverting = false;
}

/** The row of an id, or nullptr. */
static const Slot *find_slot(const MoTechAudioOptions *o, const char *id) {
    for (size_t i = 0; o && id && i < o->count; i++) {
        if (strcmp(o->slots[i].desc.id, id) == 0) {
            return &o->slots[i];
        }
    }
    return nullptr;
}

/** True when a row already saves to the cvar. Cvar names ignore case. */
static bool cvar_taken(const MoTechAudioOptions *o, const char *name) {
    const MoTechCvar *wanted = motech_cvar_find(o->cvars, name);
    for (size_t i = 0; wanted && i < o->count; i++) {
        if (o->slots[i].cvar == wanted) {
            return true;
        }
    }
    return false;
}

/** Creates the archived cvar of a row from its live value, or adopts the existing one. */
static int bind_cvar(Slot *slot) {
    MoTechCvarRegistry *cvars = slot->owner->cvars;
    const char *name = slot->desc.cvar;
    float live = 0.0f;
    char text[MOTECH_AUDIO_OPTION_TEXT_MAX];
    if (live_value(&slot->desc, &live) != MOTECH_OK ||
        format_value(&slot->desc, live, text) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechCvar *cvar = slot->cvar;
    if (cvar && (cvar->flags & (MOTECH_CVAR_READONLY | MOTECH_CVAR_SIMULATION)) != 0) {
        return MOTECH_ERR_INVALID;
    }
    if (!cvar || (cvar->flags & MOTECH_CVAR_ARCHIVE) == 0) {
        const char *reset = cvar ? cvar->reset : text;
        slot->cvar = motech_cvar_register(cvars, name, reset, MOTECH_CVAR_ARCHIVE);
        if (!slot->cvar) {
            return MOTECH_ERR_NOMEM;
        }
    }
    return motech_cvar_observe(cvars, name, on_cvar, slot);
}

/** True when a descriptor has an id, a label, a sound control and a cvar name that is allowed. */
static bool row_valid(const MoTechAudioOptionDesc *desc) {
    bool unnamed = !desc || !desc->id || !desc->id[0];
    if (unnamed || !desc->label || !control_valid(desc)) {
        return false;
    }
    return !desc->cvar || motech_cvar_name_valid(desc->cvar);
}

/** Checks a game or engine descriptor against the rows that are already there. */
static int admissible(const MoTechAudioOptions *o, const MoTechAudioOptionDesc *desc) {
    if (!o || !row_valid(desc)) {
        return MOTECH_ERR_INVALID;
    }
    bool id_used = find_slot(o, desc->id) != nullptr;
    bool cvar_used = !id_used && desc->cvar && cvar_taken(o, desc->cvar);
    if (id_used || cvar_used) {
        return MOTECH_ERR_EXISTS;
    }
    return o->count < MOTECH_AUDIO_OPTIONS_MAX ? MOTECH_OK : MOTECH_ERR_FULL;
}

int motech_audio_options_register(MoTechAudioOptions *o, const MoTechAudioOptionDesc *desc) {
    int status = admissible(o, desc);
    if (status != MOTECH_OK) {
        return status;
    }
    Slot *slot = &o->slots[o->count];
    *slot = (Slot){o, *desc, desc->cvar ? motech_cvar_find(o->cvars, desc->cvar) : nullptr};
    if (desc->cvar) {
        status = bind_cvar(slot);
    }
    if (status == MOTECH_OK) {
        o->count++;
    }
    return status;
}

/** Adds one volume slider over a cvar of the Audio plugin. Its user is its own row. */
static int add_volume(MoTechAudioOptions *o, const char *cvar, const char *label) {
    Slot *slot = &o->slots[o->count];
    MoTechAudioOptionDesc desc = {
        .id = cvar,
        .label = label,
        .cvar = cvar,
        .kind = MOTECH_AUDIO_OPTION_SLIDER,
        .user = slot,
        .slider = {0.0f, 1.0f, VOLUME_STEP, volume_get, volume_set},
    };
    /* The getter reads through the row before register fills it. */
    *slot = (Slot){o, desc, motech_cvar_find(o->cvars, cvar)};
    return motech_audio_options_register(o, &desc);
}

/** Adds the four volume sliders, or reports a volume cvar that no plugin registered. */
static int add_volumes(MoTechAudioOptions *o) {
    static const char *const names[][2] = {
        {MOTECH_CVAR_S_VOLUME, "Master Volume"},
        {MOTECH_CVAR_S_SFXVOLUME, "Effects Volume"},
        {MOTECH_CVAR_S_MUSICVOLUME, "Music Volume"},
        {MOTECH_CVAR_S_VOICEVOLUME, "Voice Volume"},
    };
    int status = MOTECH_OK;
    for (size_t i = 0; status == MOTECH_OK && i < sizeof(names) / sizeof(names[0]); i++) {
        status = motech_cvar_find(o->cvars, names[i][0]) ? add_volume(o, names[i][0], names[i][1])
                                                         : MOTECH_ERR_NOT_FOUND;
    }
    return status;
}

/** Adds an engine choice whose cvar is its id. */
static int add_choice(MoTechAudioOptions *o, const char *cvar, const char *label,
                      MoTechAudioChoice choice) {
    MoTechAudioOptionDesc desc = {.id = cvar,
                                  .label = label,
                                  .cvar = cvar,
                                  .kind = MOTECH_AUDIO_OPTION_CHOICE,
                                  .user = o,
                                  .choice = choice};
    return motech_audio_options_register(o, &desc);
}

/** Adds an engine toggle whose cvar is its id. */
static int add_toggle(MoTechAudioOptions *o, const char *cvar, const char *label,
                      MoTechAudioToggle toggle) {
    MoTechAudioOptionDesc desc = {.id = cvar,
                                  .label = label,
                                  .cvar = cvar,
                                  .kind = MOTECH_AUDIO_OPTION_TOGGLE,
                                  .user = o,
                                  .toggle = toggle};
    return motech_audio_options_register(o, &desc);
}

/** Adds the output device, the layout and spatial audio. */
static int add_output(MoTechAudioOptions *o) {
    int status = add_choice(
        o, MOTECH_CVAR_S_DEVICE, "Output Device",
        (MoTechAudioChoice){device_count, device_key, device_label, device_get, device_set});
    if (status == MOTECH_OK) {
        status = add_choice(o, MOTECH_CVAR_S_SPEAKERS, "Speakers",
                            (MoTechAudioChoice){speakers_count, speakers_key, speakers_label,
                                                speakers_get, speakers_set});
    }
    if (status == MOTECH_OK) {
        status = add_toggle(o, MOTECH_CVAR_S_SPATIAL, "Spatial Audio",
                            (MoTechAudioToggle){spatial_get, spatial_set});
    }
    return status;
}

/** Adds every engine option in the order that a menu shows them. */
static int add_engine_options(MoTechAudioOptions *o) {
    int status = add_volumes(o);
    if (status == MOTECH_OK) {
        status = add_output(o);
    }
    if (status == MOTECH_OK) {
        status = add_toggle(o, MOTECH_CVAR_S_MUTEUNFOCUSED, "Mute In Background",
                            (MoTechAudioToggle){mute_get, mute_set});
    }
    if (status == MOTECH_OK) {
        status = add_choice(o, MOTECH_CVAR_S_LATENCY, "Audio Buffer",
                            (MoTechAudioChoice){latency_count, latency_key, latency_label,
                                                latency_get, latency_set});
    }
    return status;
}

/** True when the host stated every field and the opened output is one the backend lists. */
static bool desc_valid(const MoTechAudioOptionsDesc *d) {
    bool unstated = !d || !d->cvars || !d->refused;
    if (unstated || !output_complete(d->output)) {
        return false;
    }
    const MoTechAudioOutputConfig *c = &d->opened;
    bool named = saveable(c->device) && c->speakers < MOTECH_SPEAKERS_COUNT &&
                 c->latency < MOTECH_AUDIO_LATENCY_COUNT;
    return named && (d->output->speaker_layouts(d->output->self) & (1u << c->speakers)) != 0 &&
           device_index(d->output, c->device) < d->output->device_count(d->output->self);
}

int motech_audio_options_create(const MoTechAudioOptionsDesc *desc, MoTechAudioOptions **out) {
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    *out = nullptr;
    if (!desc_valid(desc)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechAudioOptions *o = (MoTechAudioOptions *)calloc(1, sizeof(MoTechAudioOptions));
    if (!o) {
        return MOTECH_ERR_NOMEM;
    }
    o->cvars = desc->cvars;
    o->output = *desc->output;
    int status = motech_text_format(o->device, sizeof(o->device), "%s", desc->opened.device);
    o->speakers = desc->opened.speakers;
    o->spatial = desc->opened.spatial;
    o->latency = desc->opened.latency;
    o->focused = desc->focused;
    o->mute_unfocused = desc->mute_unfocused;
    o->refused = desc->refused;
    o->refused_user = desc->refused_user;
    if (status == MOTECH_OK) {
        status = add_engine_options(o);
    }
    if (status == MOTECH_OK) {
        status = update_mute(o, true);
    }
    if (status != MOTECH_OK) {
        motech_audio_options_destroy(o);
        return status;
    }
    *out = o;
    return MOTECH_OK;
}

void motech_audio_options_destroy(MoTechAudioOptions *o) {
    for (size_t i = 0; o && i < o->count; i++) {
        if (o->slots[i].desc.cvar) {
            (void)motech_cvar_unobserve(o->cvars, o->slots[i].desc.cvar, on_cvar, &o->slots[i]);
        }
    }
    free(o);
}

int motech_audio_options_load(MoTechAudioOptions *o) {
    if (!o) {
        return MOTECH_ERR_INVALID;
    }
    int refused = 0;
    for (size_t i = 0; i < o->count; i++) {
        const Slot *slot = &o->slots[i];
        if (!slot->cvar) {
            continue;
        }
        const MoTechAudioOptionDesc *desc = &slot->desc;
        const char *text = slot->cvar->string;
        int status = apply_text(desc, text);
        if (status != MOTECH_OK) {
            o->refused(o->refused_user, desc->id, text, status);
            refused++;
        }
    }
    return refused;
}

size_t motech_audio_options_count(const MoTechAudioOptions *o) {
    return o ? o->count : 0;
}

const MoTechAudioOptionDesc *motech_audio_options_at(const MoTechAudioOptions *o, size_t index) {
    return o && index < o->count ? &o->slots[index].desc : nullptr;
}

const MoTechAudioOptionDesc *motech_audio_options_find(const MoTechAudioOptions *o,
                                                       const char *id) {
    const Slot *slot = find_slot(o, id);
    return slot ? &slot->desc : nullptr;
}

int motech_audio_options_value(const MoTechAudioOptions *o, const char *id, float *out) {
    const Slot *slot = find_slot(o, id);
    if (!out) {
        return MOTECH_ERR_INVALID;
    }
    return slot ? live_value(&slot->desc, out) : MOTECH_ERR_NOT_FOUND;
}

/** Saves the live value of a row in its cvar. */
static int persist(const Slot *slot) {
    float live = 0.0f;
    char text[MOTECH_AUDIO_OPTION_TEXT_MAX];
    int status = live_value(&slot->desc, &live);
    if (status == MOTECH_OK) {
        status = format_value(&slot->desc, live, text);
    }
    return status == MOTECH_OK ? motech_cvar_set(slot->owner->cvars, slot->desc.cvar, text)
                               : status;
}

int motech_audio_options_set(MoTechAudioOptions *o, const char *id, float value) {
    const Slot *slot = find_slot(o, id);
    if (!slot) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!in_control(&slot->desc, value)) {
        return MOTECH_ERR_INVALID;
    }
    int status = call_setter(&slot->desc, value);
    if (status != MOTECH_OK || !slot->desc.cvar) {
        return status;
    }
    return persist(slot);
}

/** The value one press away from the live one. A choice with no pick starts at an end. */
static int nudged(const MoTechAudioOptionDesc *desc, int direction, float *out) {
    float live = 0.0f;
    int status = live_value(desc, &live);
    if (desc->kind == MOTECH_AUDIO_OPTION_SLIDER) {
        float moved = live + (float)direction * desc->slider.step;
        *out = fminf(fmaxf(moved, desc->slider.min), desc->slider.max);
        return status;
    }
    if (desc->kind == MOTECH_AUDIO_OPTION_TOGGLE) {
        *out = 1.0f - live;
        return status;
    }
    size_t count = desc->choice.count(desc->user);
    if (count == 0) {
        return MOTECH_ERR_NOT_FOUND;
    }
    size_t picked = direction > 0 ? 0 : count - 1;
    if (status == MOTECH_OK) {
        picked = ((size_t)live + (direction > 0 ? 1 : count - 1)) % count;
    }
    *out = (float)picked;
    return MOTECH_OK;
}

int motech_audio_options_nudge(MoTechAudioOptions *o, const char *id, int direction) {
    const Slot *slot = find_slot(o, id);
    if (!slot) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (direction != 1 && direction != -1) {
        return MOTECH_ERR_INVALID;
    }
    float value = 0.0f;
    int status = nudged(&slot->desc, direction, &value);
    return status == MOTECH_OK ? motech_audio_options_set(o, id, value) : status;
}

int motech_audio_options_set_focus(MoTechAudioOptions *o, bool focused) {
    if (!o) {
        return MOTECH_ERR_INVALID;
    }
    o->focused = focused;
    return update_mute(o, false);
}
