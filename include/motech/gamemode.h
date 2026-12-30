#ifndef MOTECH_GAMEMODE_H
#define MOTECH_GAMEMODE_H

#include <stdint.h>

#include "motech/gamemode_hud.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/shared_random.h"
#include "motech/status.h"

/**
 * @module The game modes of a title: a registry of mode tables, the record of one match and the
 * callbacks that decide it. A seat is one place of a match, and its index is the participant id in
 * a title with netplay. A callback MUST NOT render, play sound, allocate or read a clock.
 */

#define MOTECH_GAME_MODES_MAX 64u
#define MOTECH_GAME_MODE_ID_BYTES 32u
#define MOTECH_GAME_RULES_MAX 4u
#define MOTECH_GAME_OBJECTS_MAX 8u
#define MOTECH_GAME_PRIVATE_BYTES 256u
#define MOTECH_GAME_SEAT_NONE UINT32_MAX
#define MOTECH_GAME_TEAM_NONE UINT32_MAX
#define MOTECH_GAME_UNCAPPED UINT32_MAX    /* a mode without a largest number of seats or teams */
#define MOTECH_GAME_TITLE_BITS 0xffff0000u /* the traits and markers that a title defines */

/**
 * What a mode is, for menus and for the game around it.
 * @behavior Each bit states one property that a title may read without a callback.
 */
typedef enum MoTechGameTraits : uint32_t {
    MOTECH_GAME_TRAIT_TEAMS = 1, /* teams may be chosen before the match */
    MOTECH_GAME_TRAIT_ROUNDS = 2,
    MOTECH_GAME_TRAIT_NO_RESPAWN = 4,    /* a fallen seat waits for the next round */
    MOTECH_GAME_TRAIT_CARRY = 8,         /* an object can be carried */
    MOTECH_GAME_TRAIT_TEAM_CHANGE = 16,  /* a team may change during a round */
    MOTECH_GAME_TRAIT_LOADOUT_TIERS = 32 /* the mode chooses the loadout */
} MoTechGameTraits;
/**
 * The places of a level that a mode needs.
 * @behavior Each bit names one group of markers. A mode fits a level that has all of its groups.
 */
typedef enum MoTechGameMarkers : uint32_t {
    MOTECH_GAME_MARKER_SPAWN_FFA = 1,
    MOTECH_GAME_MARKER_SPAWN_TEAMS = 2,
    MOTECH_GAME_MARKER_BASES = 4,
    MOTECH_GAME_MARKER_CENTER = 8,
    MOTECH_GAME_MARKER_ITEMS = 16
} MoTechGameMarkers;
/**
 * What a limit counts.
 * @behavior Names the unit of a rule. A mode has at most one rule of each kind. 0 is no kind.
 */
typedef enum MoTechGameRuleKind : uint32_t {
    MOTECH_GAME_RULE_SCORE = 1,
    MOTECH_GAME_RULE_SECONDS, /* the time of the match, or of a round with ROUNDS */
    MOTECH_GAME_RULE_OBJECTIVE,
    MOTECH_GAME_RULE_HOLD_SECONDS,
    MOTECH_GAME_RULE_ROUNDS, /* the rounds that win the match */
    MOTECH_GAME_RULE_LIVES   /* what each seat starts with */
} MoTechGameRuleKind;
/**
 * One adjustable rule of a mode.
 * @behavior Gives a menu its label and range, and the match its value.
 * @invariant 0 <= min <= initial <= max and step > 0. The value 0 means no limit.
 */
typedef struct MoTechGameRule {
    uint32_t kind; /* MoTechGameRuleKind */
    int32_t min;
    int32_t max;
    int32_t initial;
    int32_t step;
    const char *label; /* a text key of the title */
} MoTechGameRule;
/**
 * What binds one seat now.
 * @behavior The title reads the bits each tick instead of asking which mode runs.
 * @invariant A mode sets OUT, MARKED and the RESTRICT bits. The match functions set the others.
 */
