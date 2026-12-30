#include "fake_modes.h"

/* Whole matches of five small modes, the refusals of every call and a match without a player cap.
 */

static void begin(FakeTitle *title, const MoTechGameModeDef *mode, const int32_t *values,
                  uint32_t seats, uint32_t teams) {
    fake_seat(title, seats, teams);
    /* spare teams let a mode give each solo seat its own */
    uint32_t storage = teams == 0 && mode->teams_max == MOTECH_GAME_UNCAPPED ? seats : teams;
    MoTechGameSetup setup = fake_setup(title, mode, values, seats, storage);
    CHECK_EQ(motech_game_match_start(&title->step, &setup), MOTECH_OK);
    CHECK_EQ(title->match.phase, MOTECH_GAME_PHASE_PLAY);
    CHECK_EQ(title->match.round, 1u);
}

static void fell(FakeTitle *title, uint32_t victim, uint32_t credited) {
    CHECK_EQ(motech_game_match_eliminated(fake_step(title), victim, credited), MOTECH_OK);
}

static void ticks(FakeTitle *title, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        CHECK_EQ(motech_game_match_tick(fake_step(title)), MOTECH_OK);
    }
}

static void check_result(MoTechGameResult result, uint32_t seat, uint32_t team, uint32_t rule) {
    CHECK_EQ(result.seat, seat);
    CHECK_EQ(result.team, team);
    CHECK_EQ(result.rule, rule);
}

constexpr uint32_t NONE = MOTECH_GAME_SEAT_NONE;

