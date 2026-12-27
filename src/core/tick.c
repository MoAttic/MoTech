#include "motech/tick.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "engine_internal.h"
#include "motech/profiler.h"
#include "motech/text.h"

/* The largest saved form of the engine part. */
constexpr size_t ENGINE_STATE_BYTES = 16384;

/** The places of the numbers in the saved engine part, and in front of each cvar. */
enum {
    AT_TICKS = 0,
    AT_SEED = 8,
    AT_CVARS = 16,
    FIXED_BYTES = 24,
    CVAR_AT_VALUE = 4,
    CVAR_HEAD_BYTES = 8
};

/* ---- the inputs of a tick ---- */

/** True when a change to the simulation applies now, not in the next tick. */
static bool applies_now(const MoTechEngine *e) {
    return !e->booted || e->in_tick || e->restoring;
}

/** Appends an input to the next tick. */
static int push_input(MoTechEngine *e, const MoTechTickEntry *input) {
    if (e->queued == MOTECH_TICK_ENTRIES_MAX) {
        return MOTECH_ERR_FULL;
    }
    e->queue[e->queued++] = *input;
    return MOTECH_OK;
}

int motech_tick_defer_command(void *engine, const char *text) {
    MoTechEngine *e = engine;
    if (applies_now(e)) {
        return 1;
    }
    MoTechTickEntry input = {.kind = MOTECH_TICK_ENTRY_COMMAND};
    const size_t size = strlen(text) + 1;
    if (size > sizeof(input.text)) {
        return MOTECH_ERR_FULL;
    }
    memcpy(input.text, text, size);
    return push_input(e, &input);
}

int motech_tick_defer_cvar(void *engine, const char *name, const char *value) {
    MoTechEngine *e = engine;
    if (applies_now(e)) {
        return 1;
    }
    MoTechTickEntry input = {.kind = MOTECH_TICK_ENTRY_CVAR};
    const int length = snprintf(input.text, sizeof(input.text), "%s %s", name, value);
    if (length < 0 || (size_t)length >= sizeof(input.text)) {
        return MOTECH_ERR_FULL;
    }
    return push_input(e, &input);
}

/** True when two events come from the same key, axis or motion. */
static bool same_source(const MoTechInputEvent *a, const MoTechInputEvent *b) {
    return a->type == b->type && a->device == b->device && a->code == b->code;
}

/** True when no number of an event is infinite or a NaN, which would spread into the state. */
static bool event_finite(const MoTechInputEvent *event) {
    return isfinite(event->value) && isfinite(event->dx) && isfinite(event->dy);
}

/** Adds a motion to the motion that waits last, so a fast mouse never fills the queue. */
static bool merge_motion(MoTechEngine *e, const MoTechInputEvent *event) {
    if (event->type != MOTECH_INPUT_MOTION || e->queued == 0) {
        return false;
    }
    MoTechTickEntry *last = &e->queue[e->queued - 1];
    if (last->kind != MOTECH_TICK_ENTRY_EVENT || !same_source(&last->event, event)) {
        return false;
    }
    const float dx = last->event.dx + event->dx;
    const float dy = last->event.dy + event->dy;
    if (!isfinite(dx) || !isfinite(dy)) {
        return false; /* a sum past the float range waits as an input of its own */
    }
    last->event.dx = dx;
    last->event.dy = dy;
    return true;
}

/** While paused only the last value of a key or an axis counts. */
static bool replace_waiting(MoTechEngine *e, const MoTechInputEvent *event) {
    for (uint32_t i = 0; i < e->queued; i++) {
        MoTechTickEntry *input = &e->queue[i];
        if (input->kind == MOTECH_TICK_ENTRY_EVENT && same_source(&input->event, event)) {
            input->event = *event;
            return true;
        }
    }
    return false;
}

bool motech_tick_queue_event(MoTechEngine *e, const MoTechInputEvent *event) {
    if (!event_finite(event)) {
        return false;
    }
    bool absorbed = e->paused;
    if (absorbed) {
        absorbed = event->type == MOTECH_INPUT_MOTION || replace_waiting(e, event);
    }
    if (absorbed) {
        return true;
    }
    const MoTechTickEntry input = {.kind = MOTECH_TICK_ENTRY_EVENT, .event = *event};
    return merge_motion(e, event) || push_input(e, &input) == MOTECH_OK;
}

