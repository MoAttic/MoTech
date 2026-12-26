#ifndef MOTECH_TEST_FAKE_MODES_H
#define MOTECH_TEST_FAKE_MODES_H

#include "check.h"
#include "motech/gamemode.h"

/*
 * Five small modes that use every callback and trait of the contract, and a title that plays them.
 * points: a score limit. hold: one object to carry. last: no respawn, in rounds. recruit: the
 * fallen change teams, in rounds. steps: lives and a loadout that changes with each fall.
 */

constexpr uint32_t FAKE_TICKS_PER_SECOND = 10;
constexpr size_t FAKE_EFFECTS = 32;

/* Sets or clears flags of a seat. */
static inline void fake_flag(MoTechGameStep *step, uint32_t seat, uint32_t flags, bool on) {
    uint32_t others = step->match->seats[seat].flags & ~flags;
    step->match->seats[seat].flags = others | (on ? flags : 0u);
}

static inline int fake_respawn(MoTechGameStep *step, uint32_t seat) {
    return motech_game_effect(step,
                              (MoTechGameEffect){.kind = MOTECH_GAME_EFFECT_RESPAWN, .seat = seat});
}

static inline int fake_respawn_all(MoTechGameStep *step) {
    int rc = MOTECH_OK;
    for (uint32_t i = 0; i < step->match->seat_count && rc == MOTECH_OK; i++) {
        if ((step->match->seats[i].flags & MOTECH_GAME_SEAT_PRESENT) != 0) {
            rc = fake_respawn(step, i);
        }
    }
    return rc;
}

/* True when a seat was felled by one of another side. */
static inline bool fake_enemy(const MoTechGameStep *step, uint32_t victim, uint32_t credited) {
    if (credited == MOTECH_GAME_SEAT_NONE || credited == victim) {
        return false;
    }
    uint32_t team = step->match->seats[victim].team;
    return team == MOTECH_GAME_TEAM_NONE || team != step->match->seats[credited].team;
}