static void test_points_solo(void) {
    FakeTitle title;
    begin(&title, &POINTS_MODE, (int32_t[]){2, 60}, 3, 0);
    CHECK_EQ(title.match.rules[0], 2);
    CHECK_EQ(title.match.rules[1], 600); /* seconds are ticks */
    fake_spawn_all(&title);
    fell(&title, 1, 0);
    CHECK_EQ(title.step.effect_count, 1u);
    CHECK_EQ(title.effects[0].kind, MOTECH_GAME_EFFECT_RESPAWN);
    CHECK_EQ(title.effects[0].seat, 1u);
    CHECK_EQ(title.seats[0].score, 1);
    CHECK_EQ(title.seats[0].eliminations, 1u);
    CHECK_EQ(title.seats[1].falls, 1u);
    /* one fall never counts twice */
    CHECK_EQ(motech_game_match_eliminated(fake_step(&title), 1, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(title.seats[1].falls, 1u);
    fell(&title, 2, 2);
    CHECK_EQ(title.seats[2].score, -1);
    CHECK_EQ(title.seats[2].eliminations, 0u);
    fake_spawn_all(&title);
    fell(&title, 1, NONE);
    CHECK_EQ(title.seats[1].score, -1);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
    fell(&title, 2, 0);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    check_result(title.match.result, 0, NONE, MOTECH_GAME_RULE_SCORE);
    CHECK_EQ(motech_game_match_tick(fake_step(&title)), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_next_round(fake_step(&title)), MOTECH_ERR_INVALID);
}

static void test_points_teams_and_time(void) {
    FakeTitle title;
    begin(&title, &POINTS_MODE, (int32_t[]){0, 1}, 4, 2);
    fake_spawn_all(&title);
    fell(&title, 1, 0);
    fell(&title, 2, 0); /* its own team mate */
    CHECK_EQ(title.match.teams[0].score, 0);
    CHECK_EQ(title.seats[0].eliminations, 2u);
    fake_spawn_all(&title);
    fell(&title, 0, 3);
    CHECK_EQ(title.match.teams[1].score, 1);
    ticks(&title, 9);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
    ticks(&title, 1);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    check_result(title.match.result, NONE, 1, MOTECH_GAME_RULE_SECONDS);

    begin(&title, &POINTS_MODE, (int32_t[]){0, 1}, 4, 2);
    ticks(&title, 10); /* equal sides draw */
    check_result(title.match.result, NONE, NONE, MOTECH_GAME_RULE_SECONDS);

    begin(&title, &POINTS_MODE, (int32_t[]){0, 0}, 2, 0);
    ticks(&title, 100); /* without a limit it goes on */
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
    CHECK_EQ(title.match.tick, 100u);
}

static void test_leader_left(void) {
    FakeTitle title;
    begin(&title, &POINTS_MODE, (int32_t[]){0, 1}, 3, 0);
    fake_spawn_all(&title);
    fell(&title, 1, 0);
    CHECK_EQ(motech_game_match_left(fake_step(&title), 0), MOTECH_OK);
    CHECK_EQ(title.seats[0].flags, 0u);
    CHECK_EQ(motech_game_match_left(fake_step(&title), 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_eliminated(fake_step(&title), 2, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(title.seats[2].falls, 0u);
    fell(&title, 2, 2);
    ticks(&title, 10); /* 0 beats -1, and the seat that left had 1 */
    check_result(title.match.result, 1, NONE, MOTECH_GAME_RULE_SECONDS);
}

static void test_hold(void) {
    FakeTitle title;
    begin(&title, &HOLD_MODE, (int32_t[]){1, 60}, 4, 2);
    CHECK_EQ(title.match.objects[0].state, MOTECH_GAME_OBJECT_HOME);
    CHECK_EQ(title.effects[0].kind, MOTECH_GAME_EFFECT_OBJECT_HOME);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 1, 0), MOTECH_ERR_INVALID);
    fake_spawn_all(&title);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 1, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 1, 8), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 1, 0), MOTECH_OK);
    CHECK_EQ(title.match.objects[0].carrier, 1u);
    CHECK((title.seats[1].flags & MOTECH_GAME_SEAT_CARRIES) != 0);
    CHECK((title.seats[1].flags & MOTECH_GAME_SEAT_RESTRICT_ATTACK) != 0);
    ticks(&title, 6);
    CHECK_EQ(title.seats[1].hold_ticks, 6u);
    CHECK_EQ(title.match.teams[1].hold_ticks, 6u);
    fell(&title, 1, 0);
    CHECK_EQ(title.effects[0].kind, MOTECH_GAME_EFFECT_OBJECT_DROP);
    CHECK_EQ(title.effects[0].seat, 1u);
    CHECK_EQ(title.effects[1].kind, MOTECH_GAME_EFFECT_RESPAWN);
    CHECK_EQ(title.match.objects[0].state, MOTECH_GAME_OBJECT_DROPPED);
    CHECK_EQ(title.match.objects[0].carrier, NONE);
    CHECK_EQ(title.seats[1].flags, (uint32_t)MOTECH_GAME_SEAT_PRESENT);
    ticks(&title, 9);
    CHECK_EQ(title.match.objects[0].state, MOTECH_GAME_OBJECT_DROPPED);
    ticks(&title, 1);
    CHECK_EQ(title.match.objects[0].state, MOTECH_GAME_OBJECT_HOME);
    CHECK_EQ(title.match.objects[0].since, 0u);
    /* the team goes on counting through another seat */
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 3, 0), MOTECH_OK);
    ticks(&title, 4);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    check_result(title.match.result, NONE, 1, MOTECH_GAME_RULE_HOLD_SECONDS);
}

static void test_carrier_left(void) {
    FakeTitle title;
    begin(&title, &HOLD_MODE, (int32_t[]){30, 0}, 2, 0);
    fake_spawn_all(&title);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 0, 0), MOTECH_OK);
    CHECK_EQ(motech_game_match_left(fake_step(&title), 0), MOTECH_OK);
    CHECK_EQ(title.match.objects[0].state, MOTECH_GAME_OBJECT_DROPPED);
    CHECK_EQ(title.seats[0].flags, 0u);
}

