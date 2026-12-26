#include "motech/gamemode_state.h"

#include <stddef.h>
#include <string.h>

/*
 * The canonical bytes of a match are the id of its mode, the fixed words, the teams, the seats and
 * the private bytes. Every record of them holds 32 bit words only, each with the lowest byte first.
 */

constexpr size_t WORD_BYTES = sizeof(uint32_t);
constexpr unsigned WORD_BITS = 32;

/** The words of a match that every match has. */
typedef struct FixedWords {
    uint32_t seat_count;
    uint32_t team_count;
    uint32_t tick_low;
    uint32_t tick_high;
    uint32_t phase;
    uint32_t round;
    uint32_t round_ticks;
    uint32_t ticks_per_second;
    int32_t rules[MOTECH_GAME_RULES_MAX];
    MoTechGameResult round_result;
    MoTechGameResult result;
    MoTechGameObject objects[MOTECH_GAME_OBJECTS_MAX];
} FixedWords;

constexpr size_t SEAT_WORDS = 12;
constexpr size_t TEAM_WORDS = 4;
constexpr size_t PLAIN_WORDS = 8;
constexpr size_t RESULT_WORDS = 3;
constexpr size_t OBJECT_WORDS = 3;
constexpr size_t FIXED_WORDS =
    PLAIN_WORDS + MOTECH_GAME_RULES_MAX + 2 * RESULT_WORDS + MOTECH_GAME_OBJECTS_MAX * OBJECT_WORDS;
static_assert(sizeof(MoTechGameSeat) == SEAT_WORDS * WORD_BYTES, "a seat has no padding");
static_assert(sizeof(MoTechGameTeam) == TEAM_WORDS * WORD_BYTES, "a team has no padding");
static_assert(sizeof(FixedWords) == FIXED_WORDS * WORD_BYTES, "the fixed words have no padding");

/** Where canonical bytes go: into a buffer, or into a hash when there is none. */
typedef struct Sink {
    uint8_t *at;
    uint64_t hash;
} Sink;

/** Hands bytes to the sink as they are. */
static void put_bytes(Sink *sink, const uint8_t *bytes, size_t size) {
    if (sink->at == nullptr) {
        sink->hash = motech_state_mix(sink->hash, bytes, size);
        return;
    }
    memcpy(sink->at, bytes, size);
    sink->at += size;
}

/** Hands a record of 32 bit words to the sink. */
static void put_words(Sink *sink, const void *record, size_t size) {
    const uint8_t *from = record;
    for (size_t i = 0; i < size; i += WORD_BYTES) {
        uint32_t word = 0;
        uint8_t bytes[WORD_BYTES];
        memcpy(&word, from + i, WORD_BYTES);
        motech_state_put_u32(bytes, word);
        put_bytes(sink, bytes, WORD_BYTES);
    }
}

/** Reads a record of 32 bit words and returns the place after it. */
static const uint8_t *take_words(const uint8_t *at, void *record, size_t size) {
    uint8_t *to = record;
    for (size_t i = 0; i < size; i += WORD_BYTES) {
        uint32_t word = motech_state_get_u32(at + i);
        memcpy(to + i, &word, WORD_BYTES);
    }
    return at + size;
}

/** The size of the canonical bytes of a match, which its seats and teams set. */
static uint64_t match_bytes(const MoTechGameMatch *match) {
    return MOTECH_GAME_MODE_ID_BYTES + sizeof(FixedWords) + MOTECH_GAME_PRIVATE_BYTES +
           (uint64_t)match->seat_count * sizeof(MoTechGameSeat) +
           (uint64_t)match->team_count * sizeof(MoTechGameTeam);
}

/** Hands the canonical bytes of a match to the sink. */
static void put_match(Sink *sink, const MoTechGameMatch *match) {
    uint8_t id[MOTECH_GAME_MODE_ID_BYTES] = {0};
    memcpy(id, match->mode->id, strlen(match->mode->id));
    put_bytes(sink, id, sizeof(id));
    FixedWords words = {.seat_count = match->seat_count,
                        .team_count = match->team_count,
                        .tick_low = (uint32_t)match->tick,
                        .tick_high = (uint32_t)(match->tick >> WORD_BITS),
                        .phase = match->phase,
                        .round = match->round,
                        .round_ticks = match->round_ticks,
                        .ticks_per_second = match->ticks_per_second,
                        .round_result = match->round_result,
                        .result = match->result};
    memcpy(words.rules, match->rules, sizeof(words.rules));
    memcpy(words.objects, match->objects, sizeof(words.objects));
    put_words(sink, &words, sizeof(words));
    for (uint32_t i = 0; i < match->team_count; i++) {
        put_words(sink, &match->teams[i], sizeof(MoTechGameTeam));
    }
    for (uint32_t i = 0; i < match->seat_count; i++) {
        put_words(sink, &match->seats[i], sizeof(MoTechGameSeat));
    }
    put_bytes(sink, match->bytes, sizeof(match->bytes));
}