static inline int fake_ready(MoTechGameStep *step) {
    return step->match->phase == MOTECH_GAME_PHASE_IDLE ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/* ---- points ---- */

static inline int points_eliminated(MoTechGameStep *step, uint32_t victim, uint32_t credited) {
    bool enemy = fake_enemy(step, victim, credited);
    uint32_t who = credited == MOTECH_GAME_SEAT_NONE ? victim : credited;
    int rc = motech_game_score(step, who, enemy ? 1 : -1, 0);
    return rc == MOTECH_OK ? fake_respawn(step, victim) : rc;
}

static inline int points_decide(MoTechGameStep *step) {
    return motech_game_decide_limit(step, MOTECH_GAME_RULE_SCORE);
}

static inline int points_hud(const MoTechGameMatch *match, uint32_t viewer, MoTechGameHudItem *out,
                             uint32_t capacity, uint32_t *count) {
    if (capacity < 2) {
        return MOTECH_ERR_FULL;
    }
    int32_t time = motech_game_rule(match, MOTECH_GAME_RULE_SECONDS);
    out[0] = (MoTechGameHudItem){.kind = MOTECH_GAME_HUD_SCORE,
                                 .value = match->seats[viewer].score,
                                 .limit = motech_game_rule(match, MOTECH_GAME_RULE_SCORE)};
    out[1] = (MoTechGameHudItem){
        .kind = MOTECH_GAME_HUD_CLOCK, .value = (int32_t)match->round_ticks, .limit = time};
    *count = 2;
    return MOTECH_OK;
}

static const MoTechGameRule POINTS_RULES[] = {
    {.kind = MOTECH_GAME_RULE_SCORE, .max = 50, .initial = 10, .step = 5, .label = "rule.score"},
    {.kind = MOTECH_GAME_RULE_SECONDS, .max = 600, .initial = 60, .step = 60, .label = "rule.time"},
};

static const MoTechGameModeDef POINTS_MODE = {
    .table = MOTECH_TABLE_HEADER(MoTechGameModeDef),
    .id = "points",
    .title = "mode.points",
    .summary = "mode.points.summary",
    .traits = MOTECH_GAME_TRAIT_TEAMS,
    .markers = MOTECH_GAME_MARKER_SPAWN_FFA,
    .participants_min = 1,
    .participants_max = MOTECH_GAME_UNCAPPED,
    .teams_max = 4,
    .rules = POINTS_RULES,
    .rule_count = 2,
    .match_start = fake_ready,
    .eliminated = points_eliminated,
    .decide = points_decide,
    .hud = points_hud,
};

/* ---- hold ---- */

static inline int hold_object(MoTechGameStep *step, uint32_t kind, uint32_t seat) {
    return motech_game_effect(step, (MoTechGameEffect){.kind = kind, .seat = seat, .object = 0});
}

static inline int hold_round_start(MoTechGameStep *step) {
    return hold_object(step, MOTECH_GAME_EFFECT_OBJECT_HOME, MOTECH_GAME_SEAT_NONE);
}

static inline int hold_touched(MoTechGameStep *step, uint32_t seat, uint32_t object) {
    if (step->match->objects[object].state == MOTECH_GAME_OBJECT_CARRIED) {
        return MOTECH_OK;
    }
    fake_flag(step, seat, MOTECH_GAME_SEAT_RESTRICT_ATTACK, true);
    return hold_object(step, MOTECH_GAME_EFFECT_OBJECT_GIVE, seat);
}

static inline int hold_left(MoTechGameStep *step, uint32_t seat) {
    if (step->match->objects[0].carrier != seat) {
        return MOTECH_OK;
    }
    fake_flag(step, seat, MOTECH_GAME_SEAT_RESTRICT_ATTACK, false);
    return hold_object(step, MOTECH_GAME_EFFECT_OBJECT_DROP, seat);
}

static inline int hold_eliminated(MoTechGameStep *step, uint32_t victim,
                                  [[maybe_unused]] uint32_t credited) {
    int rc = hold_left(step, victim);
    return rc == MOTECH_OK ? fake_respawn(step, victim) : rc;
}

static inline int hold_tick(MoTechGameStep *step) {
    const MoTechGameObject *object = &step->match->objects[0];
    bool late = object->state == MOTECH_GAME_OBJECT_DROPPED &&
                object->since >= step->match->ticks_per_second;
    return late ? hold_round_start(step) : MOTECH_OK;
}

static inline int hold_decide(MoTechGameStep *step) {
    return motech_game_decide_limit(step, MOTECH_GAME_RULE_HOLD_SECONDS);
}

static const MoTechGameRule HOLD_RULES[] = {
    {.kind = MOTECH_GAME_RULE_HOLD_SECONDS, .max = 90, .initial = 30, .step = 5, .label = "hold"},
    {.kind = MOTECH_GAME_RULE_SECONDS, .max = 600, .initial = 60, .step = 60, .label = "time"},
};

static const MoTechGameModeDef HOLD_MODE = {
    .table = MOTECH_TABLE_HEADER(MoTechGameModeDef),
    .id = "hold-1",
    .title = "mode.hold",
    .summary = "mode.hold.summary",
    .icon = "icon.hold",
    .traits = MOTECH_GAME_TRAIT_TEAMS | MOTECH_GAME_TRAIT_CARRY,
    .markers = MOTECH_GAME_MARKER_SPAWN_FFA | MOTECH_GAME_MARKER_CENTER,
    .participants_min = 2,
    .participants_max = MOTECH_GAME_UNCAPPED,
    .teams_max = MOTECH_GAME_UNCAPPED,
    .rules = HOLD_RULES,
    .rule_count = 2,
    .match_start = fake_ready,
    .round_start = hold_round_start,
    .tick = hold_tick,
    .eliminated = hold_eliminated,
    .touched = hold_touched,
    .left = hold_left,
    .decide = hold_decide,
};

/* ---- last ---- */

static inline int last_eliminated(MoTechGameStep *step, uint32_t victim,
                                  [[maybe_unused]] uint32_t credited) {
    fake_flag(step, victim, MOTECH_GAME_SEAT_OUT, true);
    return MOTECH_OK;
}

static inline int last_decide(MoTechGameStep *step) {
    int rc = motech_game_decide_last(step);
    return rc == MOTECH_OK ? motech_game_decide_limit(step, MOTECH_GAME_RULE_ROUNDS) : rc;
}

static const MoTechGameRule LAST_RULES[] = {
    {.kind = MOTECH_GAME_RULE_ROUNDS, .max = 9, .initial = 2, .step = 1, .label = "rounds"},
    {.kind = MOTECH_GAME_RULE_SECONDS, .max = 600, .initial = 60, .step = 60, .label = "time"},
};

static const MoTechGameModeDef LAST_MODE = {
    .table = MOTECH_TABLE_HEADER(MoTechGameModeDef),
    .id = "last",
    .title = "mode.last",
    .summary = "mode.last.summary",
    .traits = MOTECH_GAME_TRAIT_TEAMS | MOTECH_GAME_TRAIT_ROUNDS | MOTECH_GAME_TRAIT_NO_RESPAWN,
    .markers = MOTECH_GAME_MARKER_SPAWN_FFA,
    .participants_min = 2,
    .participants_max = MOTECH_GAME_UNCAPPED,
    .teams_max = MOTECH_GAME_UNCAPPED,
    .rules = LAST_RULES,
    .rule_count = 2,
    .match_start = fake_ready,
    .round_start = fake_respawn_all,
    .eliminated = last_eliminated,
    .decide = last_decide,
};

/* ---- recruit ---- */

/* Gives each seat a team of its own when the title chose no teams. */
static inline int recruit_match_start(MoTechGameStep *step) {
    int rc = MOTECH_OK;
    for (uint32_t i = 0; i < step->match->seat_count && rc == MOTECH_OK; i++) {
        const MoTechGameSeat *seat = &step->match->seats[i];
        if ((seat->flags & MOTECH_GAME_SEAT_PRESENT) != 0 && seat->team == MOTECH_GAME_TEAM_NONE) {
            rc = motech_game_team_set(step, i, i);
        }
    }
    return rc;
}

static inline int recruit_eliminated(MoTechGameStep *step, uint32_t victim, uint32_t credited) {
    if (fake_enemy(step, victim, credited)) {
        int rc = motech_game_team_set(step, victim, step->match->seats[credited].team);
        if (rc != MOTECH_OK) {
            return rc;
        }
        step->match->seats[credited].round_score++;
    }
    return fake_respawn(step, victim);
}

/* The seat with the most recruits wins a round that ends on time. The first of equal ones wins. */
static inline void recruit_time(MoTechGameMatch *match) {
    uint32_t best = 0;
    for (uint32_t i = 1; i < match->seat_count; i++) {
        best = match->seats[i].round_score > match->seats[best].round_score ? i : best;
    }
    match->phase = MOTECH_GAME_PHASE_ROUND_OVER;
    match->round_result = (MoTechGameResult){.seat = MOTECH_GAME_SEAT_NONE,
                                             .team = match->seats[best].home_team,
                                             .rule = MOTECH_GAME_RULE_SECONDS};
}

static inline int recruit_decide(MoTechGameStep *step) {
    MoTechGameMatch *match = step->match;
    int rc = motech_game_decide_last(step);
    int32_t time = motech_game_rule(match, MOTECH_GAME_RULE_SECONDS);
    if (rc == MOTECH_OK && match->phase == MOTECH_GAME_PHASE_PLAY && time > 0 &&
        match->round_ticks >= (uint32_t)time) {
        recruit_time(match);
    }
    for (uint32_t i = 0; i < match->seat_count && rc == MOTECH_OK; i++) {
        if (match->phase == MOTECH_GAME_PHASE_ROUND_OVER &&
            (match->seats[i].flags & MOTECH_GAME_SEAT_PRESENT) != 0) {
            rc = motech_game_score(step, i, match->seats[i].round_score, 0);
        }
    }
    return rc;
}

static const MoTechGameModeDef RECRUIT_MODE = {
    .table = MOTECH_TABLE_HEADER(MoTechGameModeDef),
    .id = "recruit",
    .title = "mode.recruit",
    .summary = "mode.recruit.summary",
    .traits = MOTECH_GAME_TRAIT_TEAMS | MOTECH_GAME_TRAIT_ROUNDS | MOTECH_GAME_TRAIT_TEAM_CHANGE,
    .markers = MOTECH_GAME_MARKER_SPAWN_FFA,
    .participants_min = 2,
    .participants_max = MOTECH_GAME_UNCAPPED,
    .teams_max = MOTECH_GAME_UNCAPPED,
    .rules = LAST_RULES,
    .rule_count = 2,
    .match_start = recruit_match_start,
    .eliminated = recruit_eliminated,
    .decide = recruit_decide,
};

/* ---- steps ---- */

static inline int steps_spawned(MoTechGameStep *step, uint32_t seat) {
    int32_t tier = (int32_t)step->match->seats[seat].tier;
    fake_flag(step, seat, MOTECH_GAME_SEAT_RESTRICT_PICKUP, true);
    return motech_game_effect(
        step, (MoTechGameEffect){.kind = MOTECH_GAME_EFFECT_LOADOUT, .value = tier, .seat = seat});
}

static inline int steps_eliminated(MoTechGameStep *step, uint32_t victim, uint32_t credited) {
    MoTechGameSeat *seat = &step->match->seats[victim];
    bool again = seat->lives > 1;
    seat->lives--;
    seat->tier += fake_enemy(step, victim, credited) ? 1u : 0u;
    if (again) {
        return fake_respawn(step, victim);
    }
    seat->flags |= MOTECH_GAME_SEAT_OUT;
    return MOTECH_OK;
}

static inline int steps_decide(MoTechGameStep *step) {
    int rc = motech_game_decide_last(step);
    return rc == MOTECH_OK ? motech_game_decide_limit(step, MOTECH_GAME_RULE_SCORE) : rc;
}

static const MoTechGameRule STEPS_RULES[] = {
    {.kind = MOTECH_GAME_RULE_LIVES,
     .min = 1,
     .max = 20,
     .initial = 5,
     .step = 1,
     .label = "lives"},
};

static const MoTechGameModeDef STEPS_MODE = {
    .table = MOTECH_TABLE_HEADER(MoTechGameModeDef),
    .id = "steps",
    .title = "mode.steps",
    .summary = "mode.steps.summary",
    .traits = MOTECH_GAME_TRAIT_LOADOUT_TIERS,
    .markers = MOTECH_GAME_MARKER_SPAWN_FFA | MOTECH_GAME_MARKER_ITEMS,
    .participants_min = 2,
    .participants_max = 8,
    .rules = STEPS_RULES,
    .rule_count = 1,
    .match_start = fake_ready,
    .spawned = steps_spawned,
    .eliminated = steps_eliminated,
    .decide = steps_decide,
};

static const MoTechGameModeDef *const FAKE_MODES[] = {&POINTS_MODE, &HOLD_MODE, &LAST_MODE,
                                                      &RECRUIT_MODE, &STEPS_MODE};
constexpr uint32_t FAKE_MODE_COUNT = sizeof(FAKE_MODES) / sizeof(FAKE_MODES[0]);

/* ---- the title ---- */

constexpr uint32_t FAKE_SEATS = 8;

/* A title with its match, its arrays and the effects of the last call. */
typedef struct FakeTitle {
    MoTechGameSeat seats[FAKE_SEATS];
    MoTechGameTeam teams[FAKE_SEATS];
    MoTechGameMatch match;
    MoTechSharedRandom random;
    MoTechGameEffect effects[FAKE_EFFECTS];
    MoTechGameStep step;
} FakeTitle;

/* Ties the records of a title together. `team_total` 0 gives no seat a team. */
static inline void fake_seat(FakeTitle *title, uint32_t seat_total, uint32_t team_total) {
    *title = (FakeTitle){0};
    motech_shared_random_start(&title->random, 1);
    for (uint32_t i = 0; i < seat_total; i++) {
        uint32_t team = team_total > 0 ? i % team_total : MOTECH_GAME_TEAM_NONE;
        title->seats[i] = (MoTechGameSeat){.flags = MOTECH_GAME_SEAT_PRESENT, .team = team};
    }
    title->step.match = &title->match;
    title->step.random = &title->random;
    title->step.effects = title->effects;
    title->step.effect_capacity = FAKE_EFFECTS;
}

/* A setup over the arrays of a title that lets every mode fit. */
static inline MoTechGameSetup fake_setup(FakeTitle *title, const MoTechGameModeDef *mode,
                                         const int32_t *values, uint32_t seat_total,
                                         uint32_t team_total) {
    return (MoTechGameSetup){.mode = mode,
                             .seats = title->seats,
                             .teams = team_total > 0 ? title->teams : nullptr,
                             .values = values,
                             .seat_count = seat_total,
                             .team_count = team_total,
                             .value_count = mode->rule_count,
                             .ticks_per_second = FAKE_TICKS_PER_SECOND,
                             .markers = UINT32_MAX};
}

/* The step of a title with no effect left from the call before. */
static inline MoTechGameStep *fake_step(FakeTitle *title) {
    title->step.effect_count = 0;
    return &title->step;
}

/* States that every present seat which is not in the world entered it. */
static inline void fake_spawn_all(FakeTitle *title) {
    for (uint32_t i = 0; i < title->match.seat_count; i++) {
        uint32_t flags = title->seats[i].flags;
        if ((flags & MOTECH_GAME_SEAT_PRESENT) != 0 && (flags & MOTECH_GAME_SEAT_ALIVE) == 0 &&
            (flags & MOTECH_GAME_SEAT_OUT) == 0) {
            CHECK_EQ(motech_game_match_spawned(fake_step(title), i), MOTECH_OK);
        }
    }
}

#endif