/** True when an input has a known kind and a text that ends and fits its kind. */
static bool input_ok(const MoTechTickEntry *input) {
    if (memchr(input->text, 0, sizeof(input->text)) == nullptr) {
        return false;
    }
    if (input->kind == MOTECH_TICK_ENTRY_CVAR) {
        const char *space = strchr(input->text, ' ');
        return space != nullptr && space != input->text;
    }
    if (input->kind == MOTECH_TICK_ENTRY_EVENT) {
        return event_finite(&input->event);
    }
    return input->kind == MOTECH_TICK_ENTRY_COMMAND;
}

/** Sets a cvar from the text of a tick input, which is its name, a space and its value. */
static int apply_cvar(MoTechEngine *e, const char *text) {
    char name[MOTECH_TICK_ENTRY_TEXT_BYTES];
    const char *space = strchr(text, ' ');
    if (space == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const size_t length = (size_t)(space - text);
    memcpy(name, text, length);
    name[length] = 0;
    return motech_cvar_set_force(e->cvars, name, space + 1);
}

/** Hands one input to the simulation. A command that fails says so on the console. */
static int apply_input(MoTechEngine *e, const MoTechTickEntry *input) {
    if (input->kind == MOTECH_TICK_ENTRY_EVENT) {
        e->mod->on_input(e->mod->self, &input->event);
        return MOTECH_OK;
    }
    if (input->kind == MOTECH_TICK_ENTRY_CVAR) {
        return apply_cvar(e, input->text);
    }
    (void)motech_console_exec(e->console, input->text);
    return MOTECH_OK;
}

/* ---- the events of a tick ---- */

/** True when the slot of a tick already names an event. */
static bool was_delivered(const MoTechEventSlot *slot, const MoTechEventKey *key) {
    for (uint32_t i = 0; i < slot->count; i++) {
        const MoTechEventKey *known = &slot->keys[i];
        if (known->kind == key->kind && known->entity == key->entity &&
            known->serial == key->serial) {
            return true;
        }
    }
    return false;
}

int motech_tick_emit(const MoTechHost *host, const MoTechTickEvent *event) {
    MoTechEngine *e = host->engine;
    /* the slot tag is the tick plus 1, so the last number of all names no tick */
    if (event == nullptr || !e->in_tick || event->tick == UINT64_MAX) {
        return MOTECH_ERR_INVALID;
    }
    MoTechEventSlot *slot = &e->delivered[event->tick % MOTECH_TICK_EVENT_WINDOW];
    const uint64_t tag = event->tick + 1;
    const MoTechEventKey key = {event->kind, event->entity, event->serial};
    if (slot->tag > tag) {
        return MOTECH_OK; /* a rerun of a tick that is long past, whose events were heard */
    }
    if (slot->tag < tag) {
        slot->tag = tag;
        slot->count = 0;
    }
    if (was_delivered(slot, &key)) {
        return MOTECH_OK;
    }
    if (slot->count == MOTECH_TICK_EVENTS_MAX || e->pending == MOTECH_ENGINE_PENDING_EVENTS) {
        return MOTECH_ERR_FULL;
    }
    slot->keys[slot->count++] = key;
    e->events[e->pending++] = *event;
    return MOTECH_OK;
}

/** Hands the new events of the last tick to the GameMod, outside the tick. */
static void deliver_events(MoTechEngine *e) {
    for (uint32_t i = 0; i < e->pending; i++) {
        e->mod->on_event(e->mod->self, &e->events[i]);
    }
    e->pending = 0;
}

void motech_engine_forget_events(MoTechEngine *e) {
    if (e != nullptr) {
        memset(e->delivered, 0, sizeof(e->delivered));
    }
}

/* ---- running a tick ---- */

/** Names the tick that failed and the reason in the contract error and in the log. */
static int fail_tick(MoTechEngine *e, int status, const char *reason) {
    motech_text_message(e->error, sizeof(e->error), "%s: tick %" PRIu64 ": %s",
                        motech_status_name(status), e->ticks, reason);
    e->cfg.log(e->cfg.log_user, MOTECH_LOG_ERROR, e->error);
    return status;
}

/** The one place a tick runs: the inputs in order, then the tick of the GameMod. */
static int run_one(MoTechEngine *e, const MoTechTickEntry *inputs, size_t count) {
    int rc = MOTECH_OK;
    if (e->ticks == UINT64_MAX) {
        return fail_tick(e, MOTECH_ERR_FULL, "no tick follows the last tick number");
    }
    e->fault = MOTECH_OK;
    e->in_tick = true;
    for (size_t i = 0; rc == MOTECH_OK && i < count; i++) {
        rc = apply_input(e, &inputs[i]);
    }
    if (rc == MOTECH_OK) {
        MOTECH_PROFILE_BEGIN(tick_zone, "Tick Run", MOTECH_PROFILE_TAG_GAME, MOTECH_PROFILE_CPU);
        e->mod->tick(e->mod->self, motech_engine_fixed_dt(e));
        MOTECH_PROFILE_END(tick_zone);
    }
    e->in_tick = false;
    if (rc == MOTECH_OK && e->fault == MOTECH_OK) {
        e->ticks++;
        return MOTECH_OK;
    }
    e->pending = 0;
    return rc != MOTECH_OK ? fail_tick(e, rc, "a tick input was refused")
                           : fail_tick(e, e->fault, "a tick read the host clock");
}

int motech_tick_run_queued(MoTechEngine *e) {
    const uint64_t tick = e->ticks;
    const uint32_t count = e->queued;
    int rc = run_one(e, e->queue, count);
    if (rc == MOTECH_OK && e->recorder != nullptr) {
        e->recorder(e->recorder_user, tick, e->queue, count);
    }
    e->queued = 0;
    deliver_events(e);
    return rc;
}

int motech_engine_run_tick(MoTechEngine *e, const MoTechTickEntry *inputs, size_t count) {
    bool inputs_missing = count > 0 && inputs == nullptr;
    bool busy = e == nullptr || !e->booted || e->in_tick;
    if (busy || count > MOTECH_TICK_ENTRIES_MAX || inputs_missing) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < count; i++) {
        if (!input_ok(&inputs[i])) {
            return MOTECH_ERR_INVALID;
        }
    }
    int rc = run_one(e, inputs, count);
    deliver_events(e);
    return rc;
}