typedef enum MoTechGameSeatFlags : uint32_t {
    MOTECH_GAME_SEAT_PRESENT = 1,
    MOTECH_GAME_SEAT_ALIVE = 2,
    MOTECH_GAME_SEAT_OUT = 4, /* does not return in this round */
    MOTECH_GAME_SEAT_CARRIES = 8,
    MOTECH_GAME_SEAT_MARKED = 16, /* the one that the others hunt */
    MOTECH_GAME_SEAT_RESTRICT_ATTACK = 32,
    MOTECH_GAME_SEAT_RESTRICT_PICKUP = 64
} MoTechGameSeatFlags;
/**
 * One seat of a match.
 * @behavior Holds the numbers that modes, menus and results share, and all that a mode keeps for a
 * seat. A mode adds round_score to score when the round ends.
 */
typedef struct MoTechGameSeat {
    uint32_t flags; /* MoTechGameSeatFlags */
    int32_t score;
    int32_t round_score;
    int32_t objective;
    uint32_t eliminations;
    uint32_t falls;
    uint32_t hold_ticks;
    int32_t lives;
    uint32_t rounds;    /* won without a team */
    uint32_t team;      /* MOTECH_GAME_TEAM_NONE without one */
    uint32_t home_team; /* the team after match_start, which each round begins with */
    uint32_t tier;      /* the loadout step */
} MoTechGameSeat;
/**
 * One team of a match.
 * @behavior Holds what its seats earned while they were in it, and the rounds it won.
 */
typedef struct MoTechGameTeam {
    int32_t score;
    int32_t objective;
    uint32_t hold_ticks;
    uint32_t rounds;
} MoTechGameTeam;

/**
 * Where an object of a mode is.
 * @behavior ABSENT is not in the world. HOME is at its marker. Only effects change the state.
 */
typedef enum MoTechGameObjectState : uint32_t {
    MOTECH_GAME_OBJECT_ABSENT = 0,
    MOTECH_GAME_OBJECT_HOME,
    MOTECH_GAME_OBJECT_CARRIED,
    MOTECH_GAME_OBJECT_DROPPED
} MoTechGameObjectState;
/**
 * One object of a mode, such as something to carry or a place to touch.
 * @behavior Says who has it and for how long. The title owns its exact position.
 */
typedef struct MoTechGameObject {
    uint32_t state;   /* MoTechGameObjectState */
    uint32_t since;   /* ticks in this state */
    uint32_t carrier; /* MOTECH_GAME_SEAT_NONE unless CARRIED */
} MoTechGameObject;
/**
 * The step of a match.
 * @behavior ROUND_OVER waits for motech_game_match_next_round. MATCH_OVER is final.
 */
typedef enum MoTechGamePhase : uint32_t {
    MOTECH_GAME_PHASE_IDLE = 0, /* also while match_start runs */
    MOTECH_GAME_PHASE_PLAY,
    MOTECH_GAME_PHASE_ROUND_OVER,
    MOTECH_GAME_PHASE_MATCH_OVER
} MoTechGamePhase;
/**
 * Who won a round or a match.
 * @behavior Names one seat, one team, or neither for a draw. At most one of the two is set.
 */
typedef struct MoTechGameResult {
    uint32_t seat; /* MOTECH_GAME_SEAT_NONE for none */
    uint32_t team; /* MOTECH_GAME_TEAM_NONE for none */
    uint32_t rule; /* the MoTechGameRuleKind that ended it, 0 for the last one standing */
} MoTechGameResult;

typedef struct MoTechGameModeDef MoTechGameModeDef;

/**
 * The whole record of one match. The caller owns it and both arrays.
 * @behavior Holds everything that a mode reads or writes. `bytes` belongs to the mode alone, which
 * writes numbers there with motech_state_put_u32, so that every machine saves the same bytes.
 * @invariant A mode keeps no state elsewhere. A zeroed record is IDLE and has no match.
 */