static void test_last_solo_rounds(void) {
    FakeTitle title;
    begin(&title, &LAST_MODE, (int32_t[]){2, 1}, 3, 0);
    CHECK_EQ(title.step.effect_count, 3u);
    fake_spawn_all(&title);
    fell(&title, 0, 1);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), 0), MOTECH_ERR_INVALID); /* OUT */
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
    fell(&title, 1, 2);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_ROUND_OVER);
    check_result(title.match.round_result, 2, NONE, 0);
    CHECK_EQ(title.seats[2].rounds, 1u);
    CHECK_EQ(motech_game_match_left(fake_step(&title), 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_next_round(fake_step(&title)), MOTECH_OK);
    CHECK_EQ(title.match.round, 2u);
    CHECK_EQ(title.match.round_ticks, 0u);
    CHECK_EQ(title.seats[0].flags, (uint32_t)MOTECH_GAME_SEAT_PRESENT);
    CHECK_EQ(title.seats[2].flags, (uint32_t)MOTECH_GAME_SEAT_PRESENT); /* spawns again */
    ticks(&title, 10); /* time gives the round to nobody, also with a leader */
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_ROUND_OVER);
    check_result(title.match.round_result, NONE, NONE, MOTECH_GAME_RULE_SECONDS);
    CHECK_EQ(title.seats[2].rounds, 1u);
    CHECK_EQ(motech_game_match_next_round(fake_step(&title)), MOTECH_OK);
    fake_spawn_all(&title);
    fell(&title, 0, 2);
    CHECK_EQ(motech_game_match_left(fake_step(&title), 1), MOTECH_OK); /* one seat is left */
    CHECK_EQ(title.seats[2].rounds, 2u);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    check_result(title.match.round_result, 2, NONE, 0);
    check_result(title.match.result, 2, NONE, MOTECH_GAME_RULE_ROUNDS);
}

static void test_last_teams(void) {
    FakeTitle title;
    begin(&title, &LAST_MODE, (int32_t[]){1, 0}, 6, 3);
    fake_spawn_all(&title);
    fell(&title, 0, 1);
    fell(&title, 3, 1); /* team 0 is out */
    fell(&title, 1, 2);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
    fell(&title, 4, 2);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    CHECK_EQ(title.match.teams[2].rounds, 1u);
    CHECK_EQ(title.seats[2].rounds, 0u);
    check_result(title.match.result, NONE, 2, MOTECH_GAME_RULE_ROUNDS);
}

static void test_recruit(void) {
    FakeTitle title;
    begin(&title, &RECRUIT_MODE, (int32_t[]){2, 1}, 3, 0);
    for (uint32_t i = 0; i < 3; i++) {
        CHECK_EQ(title.seats[i].team, i); /* solo seats have a team each */
        CHECK_EQ(title.seats[i].home_team, i);
    }
    fake_spawn_all(&title);
    fell(&title, 1, 2);
    CHECK_EQ(title.seats[1].team, 2u);
    CHECK_EQ(title.seats[2].round_score, 1);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
    fake_spawn_all(&title);
    fell(&title, 1, 2); /* a mate is no recruit */
    CHECK_EQ(title.seats[2].round_score, 1);
    fell(&title, 0, 2);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_ROUND_OVER);
    check_result(title.match.round_result, NONE, 2, 0);
    CHECK_EQ(title.seats[2].score, 2);
    CHECK_EQ(title.seats[2].round_score, 2);
    CHECK_EQ(motech_game_match_next_round(fake_step(&title)), MOTECH_OK);
    CHECK_EQ(title.seats[2].score, 2);
    CHECK_EQ(title.seats[2].round_score, 0);
    CHECK_EQ(title.seats[0].team, 0u);
    CHECK_EQ(title.seats[1].team, 1u);
    fake_spawn_all(&title);
    fell(&title, 0, 1);
    ticks(&title, 10); /* the most recruits win on time */
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_ROUND_OVER);
    check_result(title.match.round_result, NONE, 1, MOTECH_GAME_RULE_SECONDS);
    CHECK_EQ(motech_game_match_next_round(fake_step(&title)), MOTECH_OK);
    fake_spawn_all(&title);
    fell(&title, 0, 1);
    fell(&title, 2, 1);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    check_result(title.match.result, NONE, 1, MOTECH_GAME_RULE_ROUNDS);
}

static void test_recruit_needs_teams(void) {
    FakeTitle title;
    fake_seat(&title, 3, 0);
    int32_t values[] = {1, 0};
    MoTechGameSetup setup = fake_setup(&title, &RECRUIT_MODE, values, 3, 0);
    /* no team records to give, so the mode refuses and the match is over */
    CHECK_EQ(motech_game_match_start(&title.step, &setup), MOTECH_ERR_INVALID);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    check_result(title.match.result, NONE, NONE, 0);
}