void motech_engine_set_recorder(MoTechEngine *e, MoTechTickRecorderFn fn, void *user) {
    if (e != nullptr) {
        e->recorder = fn;
        e->recorder_user = user;
    }
}

void motech_engine_set_paused(MoTechEngine *e, bool paused) {
    if (e != nullptr) {
        e->paused = paused;
    }
}

bool motech_engine_paused(const MoTechEngine *e) {
    return e != nullptr && e->paused;
}

int motech_engine_step(MoTechEngine *e) {
    if (e == nullptr || !e->booted || e->in_tick) {
        return MOTECH_ERR_INVALID;
    }
    e->paused = true;
    return motech_tick_run_queued(e);
}

/** The console command pause: turns the pause around, or sets it from 0 or 1. */
static void cmd_pause(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    MoTechEngine *e = user;
    const bool off = argc == 2 && strcmp(argv[1], "0") == 0;
    const bool on = argc == 2 && strcmp(argv[1], "1") == 0;
    if (argc != 1 && !off && !on) {
        motech_console_print(con, "usage: pause [0|1]");
        return;
    }
    motech_engine_set_paused(e, argc == 1 ? !e->paused : on);
    motech_console_print(con, e->paused ? "paused" : "running");
}

/** The console command step: prints the status name when the step is refused. */
static void cmd_step(MoTechConsole *con, void *user, int argc, const char *const *argv) {
    (void)argc;
    (void)argv;
    int rc = motech_engine_step(user);
    if (rc != MOTECH_OK) {
        motech_console_print(con, motech_status_name(rc));
    }
}

bool motech_tick_register_commands(MoTechEngine *e) {
    return motech_console_register(e->console, "pause", cmd_pause, e,
                                   "pause [0|1] stops or resumes the whole engine") == MOTECH_OK &&
           motech_console_register(e->console, "step", cmd_step, e,
                                   "step pauses the engine and runs one tick") == MOTECH_OK;
}

