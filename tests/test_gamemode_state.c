#include "motech/gamemode_state.h"

#include "fake_modes.h"

/* The state part of a match: save, restore and hash, and every block that it must refuse. */

constexpr uint32_t SEATS = 6;
constexpr uint32_t TEAMS = 3;
constexpr size_t SEAT_BYTES = 48;
constexpr size_t TEAM_BYTES = 16;
constexpr size_t FIXED_BYTES = 32 + 168 + 256; /* the id, the fixed words, the private bytes */
constexpr size_t PART_BYTES = FIXED_BYTES + SEATS * SEAT_BYTES + TEAMS * TEAM_BYTES;
constexpr size_t WORDS_AT = 32;
constexpr size_t PHASE_AT = WORDS_AT + 16;
constexpr size_t RATE_AT = WORDS_AT + 28;
constexpr size_t ROUND_SEAT_AT = WORDS_AT + 48;
constexpr size_t RESULT_TEAM_AT = WORDS_AT + 64;
constexpr size_t OBJECT_AT = WORDS_AT + 72;
constexpr size_t TEAMS_AT = WORDS_AT + 168;
constexpr size_t SEATS_AT = TEAMS_AT + TEAMS * TEAM_BYTES;
constexpr size_t SEAT_TEAM_AT = 36;
constexpr size_t SEAT_HOME_AT = 40;

/* A title, its registry and the part of its match. */
typedef struct Saved {
    FakeTitle title;
    MoTechGameModes modes;
    MoTechGameMatchState state;
    MoTechStatePart part;
} Saved;

static void begin(Saved *saved, const MoTechGameModeDef *mode, const int32_t *values,
                  uint32_t teams) {
    *saved = (Saved){0};
    for (uint32_t i = 0; i < FAKE_MODE_COUNT; i++) {
        CHECK_EQ(motech_game_modes_register(&saved->modes, FAKE_MODES[i]), MOTECH_OK);
    }
    fake_seat(&saved->title, SEATS, teams);
    MoTechGameSetup setup = fake_setup(&saved->title, mode, values, SEATS, teams);
    CHECK_EQ(motech_game_match_start(&saved->title.step, &setup), MOTECH_OK);
    saved->state = (MoTechGameMatchState){.match = &saved->title.match, .modes = &saved->modes};
    CHECK_EQ(motech_game_match_state_part(&saved->state, &saved->part), MOTECH_OK);
    fake_spawn_all(&saved->title);
}

/* Some ticks of a match with an object, where each number depends on those before. */
static void play(FakeTitle *title) {
    for (uint32_t i = 0; i < 40; i++) {
        uint32_t victim = (i * 5 + 1) % SEATS;
        uint32_t credited = (victim + 1 + i % 3) % SEATS;
        if (title->match.objects[0].state != MOTECH_GAME_OBJECT_CARRIED) {
            CHECK_EQ(motech_game_match_touched(fake_step(title), credited, 0), MOTECH_OK);
        }
        if (i % 4 == 3) {
            CHECK_EQ(motech_game_match_eliminated(fake_step(title), victim, credited), MOTECH_OK);
            CHECK_EQ(motech_game_match_spawned(fake_step(title), victim), MOTECH_OK);
        }
        title->match.bytes[i] = (uint8_t)(i + title->seats[credited].hold_ticks);
        CHECK_EQ(motech_game_match_tick(fake_step(title)), MOTECH_OK);
    }
}

static uint64_t hash_of(const Saved *saved) {
    uint64_t hash = 0;
    CHECK_EQ(saved->part.hash(saved->part.self, &hash), MOTECH_OK);
    return hash;
}

static void test_round_trip(void) {
    static Saved saved;
    static uint8_t block[4096];
    begin(&saved, &HOLD_MODE, (int32_t[]){90, 0}, TEAMS);
    CHECK_STR(saved.part.name, "game mode");
    CHECK_EQ(saved.part.max_bytes, PART_BYTES);
    const MoTechStateSet set = {.parts = &saved.part, .count = 1};
    CHECK_EQ(motech_state_check(&set), MOTECH_OK);
    play(&saved.title);

    size_t size = 0;
    CHECK(motech_state_bytes(&set) <= sizeof(block));
    CHECK_EQ(motech_state_save(&set, block, sizeof(block), &size), MOTECH_OK);
    const uint64_t at_save = hash_of(&saved);
    const MoTechGameSeat seat = saved.title.seats[2];
    play(&saved.title);
    const uint64_t later = hash_of(&saved);
    CHECK(later != at_save);
    CHECK_EQ(motech_state_restore(&set, block, size), MOTECH_OK);
    CHECK_EQ(hash_of(&saved), at_save);
    CHECK_EQ(memcmp(&saved.title.seats[2], &seat, sizeof(seat)), 0);
    CHECK(saved.title.match.seats == saved.title.seats); /* the arrays of the caller stay */
    play(&saved.title); /* the same facts give the same match again */
    CHECK_EQ(hash_of(&saved), later);
}