static void test_steps(void) {
    FakeTitle title;
    begin(&title, &STEPS_MODE, (int32_t[]){2}, 3, 0);
    CHECK_EQ(title.seats[1].lives, 2);
    fake_spawn_all(&title);
    CHECK((title.seats[1].flags & MOTECH_GAME_SEAT_RESTRICT_PICKUP) != 0);
    fell(&title, 1, 0);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), 1), MOTECH_OK);
    CHECK_EQ(title.effects[0].kind, MOTECH_GAME_EFFECT_LOADOUT);
    CHECK_EQ(title.effects[0].value, 1);
    fell(&title, 1, 1); /* no better loadout for that one */
    CHECK_EQ(title.seats[1].tier, 1u);
    CHECK((title.seats[1].flags & MOTECH_GAME_SEAT_OUT) != 0);
    CHECK_EQ(title.step.effect_count, 0u);
    fell(&title, 0, 2);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), 0), MOTECH_OK);
    fell(&title, 0, 2);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER); /* a mode without rounds */
    check_result(title.match.result, 2, NONE, 0);
}

static void test_hud(void) {
    FakeTitle title;
    MoTechGameHudItem items[MOTECH_GAME_HUD_MAX] = {0};
    uint32_t count = 7;
    begin(&title, &POINTS_MODE, (int32_t[]){10, 60}, 2, 0);
    ticks(&title, 3);
    CHECK_EQ(motech_game_match_hud(&title.match, 1, items, MOTECH_GAME_HUD_MAX, &count), MOTECH_OK);
    CHECK_EQ(count, 2u);
    CHECK_EQ(items[0].kind, MOTECH_GAME_HUD_SCORE);
    CHECK_EQ(items[0].limit, 10);
    CHECK_EQ(items[1].value, 3);
    CHECK_EQ(items[1].limit, 600);
    CHECK_EQ(motech_game_match_hud(&title.match, 1, items, 1, &count), MOTECH_ERR_FULL);
    CHECK_EQ(count, 2u);
    CHECK_EQ(motech_game_match_hud(&title.match, 2, items, 4, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_hud(nullptr, 0, items, 4, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_hud(&title.match, 0, nullptr, 4, &count), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_hud(&title.match, 0, items, 4, nullptr), MOTECH_ERR_INVALID);
    begin(&title, &LAST_MODE, (int32_t[]){1, 0}, 2, 0);
    CHECK_EQ(motech_game_match_hud(&title.match, 0, items, 4, &count), MOTECH_OK);
    CHECK_EQ(count, 0u);
    const MoTechGameMatch idle = {0};
    CHECK_EQ(motech_game_match_hud(&idle, 0, items, 4, &count), MOTECH_ERR_INVALID);
}

/* Starts with a changed setup and expects a refusal that touches nothing. */
static void refuse_start(FakeTitle *title, MoTechGameSetup setup, int want) {
    uint32_t flags = title->seats[1].flags;
    title->match.tick = 77;
    title->teams[1].score = 5;
    title->seats[1].score = 9;
    CHECK_EQ(motech_game_match_start(fake_step(title), &setup), want);
    CHECK_EQ(title->match.tick, 77u);
    CHECK_EQ(title->match.phase, MOTECH_GAME_PHASE_IDLE);
    CHECK_EQ(title->teams[1].score, 5);
    CHECK_EQ(title->seats[1].score, 9);
    CHECK_EQ(title->seats[1].flags, flags);
}

static void test_start_refusals(void) {
    FakeTitle title;
    fake_seat(&title, 4, 2);
    int32_t values[] = {1, 60};
    const MoTechGameSetup good = fake_setup(&title, &HOLD_MODE, values, 4, 2);
    CHECK_EQ(motech_game_match_start(nullptr, &good), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_start(&title.step, nullptr), MOTECH_ERR_INVALID);
    MoTechGameSetup setup = good;
    setup.mode = nullptr;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    MoTechGameModeDef broken = HOLD_MODE;
    broken.decide = nullptr;
    setup.mode = &broken;
    refuse_start(&title, setup, MOTECH_ERR_CONTRACT);
    setup = good;
    setup.markers = MOTECH_GAME_MARKER_SPAWN_FFA;
    refuse_start(&title, setup, MOTECH_ERR_UNSUPPORTED);
    constexpr uint32_t title_marker = 1u << 20;
    MoTechGameModeDef placed = HOLD_MODE;
    placed.markers |= title_marker;
    setup = good;
    setup.mode = &placed;
    setup.markers = ~title_marker;
    refuse_start(&title, setup, MOTECH_ERR_UNSUPPORTED);
    setup = good;
    setup.seats = nullptr;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup = good;
    setup.seat_count = 0;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup = good;
    setup.teams = nullptr;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup = good;
    setup.team_count = 0; /* the seats name teams that are not there */
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup = good;
    setup.value_count = 1;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup = good;
    setup.values = nullptr;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup = good;
    setup.ticks_per_second = 0;
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    setup.ticks_per_second = INT32_MAX; /* the ticks would not fit */
    refuse_start(&title, setup, MOTECH_ERR_INVALID);
    values[0] = 91;
    refuse_start(&title, good, MOTECH_ERR_INVALID);
    values[0] = -1;
    refuse_start(&title, good, MOTECH_ERR_INVALID);
    values[0] = 1;
    title.seats[1].flags = MOTECH_GAME_SEAT_PRESENT | MOTECH_GAME_SEAT_ALIVE;
    refuse_start(&title, good, MOTECH_ERR_INVALID);
    title.seats[1].flags = MOTECH_GAME_SEAT_PRESENT;
    title.step.random = nullptr;
    refuse_start(&title, good, MOTECH_ERR_INVALID);
    title.step.random = &title.random;
    CHECK_EQ(motech_game_match_start(fake_step(&title), &good), MOTECH_OK);
    CHECK_EQ(title.match.tick, 0u);
    CHECK_EQ(title.teams[1].score, 0);
    CHECK_EQ(title.seats[1].score, 0);
}

static void test_mixed_teams(void) {
    FakeTitle title;
    int32_t values[] = {1, 60};
    fake_seat(&title, 4, 2);
    title.seats[3].team = MOTECH_GAME_TEAM_NONE;
    MoTechGameSetup setup = fake_setup(&title, &HOLD_MODE, values, 4, 2);
    CHECK_EQ(motech_game_match_start(&title.step, &setup), MOTECH_ERR_CONTRACT);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    title.seats[3].flags = 0; /* an empty seat needs no team */
    title.seats[0].flags = MOTECH_GAME_SEAT_PRESENT;
    title.seats[1].flags = MOTECH_GAME_SEAT_PRESENT;
    title.seats[2].flags = MOTECH_GAME_SEAT_PRESENT;
    CHECK_EQ(motech_game_match_start(fake_step(&title), &setup), MOTECH_OK);
    MoTechGameModeDef needs = HOLD_MODE;
    needs.teams_min = 2;
    fake_seat(&title, 4, 0);
    setup = fake_setup(&title, &needs, values, 4, 2);
    CHECK_EQ(motech_game_match_start(&title.step, &setup), MOTECH_ERR_CONTRACT);
}

/* ---- a mode that breaks its contract ---- */

/* What the broken mode answers. A real mode has no such state outside the match. */
typedef struct Broken {
    int rc;
    uint32_t phase;
    MoTechGameResult result;
    uint32_t hud_count;
} Broken;

static Broken g_broken;

static int broken_touched(MoTechGameStep *step, uint32_t seat, uint32_t object) {
    return motech_game_effect(
        step,
        (MoTechGameEffect){.kind = MOTECH_GAME_EFFECT_OBJECT_GIVE, .seat = seat, .object = object});
}

static int broken_start(MoTechGameStep *step) {
    return motech_game_effect(step, (MoTechGameEffect){.kind = MOTECH_GAME_EFFECT_OBJECT_HOME});
}

/* Keeps the object with a seat that fell. */
static int broken_eliminated([[maybe_unused]] MoTechGameStep *step,
                             [[maybe_unused]] uint32_t victim, [[maybe_unused]] uint32_t credited) {
    return MOTECH_OK;
}

static int broken_left([[maybe_unused]] MoTechGameStep *step, [[maybe_unused]] uint32_t seat) {
    return MOTECH_OK;
}

static int broken_decide(MoTechGameStep *step) {
    if (g_broken.phase != MOTECH_GAME_PHASE_PLAY) {
        step->match->phase = g_broken.phase;
        step->match->result = g_broken.result;
        step->match->round_result = g_broken.result;
    }
    return g_broken.rc;
}

static int broken_hud([[maybe_unused]] const MoTechGameMatch *match,
                      [[maybe_unused]] uint32_t viewer, [[maybe_unused]] MoTechGameHudItem *out,
                      [[maybe_unused]] uint32_t capacity, uint32_t *count) {
    *count = g_broken.hud_count;
    return g_broken.rc;
}

static MoTechGameModeDef broken_mode(void) {
    MoTechGameModeDef def = HOLD_MODE;
    def.round_start = broken_start;
    def.tick = nullptr;
    def.eliminated = broken_eliminated;
    def.touched = broken_touched;
    def.left = broken_left;
    def.decide = broken_decide;
    def.hud = broken_hud;
    return def;
}

static void broken_begin(FakeTitle *title, const MoTechGameModeDef *def) {
    g_broken = (Broken){.phase = MOTECH_GAME_PHASE_PLAY, .result = {NONE, NONE, 0}};
    begin(title, def, (int32_t[]){30, 0}, 2, 0);
    fake_spawn_all(title);
}

static void broken_tick(FakeTitle *title, int want) {
    CHECK_EQ(motech_game_match_tick(fake_step(title)), want);
    CHECK_EQ(title->match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
}

static void test_broken_mode(void) {
    FakeTitle title;
    const MoTechGameModeDef def = broken_mode();
    broken_begin(&title, &def);
    g_broken.rc = MOTECH_ERR_IO;
    broken_tick(&title, MOTECH_ERR_IO);
    check_result(title.match.result, NONE, NONE, 0);
    broken_begin(&title, &def);
    g_broken.rc = 1; /* no status */
    broken_tick(&title, MOTECH_ERR_CONTRACT);
    broken_begin(&title, &def);
    g_broken.phase = MOTECH_GAME_PHASE_ROUND_OVER; /* it has no rounds */
    broken_tick(&title, MOTECH_ERR_CONTRACT);
    broken_begin(&title, &def);
    g_broken.phase = MOTECH_GAME_PHASE_IDLE;
    broken_tick(&title, MOTECH_ERR_CONTRACT);
    broken_begin(&title, &def);
    g_broken.phase = MOTECH_GAME_PHASE_MATCH_OVER;
    g_broken.result.seat = 2; /* past the last seat */
    broken_tick(&title, MOTECH_ERR_CONTRACT);
    check_result(title.match.result, NONE, NONE, 0);
    broken_begin(&title, &def);
    g_broken.phase = MOTECH_GAME_PHASE_MATCH_OVER;
    g_broken.result = (MoTechGameResult){.seat = 0, .team = 0}; /* two winners */
    broken_tick(&title, MOTECH_ERR_CONTRACT);
    broken_begin(&title, &def);
    g_broken.phase = MOTECH_GAME_PHASE_MATCH_OVER;
    g_broken.result.seat = 1;
    broken_tick(&title, MOTECH_OK);
    check_result(title.match.result, 1, NONE, 0);

    broken_begin(&title, &def);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 0, 0), MOTECH_OK);
    CHECK_EQ(motech_game_match_eliminated(fake_step(&title), 0, 1), MOTECH_ERR_CONTRACT);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    broken_begin(&title, &def);
    CHECK_EQ(motech_game_match_touched(fake_step(&title), 0, 0), MOTECH_OK);
    CHECK_EQ(motech_game_match_left(fake_step(&title), 0), MOTECH_ERR_CONTRACT);

    broken_begin(&title, &def);
    MoTechGameHudItem items[MOTECH_GAME_HUD_MAX];
    uint32_t count = 3;
    g_broken.hud_count = 5;
    CHECK_EQ(motech_game_match_hud(&title.match, 0, items, 4, &count), MOTECH_ERR_CONTRACT);
    g_broken.rc = 2;
    CHECK_EQ(motech_game_match_hud(&title.match, 0, items, 4, &count), MOTECH_ERR_CONTRACT);
    CHECK_EQ(count, 3u);
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY); /* the display never ends a match */
}

