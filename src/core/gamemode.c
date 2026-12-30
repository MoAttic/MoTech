#include "motech/gamemode.h"

#include <stddef.h>
#include <string.h>

constexpr uint32_t NAMED_TRAITS = MOTECH_GAME_TRAIT_TEAMS | MOTECH_GAME_TRAIT_ROUNDS |
                                  MOTECH_GAME_TRAIT_NO_RESPAWN | MOTECH_GAME_TRAIT_CARRY |
                                  MOTECH_GAME_TRAIT_TEAM_CHANGE | MOTECH_GAME_TRAIT_LOADOUT_TIERS;
constexpr uint32_t NAMED_MARKERS = MOTECH_GAME_MARKER_SPAWN_FFA | MOTECH_GAME_MARKER_SPAWN_TEAMS |
                                   MOTECH_GAME_MARKER_BASES | MOTECH_GAME_MARKER_CENTER |
                                   MOTECH_GAME_MARKER_ITEMS;
static_assert(((NAMED_TRAITS | NAMED_MARKERS) & MOTECH_GAME_TITLE_BITS) == 0,
              "the upper 16 bits belong to the title");
constexpr MoTechGameResult NOBODY = {.seat = MOTECH_GAME_SEAT_NONE, .team = MOTECH_GAME_TEAM_NONE};
constexpr MoTechGameObject NOWHERE = {.carrier = MOTECH_GAME_SEAT_NONE};

/* ---- the registry ---- */

/** True for a text that is there and not empty. */
static bool text_ok(const char *text) {
    return text != nullptr && text[0] != 0;
}

/** True for lower case letters, digits and hyphens with room for the end. */
static bool id_ok(const char *id) {
    if (!text_ok(id)) {
        return false;
    }
    for (size_t i = 0; i < MOTECH_GAME_MODE_ID_BYTES; i++) {
        char c = id[i];
        if (c == 0) {
            return true;
        }
        bool lower = c >= 'a' && c <= 'z';
        bool digit = c >= '0' && c <= '9';
        if (!lower && !digit && c != '-') {
            return false;
        }
    }
    return false;
}

/** True when the ranges of seats and teams agree with each other and with the traits. */
static bool counts_ok(const MoTechGameModeDef *def) {
    bool participants_bad =
        def->participants_min < 1 || def->participants_min > def->participants_max;
    bool one_team = def->teams_min == 1 || def->teams_max == 1;
    if (participants_bad || one_team || def->teams_min > def->teams_max) {
        return false;
    }
    constexpr uint32_t needs_teams = MOTECH_GAME_TRAIT_TEAMS | MOTECH_GAME_TRAIT_TEAM_CHANGE;
    return def->teams_max > 0 || (def->traits & needs_teams) == 0;
}

/** True when one rule is in order and no earlier rule has its kind. */
static bool rule_ok(const MoTechGameModeDef *def, uint32_t index) {
    const MoTechGameRule *rule = &def->rules[index];
    for (uint32_t i = 0; i < index; i++) {
        if (def->rules[i].kind == rule->kind) {
            return false;
        }
    }
    if (rule->kind == MOTECH_GAME_RULE_ROUNDS && (def->traits & MOTECH_GAME_TRAIT_ROUNDS) == 0) {
        return false;
    }
    bool known = rule->kind >= MOTECH_GAME_RULE_SCORE && rule->kind <= MOTECH_GAME_RULE_LIVES;
    bool ranged = rule->min >= 0 && rule->min <= rule->initial && rule->initial <= rule->max;
    bool bounded = known && ranged && rule->step > 0;
    return bounded && text_ok(rule->label);
}

/** True when every rule is in order. */
static bool rules_ok(const MoTechGameModeDef *def) {
    bool rules_missing = def->rule_count > 0 && def->rules == nullptr;
    if (def->rule_count > MOTECH_GAME_RULES_MAX || rules_missing) {
        return false;
    }
    for (uint32_t i = 0; i < def->rule_count; i++) {
        if (!rule_ok(def, i)) {
            return false;
        }
    }
    return true;
}