/** Saves the canonical bytes of the match. */
static int save_match(void *self, void *bytes, size_t capacity, size_t *size) {
    const MoTechGameMatchState *state = self;
    if (state->match->mode == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t need = match_bytes(state->match);
    if (need > capacity) {
        return MOTECH_ERR_FULL;
    }
    Sink sink = {.at = bytes};
    put_match(&sink, state->match);
    *size = (size_t)need;
    return MOTECH_OK;
}

/** Digests the canonical bytes of the match. */
static int hash_match(void *self, uint64_t *out) {
    const MoTechGameMatchState *state = self;
    if (state->match->mode == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    Sink sink = {.at = nullptr, .hash = MOTECH_STATE_HASH_START};
    put_match(&sink, state->match);
    *out = sink.hash;
    return MOTECH_OK;
}

/** True when a saved index stays inside an array of the match, or names nothing. */
static bool inside(uint32_t index, uint32_t count) {
    static_assert(MOTECH_GAME_SEAT_NONE == MOTECH_GAME_TEAM_NONE, "one value names nothing");
    return index < count || index == MOTECH_GAME_SEAT_NONE;
}

/** True when an object is in a known state and only a carried one has a carrier. */
static bool object_ok(MoTechGameObject object, uint32_t seats) {
    if (object.state == MOTECH_GAME_OBJECT_CARRIED) {
        return object.carrier < seats;
    }
    return object.state <= MOTECH_GAME_OBJECT_DROPPED && object.carrier == MOTECH_GAME_SEAT_NONE;
}

/** True when the fixed words fit the arrays of the match and name nothing outside them. */
static bool words_ok(const FixedWords *words, const MoTechGameMatch *match) {
    uint32_t seats = match->seat_count;
    uint32_t teams = match->team_count;
    bool resized = words->seat_count != seats || words->team_count != teams;
    bool phase_bad =
        words->phase == MOTECH_GAME_PHASE_IDLE || words->phase > MOTECH_GAME_PHASE_MATCH_OVER;
    bool refused = resized || phase_bad || words->ticks_per_second == 0;
    refused = refused || !inside(words->round_result.seat, seats) ||
              !inside(words->round_result.team, teams);
    refused = refused || !inside(words->result.seat, seats) || !inside(words->result.team, teams);
    if (refused) {
        return false;
    }
    for (size_t i = 0; i < MOTECH_GAME_OBJECTS_MAX; i++) {
        if (!object_ok(words->objects[i], seats)) {
            return false;
        }
    }
    return true;
}

/** True when every saved seat names a team of the match or none. */
static bool seats_ok(const uint8_t *at, const MoTechGameMatch *match) {
    for (uint32_t i = 0; i < match->seat_count; i++) {
        MoTechGameSeat seat;
        at = take_words(at, &seat, sizeof(seat));
        if (!inside(seat.team, match->team_count) || !inside(seat.home_team, match->team_count)) {
            return false;
        }
    }
    return true;
}

/** Checks the canonical bytes of a match, then brings it back to them. */
static int restore_match(void *self, const void *bytes, size_t size) {
    const MoTechGameMatchState *state = self;
    MoTechGameMatch *match = state->match;
    const uint8_t *at = bytes;
    if (size != match_bytes(match) || memchr(at, 0, MOTECH_GAME_MODE_ID_BYTES) == nullptr) {
        return MOTECH_ERR_FORMAT;
    }
    const MoTechGameModeDef *mode = motech_game_modes_find(state->modes, (const char *)at);
    if (mode == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    FixedWords words;
    at = take_words(at + MOTECH_GAME_MODE_ID_BYTES, &words, sizeof(words));
    if (!words_ok(&words, match) ||
        !seats_ok(at + (size_t)match->team_count * sizeof(MoTechGameTeam), match)) {
        return MOTECH_ERR_FORMAT;
    }
    match->mode = mode;
    match->tick = ((uint64_t)words.tick_high << WORD_BITS) | words.tick_low;
    match->phase = words.phase;
    match->round = words.round;
    match->round_ticks = words.round_ticks;
    match->ticks_per_second = words.ticks_per_second;
    match->round_result = words.round_result;
    match->result = words.result;
    memcpy(match->rules, words.rules, sizeof(words.rules));
    memcpy(match->objects, words.objects, sizeof(words.objects));
    for (uint32_t i = 0; i < match->team_count; i++) {
        at = take_words(at, &match->teams[i], sizeof(MoTechGameTeam));
    }
    for (uint32_t i = 0; i < match->seat_count; i++) {
        at = take_words(at, &match->seats[i], sizeof(MoTechGameSeat));
    }
    memcpy(match->bytes, at, sizeof(match->bytes));
    return MOTECH_OK;
}

int motech_game_match_state_part(MoTechGameMatchState *state, MoTechStatePart *out) {
    bool unbound = !state || !out || !state->match;
    if (unbound || !state->modes || !state->match->seats) {
        return MOTECH_ERR_INVALID;
    }
    uint64_t need = match_bytes(state->match);
    if (need > MOTECH_STATE_PART_MAX_BYTES) {
        return MOTECH_ERR_FULL;
    }
    *out = (MoTechStatePart){.name = "game mode",
                             .self = state,
                             .max_bytes = (size_t)need,
                             .save = save_match,
                             .restore = restore_match,
                             .hash = hash_match};
    return MOTECH_OK;
}
