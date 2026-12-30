#include <stdlib.h>

#include "fuzz.h"
#include "motech/tick_input.h"

/* The buttons of a match: polls and ticks in any order against a plain model of one window. */

enum { ACTION_POLL, ACTION_POLL_AND_TICK, ACTION_COUNT };

static const MoTechTickRate RATE = {.ticks = 1000, .period_ns = MOTECH_NS_PER_SECOND};

typedef struct Match {
    MoTechTickAccumulator *input;
    uint64_t held, pressed, released; /* the model of the running window */
    uint64_t edges;
    uint64_t tick;
    const char *broken;
} Match;

static void *open_match(MoTechFuzzBytes *) {
    Match *match = (Match *)calloc(1, sizeof *match);
    MoTechTickAccumulator *input = motech_tick_input_create();
    if (match == nullptr || input == nullptr) {
        abort();
    }
    match->input = input;
    return match;
}

/* Adds one edge to the model. */
static void model_edge(Match *match, uint64_t bit, bool down) {
    match->held ^= bit;
    match->edges++;
    if (down) {
        match->pressed |= bit;
    } else {
        match->released |= bit;
    }
}

/* Records every button, as a poll loop does. A full window refuses an edge and keeps the level. */
static void poll_buttons(Match *match, uint64_t held) {
    for (uint32_t button = 0; button < MOTECH_TICK_BUTTONS_MAX; button++) {
        uint64_t bit = UINT64_C(1) << button;
        bool down = (held & bit) != 0;
        bool edge = down != ((match->held & bit) != 0);
        bool full = edge && match->edges == MOTECH_TICK_EDGES_MAX;
        int status = motech_tick_input_record(match->input, button, down);
        if (status != (full ? MOTECH_ERR_FULL : MOTECH_OK)) {
            match->broken = "only a full window refuses an edge";
        }
        if (edge && !full) {
            model_edge(match, bit, down);
        }
    }
}

static void tick(Match *match) {
    MoTechTickInput got = {0};
    if (motech_tick_input_commit(match->input, RATE, &got) != MOTECH_OK) {
        match->broken = "a good rate commits";
        return;
    }
    if (got.held_now != match->held || got.pressed_in_window != match->pressed ||
        got.released_in_window != match->released ||
        got.active_in_window != (match->held | match->pressed) || got.tick != match->tick) {
        match->broken = "a tick holds each edge of its window";
    }
    match->tick++;
    match->pressed = 0;
    match->released = 0;
    match->edges = 0;
}

static void step_match(void *world, const MoTechFuzzStep *step) {
    Match *match = (Match *)world;
    poll_buttons(match, step->held);
    if (step->action == ACTION_POLL_AND_TICK) {
        tick(match);
    }
}

static const char *broken_match(const void *world) {
    return ((const Match *)world)->broken;
}

static void close_match(void *world) {
    Match *match = (Match *)world;
    motech_tick_input_destroy(match->input);
    free(match);
}

static const MoTechFuzzDriver DRIVER = {.actions = ACTION_COUNT,
                                        .buttons = MOTECH_TICK_BUTTONS_MAX,
                                        .open = open_match,
                                        .step = step_match,
                                        .broken = broken_match,
                                        .close = close_match};
const MoTechFuzzTarget motech_fuzz_target = {.driver = &DRIVER};