/* The bytes are equal on every machine, so their order is fixed here. */
static void test_layout(void) {
    static Saved saved;
    uint8_t bytes[PART_BYTES];
    size_t size = 0;
    begin(&saved, &HOLD_MODE, (int32_t[]){90, 60}, TEAMS);
    saved.title.match.tick = 0x0102030405060708u;
    saved.title.match.bytes[0] = 0xab;
    saved.title.seats[1].score = -2;
    saved.title.teams[2].rounds = 9;
    CHECK_EQ(saved.part.save(saved.part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    CHECK_EQ(size, PART_BYTES);
    CHECK_EQ(memcmp(bytes, "hold-1\0", 7), 0);
    CHECK_EQ(motech_state_get_u32(bytes + WORDS_AT), SEATS);
    CHECK_EQ(motech_state_get_u32(bytes + WORDS_AT + 4), TEAMS);
    CHECK_EQ(motech_state_get_u64(bytes + WORDS_AT + 8), 0x0102030405060708u);
    CHECK_EQ(motech_state_get_u32(bytes + PHASE_AT), (uint32_t)MOTECH_GAME_PHASE_PLAY);
    CHECK_EQ(motech_state_get_u32(bytes + RATE_AT), FAKE_TICKS_PER_SECOND);
    CHECK_EQ(motech_state_get_u32(bytes + WORDS_AT + 32), 900u);
    CHECK_EQ(motech_state_get_u32(bytes + ROUND_SEAT_AT), MOTECH_GAME_SEAT_NONE);
    CHECK_EQ(motech_state_get_u32(bytes + OBJECT_AT), (uint32_t)MOTECH_GAME_OBJECT_HOME);
    CHECK_EQ(motech_state_get_u32(bytes + TEAMS_AT + 2 * TEAM_BYTES + 12), 9u);
    CHECK_EQ(motech_state_get_u32(bytes + SEATS_AT + SEAT_BYTES + 4), UINT32_MAX - 1);
    CHECK_EQ(motech_state_get_u32(bytes + SEATS_AT + SEAT_BYTES + SEAT_HOME_AT), 1u);
    CHECK_EQ(bytes[SEATS_AT + SEATS * SEAT_BYTES], 0xab);
    CHECK_EQ(hash_of(&saved), motech_state_mix(MOTECH_STATE_HASH_START, bytes, size));
    CHECK_EQ(saved.part.save(saved.part.self, bytes, size - 1, &size), MOTECH_ERR_FULL);
}

/* Every member that a mode may write reaches the hash. */
static void test_hash_sees_all(void) {
    static Saved saved;
    begin(&saved, &HOLD_MODE, (int32_t[]){90, 60}, TEAMS);
    uint64_t before = hash_of(&saved);
    uint32_t *words[] = {&saved.title.seats[SEATS - 1].tier,   &saved.title.seats[0].flags,
                         &saved.title.teams[TEAMS - 1].rounds, &saved.title.match.round,
                         &saved.title.match.round_ticks,       &saved.title.match.round_result.rule,
                         &saved.title.match.result.rule,       &saved.title.match.objects[7].since};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        (*words[i])++;
        uint64_t after = hash_of(&saved);
        CHECK(after != before);
        before = after;
    }
    saved.title.match.rules[3]++;
    CHECK(hash_of(&saved) != before);
    before = hash_of(&saved);
    saved.title.match.bytes[MOTECH_GAME_PRIVATE_BYTES - 1]++;
    CHECK(hash_of(&saved) != before);
}

/* One word of a block and the value that makes it wrong. */
typedef struct Fault {
    size_t at;
    uint32_t value;
} Fault;

static void test_bad_blocks(void) {
    static Saved saved;
    uint8_t good[PART_BYTES];
    size_t size = 0;
    begin(&saved, &HOLD_MODE, (int32_t[]){90, 60}, TEAMS);
    CHECK_EQ(saved.part.save(saved.part.self, good, sizeof(good), &size), MOTECH_OK);
    play(&saved.title);
    const uint64_t kept = hash_of(&saved);
    static const Fault FAULTS[] = {
        {WORDS_AT, SEATS + 1},
        {WORDS_AT + 4, TEAMS - 1},
        {PHASE_AT, MOTECH_GAME_PHASE_IDLE},
        {PHASE_AT, MOTECH_GAME_PHASE_MATCH_OVER + 1},
        {RATE_AT, 0},
        {ROUND_SEAT_AT, SEATS},
        {RESULT_TEAM_AT, TEAMS},
        {OBJECT_AT, MOTECH_GAME_OBJECT_DROPPED + 1},
        {OBJECT_AT, MOTECH_GAME_OBJECT_CARRIED}, /* by nobody */
        {OBJECT_AT + 8, 0},                      /* a carrier of an object at home */
        {SEATS_AT + SEAT_TEAM_AT, TEAMS},
        {SEATS_AT + (SEATS - 1) * SEAT_BYTES + SEAT_HOME_AT, TEAMS},
    };
    for (size_t i = 0; i < sizeof(FAULTS) / sizeof(FAULTS[0]); i++) {
        uint8_t bad[PART_BYTES];
        memcpy(bad, good, sizeof(bad));
        motech_state_put_u32(bad + FAULTS[i].at, FAULTS[i].value);
        CHECK_EQ(saved.part.restore(saved.part.self, bad, sizeof(bad)), MOTECH_ERR_FORMAT);
        CHECK_EQ(hash_of(&saved), kept); /* nothing changed */
    }
    CHECK_EQ(saved.part.restore(saved.part.self, good, sizeof(good) - 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(saved.part.restore(saved.part.self, good, 0), MOTECH_ERR_FORMAT);
    uint8_t name[PART_BYTES];
    memcpy(name, good, sizeof(name));
    memset(name, 'a', MOTECH_GAME_MODE_ID_BYTES); /* an id without an end */
    CHECK_EQ(saved.part.restore(saved.part.self, name, sizeof(name)), MOTECH_ERR_FORMAT);
    name[4] = 0;
    CHECK_EQ(saved.part.restore(saved.part.self, name, sizeof(name)), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(hash_of(&saved), kept);
    CHECK_EQ(saved.part.restore(saved.part.self, good, sizeof(good)), MOTECH_OK);
    CHECK_EQ(saved.title.match.tick, 0u);
}

/* A restore finds the mode by its id, also when another one runs now. */
static void test_other_mode(void) {
    static Saved saved;
    uint8_t bytes[PART_BYTES];
    size_t size = 0;
    begin(&saved, &LAST_MODE, (int32_t[]){2, 0}, TEAMS);
    CHECK_EQ(saved.part.save(saved.part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    begin(&saved, &HOLD_MODE, (int32_t[]){90, 60}, TEAMS);
    CHECK_EQ(saved.part.restore(saved.part.self, bytes, size), MOTECH_OK);
    CHECK(saved.title.match.mode == &LAST_MODE);
    CHECK_EQ(motech_game_rule(&saved.title.match, MOTECH_GAME_RULE_ROUNDS), 2);
}

static void test_part_refusals(void) {
    static Saved saved;
    begin(&saved, &HOLD_MODE, (int32_t[]){90, 60}, 0);
    MoTechStatePart part = {0};
    CHECK_EQ(saved.part.max_bytes, FIXED_BYTES + SEATS * SEAT_BYTES);
    CHECK_EQ(motech_game_match_state_part(nullptr, &part), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_state_part(&saved.state, nullptr), MOTECH_ERR_INVALID);
    MoTechGameMatchState state = {.match = &saved.title.match};
    CHECK_EQ(motech_game_match_state_part(&state, &part), MOTECH_ERR_INVALID);
    state = (MoTechGameMatchState){.modes = &saved.modes};
    CHECK_EQ(motech_game_match_state_part(&state, &part), MOTECH_ERR_INVALID);
    MoTechGameMatch match = {0};
    state.match = &match;
    CHECK_EQ(motech_game_match_state_part(&state, &part), MOTECH_ERR_INVALID);
    CHECK(part.save == nullptr);
    /* arrays without a match have nothing to save yet, but can take a restore */
    match.seats = saved.title.seats;
    match.seat_count = SEATS;
    CHECK_EQ(motech_game_match_state_part(&state, &part), MOTECH_OK);
    uint8_t bytes[PART_BYTES];
    size_t size = 0;
    uint64_t hash = 0;
    CHECK_EQ(part.save(part.self, bytes, sizeof(bytes), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(part.hash(part.self, &hash), MOTECH_ERR_INVALID);
    CHECK_EQ(saved.part.save(saved.part.self, bytes, sizeof(bytes), &size), MOTECH_OK);
    CHECK_EQ(part.restore(part.self, bytes, size), MOTECH_OK);
    CHECK(match.mode == &HOLD_MODE);
    match.seat_count = UINT32_MAX - 1; /* larger than any part */
    CHECK_EQ(motech_game_match_state_part(&state, &part), MOTECH_ERR_FULL);
}

int main(void) {
    test_begin();
    test_round_trip();
    test_layout();
    test_hash_sees_all();
    test_bad_blocks();
    test_other_mode();
    test_part_refusals();
    return test_finish();
}