/* ---- the calls of the callbacks ---- */

static int ask(FakeTitle *title, uint32_t kind, uint32_t seat, uint32_t object) {
    return motech_game_effect(&title->step,
                              (MoTechGameEffect){.kind = kind, .seat = seat, .object = object});
}

static void test_effects(void) {
    FakeTitle title;
    begin(&title, &HOLD_MODE, (int32_t[]){30, 0}, 3, 0);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), 0), MOTECH_OK);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), 0), MOTECH_ERR_INVALID); /* twice */
    title.step.effect_count = 0;
    CHECK_EQ(ask(&title, 0, 0, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_CUE + 1, 0, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_RESPAWN, 3, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_FORM, NONE, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_HOME, 0, 8), MOTECH_ERR_INVALID);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_GIVE, 1, 0), MOTECH_ERR_INVALID); /* not alive */
    CHECK_EQ(title.step.effect_count, 0u);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_CUE, NONE, 99), MOTECH_OK);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_FORM, 1, 0), MOTECH_OK);
    /* two objects of one seat, then it hands one to another */
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_GIVE, 0, 0), MOTECH_OK);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_GIVE, 0, 7), MOTECH_OK);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_REMOVE, NONE, 0), MOTECH_OK);
    CHECK_EQ(title.match.objects[0].state, MOTECH_GAME_OBJECT_ABSENT);
    CHECK((title.seats[0].flags & MOTECH_GAME_SEAT_CARRIES) != 0);
    CHECK_EQ(motech_game_match_spawned(&title.step, 2), MOTECH_OK);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_GIVE, 2, 7), MOTECH_OK);
    CHECK((title.seats[0].flags & MOTECH_GAME_SEAT_CARRIES) == 0);
    CHECK((title.seats[2].flags & MOTECH_GAME_SEAT_CARRIES) != 0);
    CHECK_EQ(title.step.effect_count, 6u);
    title.step.effect_capacity = 6;
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_DROP, 2, 7), MOTECH_ERR_FULL);
    CHECK_EQ(title.match.objects[7].carrier, 2u); /* nothing moved */
    title.step.effect_count = 7;
    CHECK_EQ(motech_game_match_tick(&title.step), MOTECH_ERR_INVALID);

    begin(&title, &POINTS_MODE, (int32_t[]){0, 0}, 2, 0);
    fake_spawn_all(&title);
    CHECK_EQ(ask(&title, MOTECH_GAME_EFFECT_OBJECT_GIVE, 0, 0), MOTECH_ERR_INVALID); /* no CARRY */
}