typedef struct MoTechGameMatch {
    const MoTechGameModeDef *mode;
    MoTechGameSeat *seats MOTECH_COUNTED_BY_OR_NULL(seat_count);
    MoTechGameTeam *teams MOTECH_COUNTED_BY_OR_NULL(team_count);
    uint32_t seat_count;
    uint32_t team_count;
    uint64_t tick;
    uint32_t phase; /* MoTechGamePhase */
    uint32_t round; /* 1 for the first */
    uint32_t round_ticks;
    uint32_t ticks_per_second;
    int32_t rules[MOTECH_GAME_RULES_MAX]; /* in the order of mode->rules, seconds as ticks */
    MoTechGameResult round_result;
    MoTechGameResult result;
    MoTechGameObject objects[MOTECH_GAME_OBJECTS_MAX];
    uint8_t bytes[MOTECH_GAME_PRIVATE_BYTES];
} MoTechGameMatch;

/**
 * What a mode asks the title to do.
 * @behavior The comment of each kind names its members. Forms and cues are numbers of the title.
 */
typedef enum MoTechGameEffectKind : uint32_t {
    MOTECH_GAME_EFFECT_RESPAWN = 1,   /* seat */
    MOTECH_GAME_EFFECT_LOADOUT,       /* seat, value: tier */
    MOTECH_GAME_EFFECT_FORM,          /* seat, value: form, 0 for its own body */
    MOTECH_GAME_EFFECT_OBJECT_HOME,   /* object */
    MOTECH_GAME_EFFECT_OBJECT_GIVE,   /* object, seat, which is ALIVE. Needs the trait CARRY */
    MOTECH_GAME_EFFECT_OBJECT_DROP,   /* object, seat whose place it takes */
    MOTECH_GAME_EFFECT_OBJECT_REMOVE, /* object */
    MOTECH_GAME_EFFECT_CUE            /* seat or MOTECH_GAME_SEAT_NONE, value: cue */
} MoTechGameEffectKind;
/**
 * One request of a mode to the title.
 * @behavior The title carries out effects in order, after the call returns and before the next.
 */
typedef struct MoTechGameEffect {
    uint32_t kind; /* MoTechGameEffectKind */
    int32_t value;
    uint32_t seat;
    uint32_t object;
} MoTechGameEffect;
/**
 * What a callback works with.
 * @behavior Gives the match, the shared random record and room for effects.
 * @invariant A mode draws with motech_shared_random_keyed only.
 */
typedef struct MoTechGameStep {
    MoTechGameMatch *match;
    const MoTechSharedRandom *random;
    MoTechGameEffect *effects MOTECH_COUNTED_BY_OR_NULL(effect_capacity);
    uint32_t effect_capacity;
    uint32_t effect_count; /* the caller sets it to 0 before each call */
} MoTechGameStep;

/**
 * One mode of a game.
 * @behavior Describes the mode for menus and holds its callbacks. A negative status of any but hud
 * ends the match as a draw. credited is MOTECH_GAME_SEAT_NONE when nobody caused the fall, and the
 * victim itself for a self elimination. decide stays in PLAY, or sets ROUND_OVER and round_result,
 * or sets MATCH_OVER and result. hud writes at most `capacity` items and changes nothing.
 * @invariant The table is constant and outlives the registry. match_start and decide are mandatory,
 * and CARRY needs eliminated and left, which take every object from the seat. Any other callback
 * may be nullptr. teams_max 0 is a mode without teams. teams_min 0 makes teams optional.
 */