/* ---- the state of the engine ---- */

/** A walk over the simulation cvars that writes them, or only counts them without room. */
typedef struct CvarWriter {
    uint8_t *out;
    size_t room;
    size_t used;
    uint32_t count;
    bool full;
} CvarWriter;

/** Writes the sizes, the name and the value of one simulation cvar, both with their end. */
static void write_cvar(void *user, const MoTechCvar *cvar) {
    CvarWriter *w = user;
    if ((cvar->flags & MOTECH_CVAR_SIMULATION) == 0) {
        return;
    }
    const size_t name = strlen(cvar->name) + 1;
    const size_t value = strlen(cvar->string) + 1;
    w->count++;
    if (w->out == nullptr) {
        return;
    }
    if (w->full || CVAR_HEAD_BYTES + name + value > w->room - w->used) {
        w->full = true;
        return;
    }
    uint8_t *at = w->out + w->used;
    motech_state_put_u32(at, (uint32_t)name);
    motech_state_put_u32(at + CVAR_AT_VALUE, (uint32_t)value);
    memcpy(at + CVAR_HEAD_BYTES, cvar->name, name);
    memcpy(at + CVAR_HEAD_BYTES + name, cvar->string, value);
    w->used += CVAR_HEAD_BYTES + name + value;
}

/** Saves the tick count, the boot seed and every simulation cvar. */
static int save_engine(void *self, void *bytes, size_t capacity, size_t *size) {
    const MoTechEngine *e = self;
    if (e->in_tick) {
        return MOTECH_ERR_INVALID;
    }
    if (capacity < FIXED_BYTES) {
        return MOTECH_ERR_FULL;
    }
    uint8_t *out = bytes;
    CvarWriter w = {.out = out, .room = capacity, .used = FIXED_BYTES};
    motech_cvar_each(e->cvars, write_cvar, &w);
    if (w.full) {
        return MOTECH_ERR_FULL;
    }
    memset(out, 0, FIXED_BYTES);
    motech_state_put_u64(out + AT_TICKS, e->ticks);
    motech_state_put_u64(out + AT_SEED, e->boot_seed);
    motech_state_put_u32(out + AT_CVARS, w.count);
    *size = w.used;
    return MOTECH_OK;
}

/** One cvar of a saved engine part. */
typedef struct SavedCvar {
    const char *name;
    const char *value;
} SavedCvar;

/** True when the only NUL of a text is its last byte. The length is not 0. */
static bool ends_once(const uint8_t *text, size_t length) {
    return memchr(text, 0, length) == text + length - 1;
}

/** Reads the cvar at `at` and moves past it. False when a text does not end at its length. */
static bool read_cvar(const uint8_t *bytes, size_t size, size_t *at, SavedCvar *out) {
    if (size - *at < CVAR_HEAD_BYTES) {
        return false;
    }
    const size_t name = motech_state_get_u32(bytes + *at);
    const size_t value = motech_state_get_u32(bytes + *at + CVAR_AT_VALUE);
    const size_t left = size - *at - CVAR_HEAD_BYTES;
    bool empty = name == 0 || value == 0;
    if (empty || name > left || value > left - name) {
        return false;
    }
    const uint8_t *texts = bytes + *at + CVAR_HEAD_BYTES;
    if (!ends_once(texts, name) || !ends_once(texts + name, value)) {
        return false;
    }
    *out = (SavedCvar){(const char *)texts, (const char *)texts + name};
    *at += CVAR_HEAD_BYTES + name + value;
    return true;
}

/** True when a saved cvar in front of `end` names the cvar. The texts there were read before. */
static bool saved_before(const MoTechEngine *e, const uint8_t *bytes, size_t end,
                         const MoTechCvar *cvar) {
    size_t at = FIXED_BYTES;
    SavedCvar saved;
    while (at < end && read_cvar(bytes, end, &at, &saved)) {
        if (motech_cvar_find(e->cvars, saved.name) == cvar) {
            return true;
        }
    }
    return false;
}