/** True when the callbacks that the mode needs are there. */
static bool callbacks_ok(const MoTechGameModeDef *def) {
    bool carries = (def->traits & MOTECH_GAME_TRAIT_CARRY) != 0;
    if (!def->match_start || !def->decide) {
        return false;
    }
    if (!carries) {
        return true;
    }
    return def->eliminated && def->left;
}

int motech_game_mode_check(const MoTechGameModeDef *def) {
    if (def == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&def->table, MOTECH_TABLE_BYTES_THROUGH(MoTechGameModeDef, hud));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool ok = id_ok(def->id) && text_ok(def->title) && text_ok(def->summary);
    ok = ok && (def->traits & ~(NAMED_TRAITS | MOTECH_GAME_TITLE_BITS)) == 0;
    ok = ok && (def->markers & ~(NAMED_MARKERS | MOTECH_GAME_TITLE_BITS)) == 0;
    ok = ok && counts_ok(def) && rules_ok(def);
    ok = ok && callbacks_ok(def);
    return ok ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}

int motech_game_modes_register(MoTechGameModes *modes, const MoTechGameModeDef *def) {
    if (modes == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_game_mode_check(def);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (motech_game_modes_find(modes, def->id) != nullptr) {
        return MOTECH_ERR_EXISTS;
    }
    if (modes->count >= MOTECH_GAME_MODES_MAX) {
        return MOTECH_ERR_FULL;
    }
    modes->defs[modes->count] = def;
    modes->count++;
    return MOTECH_OK;
}

const MoTechGameModeDef *motech_game_modes_find(const MoTechGameModes *modes, const char *id) {
    if (modes == nullptr || id == nullptr) {
        return nullptr;
    }
    for (uint32_t i = 0; i < modes->count && i < MOTECH_GAME_MODES_MAX; i++) {
        if (strcmp(modes->defs[i]->id, id) == 0) {
            return modes->defs[i];
        }
    }
    return nullptr;
}

bool motech_game_mode_fits(const MoTechGameModeDef *def, uint32_t markers, uint32_t participants,
                           uint32_t teams) {
    bool teams_fit = teams == 0 ? def->teams_min == 0
                                : teams > 1 && teams >= def->teams_min && teams <= def->teams_max;
    bool fits = (def->markers & ~markers) == 0 && participants >= def->participants_min;
    return fits && participants <= def->participants_max && teams_fit;
}

/* ---- reading the record ---- */

/** True when a seat exists and holds every one of these flags. */
static bool seat_has(const MoTechGameMatch *match, uint32_t seat, uint32_t flags) {
    return seat < match->seat_count && (match->seats[seat].flags & flags) == flags;
}

/** True when a seat takes part in this round. */
static bool seat_in(const MoTechGameMatch *match, uint32_t seat) {
    return seat_has(match, seat, MOTECH_GAME_SEAT_PRESENT) &&
           !seat_has(match, seat, MOTECH_GAME_SEAT_OUT);
}

/** True when the teams decide, which is when any present seat has one. */
static bool by_teams(const MoTechGameMatch *match) {
    for (uint32_t i = 0; i < match->seat_count; i++) {
        if (seat_has(match, i, MOTECH_GAME_SEAT_PRESENT) &&
            match->seats[i].team != MOTECH_GAME_TEAM_NONE) {
            return true;
        }
    }
    return false;
}

/** Names one side, a team or a seat, as the winner by a rule. */
static MoTechGameResult won_by(bool teams, uint32_t side, uint32_t rule) {
    MoTechGameResult result = {.seat = MOTECH_GAME_SEAT_NONE, .team = side, .rule = rule};
    if (!teams) {
        result.seat = side;
        result.team = MOTECH_GAME_TEAM_NONE;
    }
    return result;
}

/** True when an index names an entry, or nothing. */
static bool index_ok(uint32_t index, uint32_t count) {
    static_assert(MOTECH_GAME_SEAT_NONE == MOTECH_GAME_TEAM_NONE, "one value names no entry");
    return index < count || index == MOTECH_GAME_SEAT_NONE;
}

/** True when a result names at most one side, and one that exists. */
static bool result_ok(MoTechGameResult result, uint32_t seats, uint32_t teams) {
    if (!index_ok(result.seat, seats) || !index_ok(result.team, teams)) {
        return false;
    }
    return result.seat == MOTECH_GAME_SEAT_NONE || result.team == MOTECH_GAME_TEAM_NONE;
}

int32_t motech_game_rule(const MoTechGameMatch *match, uint32_t kind) {
    if (match->mode == nullptr) {
        return 0;
    }
    for (uint32_t i = 0; i < match->mode->rule_count && i < MOTECH_GAME_RULES_MAX; i++) {
        if (match->mode->rules[i].kind == kind) {
            return match->rules[i];
        }
    }
    return 0;
}

/* ---- running a mode ---- */

/** True when a step has a match, random numbers and sound room for effects. */
static bool step_ok(const MoTechGameStep *step) {
    if (!step || !step->match || !step->random) {
        return false;
    }
    bool room = step->effects || step->effect_capacity == 0;
    return room && step->effect_count <= step->effect_capacity;
}

/** True when the match of a step runs in this phase. */
static bool in_phase(const MoTechGameStep *step, uint32_t phase) {
    return step_ok(step) && step->match->mode && step->match->phase == phase;
}

/** Passes a good status on. A bad one ends the match without a winner. */
static int checked(MoTechGameMatch *match, int rc) {
    if (rc == MOTECH_OK) {
        return MOTECH_OK;
    }
    match->phase = MOTECH_GAME_PHASE_MATCH_OVER;
    match->result = NOBODY;
    return rc < 0 ? rc : MOTECH_ERR_CONTRACT;
}

/** Gives the round to its winner, and the match when that was the last round it needed. */
static void credit_round(MoTechGameMatch *match) {
    MoTechGameResult won = match->round_result;
    uint32_t rounds = 0;
    if (won.team != MOTECH_GAME_TEAM_NONE) {
        rounds = ++match->teams[won.team].rounds;
    } else if (won.seat != MOTECH_GAME_SEAT_NONE) {
        rounds = ++match->seats[won.seat].rounds;
    }
    int32_t limit = motech_game_rule(match, MOTECH_GAME_RULE_ROUNDS);
    if (limit > 0 && rounds >= (uint32_t)limit) {
        match->phase = MOTECH_GAME_PHASE_MATCH_OVER;
        match->result = won;
        match->result.rule = MOTECH_GAME_RULE_ROUNDS;
    }
}

/** Runs decide after a callback that returned `rc`, and checks what it decided. */
static int settle(MoTechGameStep *step, int rc) {
    MoTechGameMatch *match = step->match;
    if (rc == MOTECH_OK) {
        rc = match->mode->decide(step);
    }
    if (rc != MOTECH_OK) {
        return checked(match, rc);
    }
    switch (match->phase) {
    case MOTECH_GAME_PHASE_PLAY:
        return MOTECH_OK;
    case MOTECH_GAME_PHASE_ROUND_OVER:
        if ((match->mode->traits & MOTECH_GAME_TRAIT_ROUNDS) == 0 ||
            !result_ok(match->round_result, match->seat_count, match->team_count)) {
            return checked(match, MOTECH_ERR_CONTRACT);
        }
        credit_round(match);
        return MOTECH_OK;
    case MOTECH_GAME_PHASE_MATCH_OVER:
        return result_ok(match->result, match->seat_count, match->team_count)
                   ? MOTECH_OK
                   : checked(match, MOTECH_ERR_CONTRACT);
    default:
        return checked(match, MOTECH_ERR_CONTRACT);
    }
}

/** Refuses a callback that left an object with a seat which can no longer carry it. */
static int hands_empty(const MoTechGameMatch *match, uint32_t seat, int rc) {
    bool carries = seat_has(match, seat, MOTECH_GAME_SEAT_CARRIES);
    return rc == MOTECH_OK && carries ? MOTECH_ERR_CONTRACT : rc;
}

/* ---- the start of a match and of a round ---- */

/** The value of a rule in the match, with seconds as ticks. It may not fit in 32 bits. */
static int64_t rule_value(const MoTechGameSetup *setup, uint32_t index) {
    uint32_t kind = setup->mode->rules[index].kind;
    bool time = kind == MOTECH_GAME_RULE_SECONDS || kind == MOTECH_GAME_RULE_HOLD_SECONDS;
    return (int64_t)setup->values[index] * (time ? (int64_t)setup->ticks_per_second : 1);
}

/** True when the setup has one value in range for each rule. */
static bool values_ok(const MoTechGameSetup *setup) {
    const MoTechGameModeDef *def = setup->mode;
    bool rate_bad = setup->ticks_per_second < 1 || setup->ticks_per_second > INT32_MAX;
    bool values_missing = setup->value_count > 0 && setup->values == nullptr;
    if (rate_bad || setup->value_count != def->rule_count || values_missing) {
        return false;
    }
    for (uint32_t i = 0; i < setup->value_count; i++) {
        if (setup->values[i] < def->rules[i].min || setup->values[i] > def->rules[i].max ||
            rule_value(setup, i) > INT32_MAX) {
            return false;
        }
    }
    return true;
}

/** Counts the present seats of a setup. Returns 0 when a seat or an array is wrong. */
static uint32_t seats_of(const MoTechGameSetup *setup) {
    bool teams_missing = setup->team_count > 0 && setup->teams == nullptr;
    bool refused = setup->seats == nullptr || setup->seat_count == MOTECH_GAME_SEAT_NONE ||
                   setup->team_count == MOTECH_GAME_TEAM_NONE;
    if (refused || teams_missing) {
        return 0;
    }
    uint32_t present = 0;
    for (uint32_t i = 0; i < setup->seat_count; i++) {
        const MoTechGameSeat *seat = &setup->seats[i];
        if ((seat->flags & ~(uint32_t)MOTECH_GAME_SEAT_PRESENT) != 0 ||
            !index_ok(seat->team, setup->team_count)) {
            return 0;
        }
        present += seat->flags;
    }
    return present;
}

/** Fills the record and both arrays for the first round. */
static void clear_match(MoTechGameMatch *match, const MoTechGameSetup *setup) {
    *match = (MoTechGameMatch){.mode = setup->mode,
                               .seats = setup->seats,
                               .teams = setup->teams,
                               .seat_count = setup->seat_count,
                               .team_count = setup->team_count,
                               .round = 1,
                               .ticks_per_second = setup->ticks_per_second,
                               .round_result = NOBODY,
                               .result = NOBODY};
    for (uint32_t i = 0; i < setup->value_count; i++) {
        match->rules[i] = (int32_t)rule_value(setup, i);
    }
    for (size_t i = 0; i < MOTECH_GAME_OBJECTS_MAX; i++) {
        match->objects[i] = NOWHERE;
    }
    for (uint32_t i = 0; i < match->team_count; i++) {
        match->teams[i] = (MoTechGameTeam){0};
    }
    int32_t lives = motech_game_rule(match, MOTECH_GAME_RULE_LIVES);
    for (uint32_t i = 0; i < match->seat_count; i++) {
        MoTechGameSeat *seat = &match->seats[i];
        *seat = (MoTechGameSeat){
            .flags = seat->flags, .lives = lives, .team = seat->team, .home_team = seat->team};
    }
}

/** Keeps the team that each seat starts with. Refuses a match where only some seats have one. */
static int settle_teams(MoTechGameMatch *match) {
    bool teams = by_teams(match);
    if (!teams && match->mode->teams_min > 0) {
        return MOTECH_ERR_CONTRACT;
    }
    for (uint32_t i = 0; i < match->seat_count; i++) {
        MoTechGameSeat *seat = &match->seats[i];
        bool lost = teams && seat->team == MOTECH_GAME_TEAM_NONE;
        if (lost && seat_has(match, i, MOTECH_GAME_SEAT_PRESENT)) {
            return MOTECH_ERR_CONTRACT;
        }
        seat->home_team = seat->team;
    }
    return MOTECH_OK;
}

/** Opens the round for facts and tells the mode. */
static int open_round(MoTechGameStep *step) {
    MoTechGameMatch *match = step->match;
    match->phase = MOTECH_GAME_PHASE_PLAY;
    return checked(match, match->mode->round_start ? match->mode->round_start(step) : MOTECH_OK);
}

int motech_game_match_start(MoTechGameStep *step, const MoTechGameSetup *setup) {
    if (!step_ok(step) || setup == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_game_mode_check(setup->mode);
    if (rc != MOTECH_OK) {
        return rc;
    }
    uint32_t present = seats_of(setup);
    if (present == 0 || !values_ok(setup)) {
        return MOTECH_ERR_INVALID;
    }
    if (!motech_game_mode_fits(setup->mode, setup->markers, present, setup->team_count)) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    MoTechGameMatch *match = step->match;
    clear_match(match, setup);
    rc = match->mode->match_start(step);
    if (rc == MOTECH_OK) {
        rc = settle_teams(match);
    }
    return rc == MOTECH_OK ? open_round(step) : checked(match, rc);
}

int motech_game_match_next_round(MoTechGameStep *step) {
    if (!in_phase(step, MOTECH_GAME_PHASE_ROUND_OVER)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    match->round++;
    match->round_ticks = 0;
    match->round_result = NOBODY;
    for (size_t i = 0; i < MOTECH_GAME_OBJECTS_MAX; i++) {
        match->objects[i] = NOWHERE;
    }
    for (uint32_t i = 0; i < match->seat_count; i++) {
        MoTechGameSeat *seat = &match->seats[i];
        seat->flags &= MOTECH_GAME_SEAT_PRESENT;
        seat->round_score = 0;
        seat->team = seat->home_team;
    }
    return open_round(step);
}

/* ---- the tick and the facts ---- */

int motech_game_match_tick(MoTechGameStep *step) {
    if (!in_phase(step, MOTECH_GAME_PHASE_PLAY)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    match->tick++;
    match->round_ticks++;
    for (size_t i = 0; i < MOTECH_GAME_OBJECTS_MAX; i++) {
        match->objects[i].since += match->objects[i].state != MOTECH_GAME_OBJECT_ABSENT ? 1u : 0u;
    }
    for (uint32_t i = 0; i < match->seat_count; i++) {
        MoTechGameSeat *seat = &match->seats[i];
        if ((seat->flags & MOTECH_GAME_SEAT_CARRIES) == 0) {
            continue;
        }
        seat->hold_ticks++;
        if (seat->team != MOTECH_GAME_TEAM_NONE) {
            match->teams[seat->team].hold_ticks++;
        }
    }
    return settle(step, match->mode->tick ? match->mode->tick(step) : MOTECH_OK);
}

int motech_game_match_spawned(MoTechGameStep *step, uint32_t seat) {
    if (!in_phase(step, MOTECH_GAME_PHASE_PLAY)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    if (!seat_in(match, seat) || seat_has(match, seat, MOTECH_GAME_SEAT_ALIVE)) {
        return MOTECH_ERR_INVALID;
    }
    match->seats[seat].flags |= MOTECH_GAME_SEAT_ALIVE;
    return checked(match, match->mode->spawned ? match->mode->spawned(step, seat) : MOTECH_OK);
}

int motech_game_match_eliminated(MoTechGameStep *step, uint32_t victim, uint32_t credited) {
    if (!in_phase(step, MOTECH_GAME_PHASE_PLAY)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    bool caused = credited != MOTECH_GAME_SEAT_NONE;
    bool refused = !seat_has(match, victim, MOTECH_GAME_SEAT_ALIVE);
    if (!refused) {
        refused = caused && !seat_has(match, credited, MOTECH_GAME_SEAT_PRESENT);
    }
    if (refused) {
        return MOTECH_ERR_INVALID;
    }
    match->seats[victim].flags &= ~(uint32_t)MOTECH_GAME_SEAT_ALIVE;
    match->seats[victim].falls++;
    if (caused && credited != victim) {
        match->seats[credited].eliminations++;
    }
    const MoTechGameModeDef *def = match->mode;
    int rc = def->eliminated ? def->eliminated(step, victim, credited) : MOTECH_OK;
    return settle(step, hands_empty(match, victim, rc));
}

int motech_game_match_touched(MoTechGameStep *step, uint32_t seat, uint32_t object) {
    if (!in_phase(step, MOTECH_GAME_PHASE_PLAY)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    if (!seat_has(match, seat, MOTECH_GAME_SEAT_ALIVE) || object >= MOTECH_GAME_OBJECTS_MAX ||
        match->objects[object].state == MOTECH_GAME_OBJECT_ABSENT) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechGameModeDef *def = match->mode;
    return settle(step, def->touched ? def->touched(step, seat, object) : MOTECH_OK);
}

int motech_game_match_left(MoTechGameStep *step, uint32_t seat) {
    if (!in_phase(step, MOTECH_GAME_PHASE_PLAY) ||
        !seat_has(step->match, seat, MOTECH_GAME_SEAT_PRESENT)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    int rc = match->mode->left ? match->mode->left(step, seat) : MOTECH_OK;
    rc = hands_empty(match, seat, rc);
    match->seats[seat].flags = 0;
    return settle(step, rc);
}

int motech_game_match_hud(const MoTechGameMatch *match, uint32_t viewer, MoTechGameHudItem *out,
                          uint32_t capacity, uint32_t *count) {
    bool viewless = !match || !match->mode || viewer >= match->seat_count;
    if (viewless || !out || !count) {
        return MOTECH_ERR_INVALID;
    }
    uint32_t used = 0;
    int rc = match->mode->hud ? match->mode->hud(match, viewer, out, capacity, &used) : MOTECH_OK;
    bool overrun = rc == MOTECH_OK && used > capacity;
    if (rc > 0 || overrun) {
        return MOTECH_ERR_CONTRACT;
    }
    if (rc == MOTECH_OK) {
        *count = used;
    }
    return rc;
}

/* ---- the calls of the callbacks ---- */

/** True when the mode lets seats carry objects and the seat lives. */
static bool can_carry(const MoTechGameMatch *match, uint32_t seat) {
    return (match->mode->traits & MOTECH_GAME_TRAIT_CARRY) != 0 &&
           seat_has(match, seat, MOTECH_GAME_SEAT_ALIVE);
}

/** True when an effect names a kind, and a seat and an object that it can use. */
static bool effect_ok(const MoTechGameMatch *match, MoTechGameEffect effect) {
    bool present = seat_has(match, effect.seat, MOTECH_GAME_SEAT_PRESENT);
    bool object = effect.object < MOTECH_GAME_OBJECTS_MAX;
    switch (effect.kind) {
    case MOTECH_GAME_EFFECT_RESPAWN:
        return seat_in(match, effect.seat);
    case MOTECH_GAME_EFFECT_LOADOUT:
    case MOTECH_GAME_EFFECT_FORM:
        return present;
    case MOTECH_GAME_EFFECT_OBJECT_HOME:
    case MOTECH_GAME_EFFECT_OBJECT_REMOVE:
        return object;
    case MOTECH_GAME_EFFECT_OBJECT_GIVE:
        return object && can_carry(match, effect.seat);
    case MOTECH_GAME_EFFECT_OBJECT_DROP:
        return object && present;
    case MOTECH_GAME_EFFECT_CUE:
        return present || effect.seat == MOTECH_GAME_SEAT_NONE;
    default:
        return false;
    }
}

/** Sets or clears CARRIES of a seat by the objects it has. */
static void count_hands(MoTechGameMatch *match, uint32_t seat) {
    uint32_t held = 0;
    for (size_t i = 0; i < MOTECH_GAME_OBJECTS_MAX; i++) {
        held |= match->objects[i].carrier == seat ? (uint32_t)MOTECH_GAME_SEAT_CARRIES : 0u;
    }
    uint32_t others = match->seats[seat].flags & ~(uint32_t)MOTECH_GAME_SEAT_CARRIES;
    match->seats[seat].flags = others | held;
}

/** Puts an object in a new state and settles who carries. */
static void move_object(MoTechGameMatch *match, uint32_t object, uint32_t state, uint32_t carrier) {
    uint32_t before = match->objects[object].carrier;
    match->objects[object] = (MoTechGameObject){.state = state, .carrier = carrier};
    if (before != MOTECH_GAME_SEAT_NONE) {
        count_hands(match, before);
    }
    if (carrier != MOTECH_GAME_SEAT_NONE) {
        count_hands(match, carrier);
    }
}

int motech_game_effect(MoTechGameStep *step, MoTechGameEffect effect) {
    if (!step_ok(step) || !step->match->mode || !effect_ok(step->match, effect)) {
        return MOTECH_ERR_INVALID;
    }
    if (step->effect_count == step->effect_capacity) {
        return MOTECH_ERR_FULL;
    }
    step->effects[step->effect_count] = effect;
    step->effect_count++;
    switch (effect.kind) {
    case MOTECH_GAME_EFFECT_OBJECT_HOME:
        move_object(step->match, effect.object, MOTECH_GAME_OBJECT_HOME, MOTECH_GAME_SEAT_NONE);
        break;
    case MOTECH_GAME_EFFECT_OBJECT_GIVE:
        move_object(step->match, effect.object, MOTECH_GAME_OBJECT_CARRIED, effect.seat);
        break;
    case MOTECH_GAME_EFFECT_OBJECT_DROP:
        move_object(step->match, effect.object, MOTECH_GAME_OBJECT_DROPPED, MOTECH_GAME_SEAT_NONE);
        break;
    case MOTECH_GAME_EFFECT_OBJECT_REMOVE:
        move_object(step->match, effect.object, MOTECH_GAME_OBJECT_ABSENT, MOTECH_GAME_SEAT_NONE);
        break;
    default:
        break;
    }
    return MOTECH_OK;
}

/** Adds two numbers. Returns false and stores nothing when the sum leaves 32 bits. */
static bool add_ok(int32_t number, int32_t amount, int32_t *out) {
    int64_t sum = (int64_t)number + amount;
    if (sum < INT32_MIN || sum > INT32_MAX) {
        return false;
    }
    *out = (int32_t)sum;
    return true;
}

int motech_game_score(MoTechGameStep *step, uint32_t seat, int32_t score, int32_t objective) {
    if (!step_ok(step) || !seat_has(step->match, seat, MOTECH_GAME_SEAT_PRESENT)) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameSeat *entry = &step->match->seats[seat];
    MoTechGameSeat seat_sum = *entry;
    if (!add_ok(entry->score, score, &seat_sum.score) ||
        !add_ok(entry->objective, objective, &seat_sum.objective)) {
        return MOTECH_ERR_INVALID;
    }
    if (entry->team != MOTECH_GAME_TEAM_NONE) {
        MoTechGameTeam *team = &step->match->teams[entry->team];
        MoTechGameTeam team_sum = *team;
        if (!add_ok(team->score, score, &team_sum.score) ||
            !add_ok(team->objective, objective, &team_sum.objective)) {
            return MOTECH_ERR_INVALID;
        }
        *team = team_sum;
    }
    *entry = seat_sum;
    return MOTECH_OK;
}

int motech_game_team_set(MoTechGameStep *step, uint32_t seat, uint32_t team) {
    bool refused = !step_ok(step) || !step->match->mode || team >= step->match->team_count;
    if (refused || !seat_has(step->match, seat, MOTECH_GAME_SEAT_PRESENT)) {
        return MOTECH_ERR_INVALID;
    }
    bool changes = (step->match->mode->traits & MOTECH_GAME_TRAIT_TEAM_CHANGE) != 0;
    if (!changes && step->match->phase != MOTECH_GAME_PHASE_IDLE) {
        return MOTECH_ERR_INVALID;
    }
    step->match->seats[seat].team = team;
    return MOTECH_OK;
}

/** The total of the side of one seat that a rule kind counts. */
static int64_t total_of(const MoTechGameMatch *match, bool teams, uint32_t side, uint32_t kind) {
    switch (kind) {
    case MOTECH_GAME_RULE_SCORE:
        return teams ? match->teams[side].score : match->seats[side].score;
    case MOTECH_GAME_RULE_OBJECTIVE:
        return teams ? match->teams[side].objective : match->seats[side].objective;
    case MOTECH_GAME_RULE_HOLD_SECONDS:
        return teams ? match->teams[side].hold_ticks : match->seats[side].hold_ticks;
    case MOTECH_GAME_RULE_ROUNDS:
        return teams ? match->teams[side].rounds : match->seats[side].rounds;
    default:
        return 0;
    }
}

/** Finds the side of the present seats with the highest total, or nobody when sides tie for it. */
static MoTechGameResult leader(const MoTechGameMatch *match, uint32_t kind, int64_t *best) {
    bool teams = by_teams(match);
    uint32_t side = MOTECH_GAME_SEAT_NONE;
    bool tied = false;
    *best = INT64_MIN;
    for (uint32_t i = 0; i < match->seat_count; i++) {
        if (!seat_has(match, i, MOTECH_GAME_SEAT_PRESENT)) {
            continue;
        }
        uint32_t own = teams ? match->seats[i].team : i;
        int64_t total = total_of(match, teams, own, kind);
        if (total > *best) {
            *best = total;
            side = own;
            tied = false;
        } else if (total == *best && own != side) {
            tied = true;
        }
    }
    return won_by(teams, tied ? MOTECH_GAME_SEAT_NONE : side, kind);
}

/** Ends the round of a mode with rounds, or else the match. */
static void end_with(MoTechGameMatch *match, MoTechGameResult result) {
    if ((match->mode->traits & MOTECH_GAME_TRAIT_ROUNDS) != 0) {
        match->phase = MOTECH_GAME_PHASE_ROUND_OVER;
        match->round_result = result;
    } else {
        match->phase = MOTECH_GAME_PHASE_MATCH_OVER;
        match->result = result;
    }
}

/** True when the match has a time limit and the round has reached it. */
static bool time_over(const MoTechGameMatch *match) {
    int32_t time = motech_game_rule(match, MOTECH_GAME_RULE_SECONDS);
    return time > 0 && match->round_ticks >= (uint32_t)time;
}

int motech_game_decide_limit(MoTechGameStep *step, uint32_t kind) {
    bool refused = !step_ok(step) || !step->match->mode || kind < MOTECH_GAME_RULE_SCORE;
    if (refused || kind >= MOTECH_GAME_RULE_LIVES) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    if (match->phase != MOTECH_GAME_PHASE_PLAY) {
        return MOTECH_OK; /* an earlier call of this decide ended it */
    }
    int64_t best = 0;
    MoTechGameResult first = leader(match, kind, &best);
    int32_t limit = motech_game_rule(match, kind);
    if (kind != MOTECH_GAME_RULE_SECONDS && limit > 0 && best >= limit) {
        match->phase = MOTECH_GAME_PHASE_MATCH_OVER;
        match->result = first;
        return MOTECH_OK;
    }
    if (time_over(match)) {
        bool counts = kind != MOTECH_GAME_RULE_SECONDS && kind != MOTECH_GAME_RULE_ROUNDS;
        MoTechGameResult result = counts ? first : NOBODY;
        result.rule = MOTECH_GAME_RULE_SECONDS;
        end_with(match, result);
    }
    return MOTECH_OK;
}

int motech_game_decide_last(MoTechGameStep *step) {
    if (!step_ok(step) || !step->match->mode) {
        return MOTECH_ERR_INVALID;
    }
    MoTechGameMatch *match = step->match;
    if (match->phase != MOTECH_GAME_PHASE_PLAY) {
        return MOTECH_OK; /* an earlier call of this decide ended it */
    }
    bool teams = by_teams(match);
    uint32_t last = MOTECH_GAME_SEAT_NONE;
    for (uint32_t i = 0; i < match->seat_count; i++) {
        if (!seat_in(match, i)) {
            continue;
        }
        uint32_t side = teams ? match->seats[i].team : i;
        if (last != MOTECH_GAME_SEAT_NONE && side != last) {
            return MOTECH_OK; /* two sides are left */
        }
        last = side;
    }
    end_with(match, won_by(teams, last, 0));
    return MOTECH_OK;
}