struct MoTechGameModeDef {
    MoTechTableHeader table;
    const char *id;                     /* lower case letters, digits and hyphens */
    const char *title;                  /* a text key of the title */
    const char *summary;                /* a text key of the title */
    MOTECH_NULLABLE(const char *) icon; /* a picture key of the title */
    uint32_t traits;                    /* MoTechGameTraits */
    uint32_t markers;                   /* MoTechGameMarkers */
    uint32_t participants_min;          /* 1 or more */
    uint32_t participants_max;          /* or MOTECH_GAME_UNCAPPED */
    uint32_t teams_min;                 /* 0, or 2 or more */
    uint32_t teams_max;                 /* 0, or 2 or more, or MOTECH_GAME_UNCAPPED */
    const MoTechGameRule *rules MOTECH_COUNTED_BY_OR_NULL(rule_count);
    uint32_t rule_count; /* 0 to MOTECH_GAME_RULES_MAX */
    int (*match_start)(MoTechGameStep *step);
    int (*round_start)(MoTechGameStep *step);
    int (*tick)(MoTechGameStep *step);
    int (*spawned)(MoTechGameStep *step, uint32_t seat);
    int (*eliminated)(MoTechGameStep *step, uint32_t victim, uint32_t credited);
    int (*touched)(MoTechGameStep *step, uint32_t seat, uint32_t object);
    int (*left)(MoTechGameStep *step, uint32_t seat);
    int (*decide)(MoTechGameStep *step);
    int (*hud)(const MoTechGameMatch *match, uint32_t viewer, MoTechGameHudItem *out,
               uint32_t capacity, uint32_t *count);
};

/**
 * The modes of a title, in caller storage.
 * @behavior Keeps the order of registration. Ids are unique. A zeroed record is empty.
 */
typedef struct MoTechGameModes {
    const MoTechGameModeDef *defs[MOTECH_GAME_MODES_MAX];
    uint32_t count; /* 0 to MOTECH_GAME_MODES_MAX */
} MoTechGameModes;

/**
 * Checks a mode table without a call into it.
 * @behavior Returns MOTECH_OK, a refusal of motech_table_check or MOTECH_ERR_CONTRACT.
 */
[[nodiscard]] int motech_game_mode_check(const MoTechGameModeDef *def);
/**
 * Adds a mode, whether built in or from a mod.
 * @behavior Checks the table and appends it. A taken id returns MOTECH_ERR_EXISTS and a full
 * registry MOTECH_ERR_FULL. A refused call changes nothing.
 */
[[nodiscard]] int motech_game_modes_register(MoTechGameModes *modes, const MoTechGameModeDef *def);
/**
 * Finds a mode by id.
 * @behavior Returns the table, or nullptr when no mode has the id.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechGameModeDef *)
    motech_game_modes_find(const MoTechGameModes *modes, const char *id);
/**
 * Tells whether a checked mode can be played here.
 * @behavior Returns true when `markers` holds every place of the mode and both counts are in range.
 * 0 teams fit a mode with optional teams or none, and 1 team never fits.
 */
[[nodiscard]] bool motech_game_mode_fits(MOTECH_NONNULL(const MoTechGameModeDef *) def,
                                         uint32_t markers, uint32_t participants, uint32_t teams);

/**
 * What a match starts from.
 * @behavior Names the mode, the arrays that the match will use and one value for each rule. The
 * caller sets flags of each seat to PRESENT or 0, and team to a team or MOTECH_GAME_TEAM_NONE.
 * @invariant The arrays outlive the match. A mode that gives each solo seat a team of its own needs
 * as many teams as seats. A team without a seat changes nothing.
 */
typedef struct MoTechGameSetup {
    const MoTechGameModeDef *mode;
    MoTechGameSeat *seats MOTECH_COUNTED_BY(seat_count);
    MoTechGameTeam *teams MOTECH_COUNTED_BY_OR_NULL(team_count);
    const int32_t *values MOTECH_COUNTED_BY_OR_NULL(value_count);
    uint32_t seat_count;
    uint32_t team_count;
    uint32_t value_count; /* mode->rule_count */
    uint32_t ticks_per_second;
    uint32_t markers; /* MoTechGameMarkers that the level has */
} MoTechGameSetup;

/**
 * Starts a match and its first round.
 * @behavior Clears the record and the arrays, then runs match_start and round_start.
 * @invariant A mode that does not fit returns MOTECH_ERR_UNSUPPORTED, and a bad value or seat
 * MOTECH_ERR_INVALID. Both change nothing. After match_start every present seat has a team or none
 * has, and with teams_min every one has, or the match ends with MOTECH_ERR_CONTRACT.
 */