/** True when the saved cvars are exactly the simulation cvars of the engine, each one once. */
static bool cvars_fit(const MoTechEngine *e, const uint8_t *bytes, size_t size) {
    CvarWriter own = {0};
    motech_cvar_each(e->cvars, write_cvar, &own);
    if (size < FIXED_BYTES || motech_state_get_u32(bytes + AT_CVARS) != own.count) {
        return false;
    }
    size_t at = FIXED_BYTES;
    for (uint32_t i = 0; i < own.count; i++) {
        SavedCvar saved;
        const size_t start = at;
        if (!read_cvar(bytes, size, &at, &saved)) {
            return false;
        }
        const MoTechCvar *cvar = motech_cvar_find(e->cvars, saved.name);
        if (cvar == nullptr || (cvar->flags & MOTECH_CVAR_SIMULATION) == 0 ||
            saved_before(e, bytes, start, cvar)) {
            return false;
        }
    }
    return at == size;
}

/** Brings back the tick count, the boot seed and every simulation cvar. */
static int restore_engine(void *self, const void *bytes, size_t size) {
    MoTechEngine *e = self;
    if (e->in_tick) {
        return MOTECH_ERR_INVALID;
    }
    if (!cvars_fit(e, bytes, size)) {
        return MOTECH_ERR_FORMAT;
    }
    const uint8_t *in = bytes;
    const uint32_t count = motech_state_get_u32(in + AT_CVARS);
    size_t at = FIXED_BYTES;
    e->restoring = true;
    int rc = motech_engine_show_boot_seed(e, motech_state_get_u64(in + AT_SEED));
    for (uint32_t i = 0; rc == MOTECH_OK && i < count; i++) {
        SavedCvar saved = {nullptr, nullptr};
        rc = read_cvar(in, size, &at, &saved)
                 ? motech_cvar_set_force(e->cvars, saved.name, saved.value)
                 : MOTECH_ERR_FORMAT;
    }
    e->restoring = false;
    e->ticks = motech_state_get_u64(in + AT_TICKS);
    return rc;
}

/** Mixes the name and the value of a simulation cvar. The seed is mixed by its number. */
static void hash_cvar(void *user, const MoTechCvar *cvar) {
    uint64_t *hash = user;
    if ((cvar->flags & MOTECH_CVAR_SIMULATION) == 0 ||
        strcmp(cvar->name, MOTECH_CVAR_G_RNGSEED) == 0) {
        return;
    }
    *hash = motech_state_mix(*hash, cvar->name, strlen(cvar->name) + 1);
    *hash = motech_state_mix(*hash, cvar->string, strlen(cvar->string) + 1);
}

/** Digests the tick count, the seed of the run and every other simulation cvar. */
static int hash_engine(void *self, uint64_t *out) {
    const MoTechEngine *e = self;
    if (e->in_tick) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t fixed[AT_CVARS];
    motech_state_put_u64(fixed + AT_TICKS, e->ticks);
    motech_state_put_u64(fixed + AT_SEED, motech_engine_rng_seed(e));
    uint64_t hash = motech_state_mix(MOTECH_STATE_HASH_START, fixed, sizeof(fixed));
    motech_cvar_each(e->cvars, hash_cvar, &hash);
    *out = hash;
    return MOTECH_OK;
}

int motech_tick_collect_state(MoTechEngine *e, MoTechStateSet *out) {
    MoTechStateSet game = {0};
    int rc = e->mod->state(e->mod->self, &game);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (game.count >= MOTECH_STATE_PARTS_MAX || motech_state_check(&game) != MOTECH_OK) {
        return MOTECH_ERR_CONTRACT;
    }
    e->parts[0] = (MoTechStatePart){.name = "engine",
                                    .self = e,
                                    .max_bytes = ENGINE_STATE_BYTES,
                                    .save = save_engine,
                                    .restore = restore_engine,
                                    .hash = hash_engine};
    for (uint32_t i = 0; i < game.count; i++) {
        e->parts[i + 1] = game.parts[i];
    }
    const MoTechStateSet all = {.parts = e->parts, .count = game.count + 1};
    rc = motech_state_check(&all);
    if (rc == MOTECH_OK) {
        *out = all;
    }
    return rc;
}

int motech_engine_state(MoTechEngine *e, MoTechStateSet *out) {
    if (e == nullptr || out == nullptr || !e->booted) {
        return MOTECH_ERR_INVALID;
    }
    return motech_tick_collect_state(e, out);
}