static void test_score(void) {
    FakeTitle title;
    begin(&title, &HOLD_MODE, (int32_t[]){30, 0}, 4, 2);
    CHECK_EQ(motech_game_score(&title.step, 0, INT32_MAX, -5), MOTECH_OK);
    CHECK_EQ(title.match.teams[0].objective, -5);
    CHECK_EQ(motech_game_score(&title.step, 0, 1, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_score(&title.step, 2, 1, 4), MOTECH_ERR_INVALID); /* its team is full */
    CHECK_EQ(title.seats[2].score, 0);
    CHECK_EQ(title.seats[2].objective, 0);
    CHECK_EQ(title.match.teams[0].score, INT32_MAX);
    CHECK_EQ(motech_game_score(&title.step, 0, -1, INT32_MIN), MOTECH_ERR_INVALID);
    CHECK_EQ(title.seats[0].score, INT32_MAX);
    CHECK_EQ(motech_game_score(&title.step, 4, 1, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_score(nullptr, 0, 1, 0), MOTECH_ERR_INVALID);
}

static void test_callback_refusals(void) {
    FakeTitle title;
    begin(&title, &HOLD_MODE, (int32_t[]){30, 5}, 4, 2);
    CHECK_EQ(motech_game_team_set(&title.step, 0, 1), MOTECH_ERR_INVALID); /* no TEAM_CHANGE */
    CHECK_EQ(motech_game_rule(&title.match, MOTECH_GAME_RULE_HOLD_SECONDS), 300);
    CHECK_EQ(motech_game_rule(&title.match, MOTECH_GAME_RULE_LIVES), 0);
    const MoTechGameMatch idle = {0};
    CHECK_EQ(motech_game_rule(&idle, MOTECH_GAME_RULE_SCORE), 0);
    CHECK_EQ(motech_game_decide_limit(&title.step, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_decide_limit(&title.step, MOTECH_GAME_RULE_LIVES), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_decide_limit(nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_decide_last(nullptr), MOTECH_ERR_INVALID);
    begin(&title, &RECRUIT_MODE, (int32_t[]){1, 0}, 4, 2);
    CHECK_EQ(motech_game_team_set(&title.step, 0, 2), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_team_set(&title.step, 0, NONE), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_team_set(&title.step, 4, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_team_set(&title.step, 0, 1), MOTECH_OK);
    CHECK_EQ(title.seats[0].team, 1u);
    CHECK_EQ(title.seats[0].home_team, 0u);
    /* a zeroed match runs nothing */
    FakeTitle empty;
    fake_seat(&empty, 2, 0);
    CHECK_EQ(motech_game_match_tick(&empty.step), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_spawned(&empty.step, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_eliminated(&empty.step, 0, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_touched(&empty.step, 0, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_left(&empty.step, 0), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_next_round(&empty.step), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_game_match_tick(nullptr), MOTECH_ERR_INVALID);
}

/* ---- more seats than any index of 8 bits ---- */

constexpr uint32_t CROWD = 600;
static MoTechGameSeat g_crowd[CROWD];
static MoTechGameTeam g_crowd_teams[CROWD];

static void test_no_player_cap(void) {
    FakeTitle title;
    fake_seat(&title, 0, 0);
    for (uint32_t i = 0; i < CROWD; i++) {
        g_crowd[i] = (MoTechGameSeat){.flags = MOTECH_GAME_SEAT_PRESENT, .team = NONE};
    }
    int32_t values[] = {1, 0};
    MoTechGameSetup setup = fake_setup(&title, &RECRUIT_MODE, values, 0, 0);
    setup.seats = g_crowd;
    setup.seat_count = CROWD;
    setup.teams = g_crowd_teams;
    setup.team_count = CROWD;
    CHECK_EQ(motech_game_match_start(&title.step, &setup), MOTECH_OK);
    constexpr uint32_t winner = CROWD - 1;
    CHECK_EQ(g_crowd[winner].team, winner);
    CHECK_EQ(motech_game_match_spawned(fake_step(&title), winner), MOTECH_OK);
    for (uint32_t i = 0; i < winner; i++) {
        CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_PLAY);
        CHECK_EQ(motech_game_match_spawned(fake_step(&title), i), MOTECH_OK);
        fell(&title, i, winner);
    }
    CHECK_EQ(title.match.phase, MOTECH_GAME_PHASE_MATCH_OVER);
    CHECK_EQ(g_crowd[winner].score, (int32_t)winner);
    check_result(title.match.result, NONE, winner, MOTECH_GAME_RULE_ROUNDS);
}

int main(void) {
    test_begin();
    test_points_solo();
    test_points_teams_and_time();
    test_leader_left();
    test_hold();
    test_carrier_left();
    test_last_solo_rounds();
    test_last_teams();
    test_recruit();
    test_recruit_needs_teams();
    test_steps();
    test_hud();
    test_start_refusals();
    test_mixed_teams();
    test_broken_mode();
    test_effects();
    test_score();
    test_callback_refusals();
    test_no_player_cap();
    return test_finish();
}