[[nodiscard]] int motech_game_match_start(MoTechGameStep *step, const MoTechGameSetup *setup);
/**
 * Starts the next round, with no seat in the world.
 * @behavior Clears round_score, the objects and every flag but PRESENT, gives each seat its
 * home_team, then runs round_start. Any phase but ROUND_OVER returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_match_next_round(MoTechGameStep *step);
/**
 * Runs one tick of the match, after the facts of that tick.
 * @behavior Moves the clocks and the hold time of each carrier, then runs tick and decide.
 * @invariant Any phase but PLAY returns MOTECH_ERR_INVALID and changes nothing. So do the four
 * facts below. The winner of a round gets it in `rounds`, and the ROUNDS rule then ends the match.
 */
[[nodiscard]] int motech_game_match_tick(MoTechGameStep *step);
/**
 * States that a seat entered the world.
 * @behavior Sets ALIVE and runs spawned.
 * @invariant A seat that is not PRESENT, is OUT or is ALIVE already returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_match_spawned(MoTechGameStep *step, uint32_t seat);
/**
 * States that a seat fell.
 * @behavior Counts the fall and the elimination, clears ALIVE, then runs eliminated and decide.
 * @invariant A victim not ALIVE or a credited seat not PRESENT returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_match_eliminated(MoTechGameStep *step, uint32_t victim,
                                               uint32_t credited);
/**
 * States that a seat reached an object.
 * @behavior Runs touched and decide.
 * @invariant A seat that is not ALIVE or an object that is ABSENT returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_match_touched(MoTechGameStep *step, uint32_t seat, uint32_t object);
/**
 * States that a seat left the match.
 * @behavior Runs left, clears every flag, then runs decide.
 * @invariant A seat that is not PRESENT returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_match_left(MoTechGameStep *step, uint32_t seat);
/**
 * Fills the display of one viewer.
 * @behavior Runs hud, or writes no item for a mode without one.
 */
[[nodiscard]] int motech_game_match_hud(const MoTechGameMatch *match, uint32_t viewer,
                                        MoTechGameHudItem *out, uint32_t capacity, uint32_t *count);
/**
 * Asks the title for an effect. For callbacks only, as are the calls below.
 * @behavior Appends the effect and moves the object in the match when it names one. No room returns
 * MOTECH_ERR_FULL and a bad member MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_effect(MoTechGameStep *step, MoTechGameEffect effect);
/**
 * Adds to the numbers of a seat and of its team.
 * @behavior Adds both amounts. A sum outside 32 bits returns MOTECH_ERR_INVALID and adds nothing.
 */
[[nodiscard]] int motech_game_score(MoTechGameStep *step, uint32_t seat, int32_t score,
                                    int32_t objective);
/**
 * Moves a seat to a team until the round ends, or for the whole match in match_start.
 * @behavior Keeps the totals of both teams. After match_start the mode needs TEAM_CHANGE.
 */
[[nodiscard]] int motech_game_team_set(MoTechGameStep *step, uint32_t seat, uint32_t team);
/**
 * Reads a rule of the running match, with seconds as ticks.
 * @behavior Returns the value of the rule of this kind, or 0 when the mode has none.
 */
[[nodiscard]] int32_t motech_game_rule(MOTECH_NONNULL(const MoTechGameMatch *) match,
                                       uint32_t kind);
/**
 * Ends the match by a limit, or by time. Teams compare when any seat has one, else seats.
 * @behavior Sets MATCH_OVER when a side reached the rule of this kind. When SECONDS ran out it ends
 * the round with ROUNDS, else the match. The highest total of `kind` wins and equal ones draw.
 * @invariant Time with the kind ROUNDS or SECONDS is a draw. LIVES returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_game_decide_limit(MoTechGameStep *step, uint32_t kind);
/**
 * Ends the round when one side is left.
 * @behavior Sets ROUND_OVER with ROUNDS, or else MATCH_OVER, when at most one seat, or one team
 * when any seat has one, is not OUT. None left gives a draw.
 */
[[nodiscard]] int motech_game_decide_last(MoTechGameStep *step);

#endif
