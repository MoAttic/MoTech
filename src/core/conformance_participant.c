#include "conformance_toy.h"

#include <string.h>

/**
 * @module Checks the bytes of the move command, the participant set and its controllers. A refused
 * read MUST write nothing.
 */

/** The values of the participant checks. */
enum {
    FULL_SET = MOTECH_PARTICIPANT_MAX,
    SAMPLE_TICK = 0x01020304,
    SAMPLE_BUTTONS = 0x0A0B0C0D,
    SAMPLE_SEAT = 3,
    SAMPLE_FRACTION = 64,
    SAMPLE_IMPULSE = 9,
    BUTTON_OFFSET = 4,
    VIEW_TICK = 100,
    SWAP_TICK = 10,
    TRACK_FIRST = 5,
    TRACK_COUNT = 3
};

static constexpr uint32_t WIRE_TICK_BITS = 32;

/** A controller that counts its calls and can stay silent. */
typedef struct Script {
    uint32_t calls;
    uint32_t buttons;
    uint32_t last_id;
    bool silent;
    bool ordered;
    uint8_t fraction; /* a fraction without a timed action, which makes a command malformed */
    int failure;      /* returned by fill when it is not MOTECH_OK */
} Script;

/** Fills a command that carries the button mark of the script. */
static int script_fill(void *self, MoTechParticipantId id, uint64_t tick, MoTechMoveCmd *out) {
    Script *script = self;
    if (script->ordered) {
        script->ordered = script->calls % FULL_SET == 0u || id > script->last_id;
    }
    script->calls++;
    script->last_id = id;
    if (script->silent) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (script->failure != MOTECH_OK) {
        return script->failure;
    }
    *out = (MoTechMoveCmd){.tick = (uint32_t)tick + 1,
                           .buttons = script->buttons,
                           .impulse = SAMPLE_IMPULSE,
                           .action_fraction = script->fraction,
                           .seat = SAMPLE_SEAT};
    return MOTECH_OK;
}

/** The controller table of a script. */
static MoTechController script_controller(Script *script) {
    return (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = script,
                              .kind = MOTECH_CONTROLLER_BOT_AI,
                              .fill = script_fill};
}

/** A command with every member set. */
static MoTechMoveCmd sample_cmd(void) {
    return (MoTechMoveCmd){.tick = SAMPLE_TICK,
                           .buttons = SAMPLE_BUTTONS,
                           .axes = {1, -1, INT16_MAX, INT16_MIN},
                           .yaw = UINT32_MAX,
                           .pitch = SAMPLE_BUTTONS,
                           .impulse = SAMPLE_IMPULSE,
                           .action_fraction = SAMPLE_FRACTION,
                           .flags = MOTECH_MOVE_TIMED,
                           .seat = SAMPLE_SEAT,
                           .title = {1, 2, SAMPLE_SEAT, SAMPLE_IMPULSE}};
}

/** A refused read writes nothing. */
static void check_refused_read(MoTechConformance *r, const void *bytes, size_t size, int want) {
    MoTechMoveCmd out = {.tick = SAMPLE_TICK};
    MoTechMoveCmd before = out;
    MOTECH_TOY_EXPECT(r, motech_move_cmd_read(bytes, size, &out) == want);
    MOTECH_TOY_EXPECT(r, memcmp(&out, &before, sizeof(out)) == 0);
}

/** The canonical bytes are little endian and read back, and malformed ones are refused. */
static void check_bytes(MoTechConformance *r) {
    MoTechMoveCmd cmd = sample_cmd();
    uint8_t bytes[MOTECH_MOVE_CMD_BYTES] = {0};
    motech_move_cmd_write(&cmd, bytes);
    static const uint8_t head[] = {4, 3, 2, 1};
    static const uint8_t buttons[] = {0x0D, 0x0C, 0x0B, 0x0A};
    MOTECH_TOY_EXPECT(r, memcmp(bytes, head, sizeof(head)) == 0);
    MOTECH_TOY_EXPECT(r, memcmp(bytes + BUTTON_OFFSET, buttons, sizeof(buttons)) == 0);
    MoTechMoveCmd back = {0};
    MOTECH_TOY_EXPECT(r, motech_move_cmd_read(bytes, sizeof(bytes), &back) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, memcmp(&back, &cmd, sizeof(cmd)) == 0);
    check_refused_read(r, bytes, sizeof(bytes) - 1, MOTECH_ERR_FORMAT);
    check_refused_read(r, nullptr, sizeof(bytes), MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_move_cmd_read(bytes, sizeof(bytes), nullptr) == MOTECH_ERR_INVALID);
    MoTechMoveCmd bad[] = {cmd, cmd, cmd};
    bad[0].flags |= MOTECH_MOVE_TIMED << 1;
    bad[1].seat = MOTECH_PEER_SEATS_MAX;
    bad[2].flags = 0;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        motech_move_cmd_write(&bad[i], bytes);
        check_refused_read(r, bytes, sizeof(bytes), MOTECH_ERR_FORMAT);
    }
}

/** A repeat never acts or switches twice, and ticks widen around a reference. */
static void check_repeat_and_ticks(MoTechConformance *r) {
    MoTechMoveCmd last = sample_cmd();
    MoTechMoveCmd out = {0};
    motech_move_cmd_repeat(&last, VIEW_TICK, &out);
    MOTECH_TOY_EXPECT(r, out.tick == VIEW_TICK && out.buttons == last.buttons);
    MOTECH_TOY_EXPECT(r, out.yaw == last.yaw && out.axes[2] == last.axes[2]);
    MOTECH_TOY_EXPECT(r, out.impulse == 0 && out.flags == 0 && out.action_fraction == 0);
    motech_move_cmd_repeat(nullptr, VIEW_TICK, &out);
    MoTechMoveCmd neutral = {.tick = VIEW_TICK};
    MOTECH_TOY_EXPECT(r, memcmp(&out, &neutral, sizeof(out)) == 0);
    uint64_t wrap = UINT64_C(1) << WIRE_TICK_BITS;
    MOTECH_TOY_EXPECT(r, motech_tick_expand(wrap + 1, UINT32_MAX) == UINT32_MAX);
    MOTECH_TOY_EXPECT(r, motech_tick_expand(UINT32_MAX, 1) == wrap + 1);
    MOTECH_TOY_EXPECT(r, motech_tick_expand(0, UINT32_MAX) == UINT32_MAX);
    MOTECH_TOY_EXPECT(r, motech_tick_expand(UINT64_MAX, 0) == UINT64_MAX - UINT32_MAX);
    motech_move_cmd_repeat(&last, VIEW_TICK, nullptr);
}

/** One view time against its expected tick and fraction. */
static void check_view(MoTechConformance *r, const MoTechMoveCmd *cmd, uint64_t view_tick,
                       MoTechTickTime want) {
    MoTechTickTime view = {.tick = view_tick};
    MoTechTickTime out = {0};
    MOTECH_TOY_EXPECT(r, motech_action_view_time(cmd, &view, VIEW_TICK, &out) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, out.tick == want.tick && out.fraction == want.fraction);
}

/** The view moves back by the age of the command and the part after the action. */
static void check_action_view(MoTechConformance *r) {
    MoTechMoveCmd cmd = sample_cmd();
    cmd.tick = VIEW_TICK;
    check_view(r, &cmd, VIEW_TICK, (MoTechTickTime){VIEW_TICK - 1, SAMPLE_FRACTION, 0});
    cmd.tick = VIEW_TICK - 2;
    check_view(r, &cmd, VIEW_TICK, (MoTechTickTime){VIEW_TICK - SAMPLE_SEAT, SAMPLE_FRACTION, 0});
    check_view(r, &cmd, 1, (MoTechTickTime){0});
    MoTechTickTime view = {.tick = VIEW_TICK};
    MoTechTickTime out = {0};
    cmd.tick = VIEW_TICK + 1;
    MOTECH_TOY_EXPECT(r,
                      motech_action_view_time(&cmd, &view, VIEW_TICK, &out) == MOTECH_ERR_INVALID);
    cmd.tick = VIEW_TICK;
    cmd.flags = 0;
    MOTECH_TOY_EXPECT(r,
                      motech_action_view_time(&cmd, &view, VIEW_TICK, &out) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_action_view_time(nullptr, &view, VIEW_TICK, &out) ==
                             MOTECH_ERR_INVALID);
    cmd.flags = MOTECH_MOVE_TIMED;
    MOTECH_TOY_EXPECT(r, motech_action_view_time(&cmd, nullptr, VIEW_TICK, &out) ==
                             MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_action_view_time(&cmd, &view, VIEW_TICK, nullptr) ==
                             MOTECH_ERR_INVALID);
    view.fraction = MOTECH_TICK_FRACTIONS;
    MOTECH_TOY_EXPECT(r,
                      motech_action_view_time(&cmd, &view, VIEW_TICK, &out) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, out.tick == 0 && out.fraction == 0);
}

/** Adds 64 unique ids and checks each refusal of add and remove. */
static void check_add(MoTechConformance *r, MoTechParticipants *set, Script *script) {
    MoTechController controller = script_controller(script);
    MoTechParticipant record = {0, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    for (uint32_t id = 0; id < FULL_SET; id++) {
        record.id = (MoTechParticipantId)(FULL_SET - 1 - id);
        MOTECH_TOY_EXPECT(r, motech_participants_add(set, &record, &controller) == MOTECH_OK);
    }
    MOTECH_TOY_EXPECT(r, motech_participants_mask(set) == UINT64_MAX);
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &record, &controller) == MOTECH_ERR_EXISTS);
    MoTechParticipant bad = record;
    bad.id = FULL_SET;
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &bad, &controller) == MOTECH_ERR_INVALID);
    bad = record;
    bad.seat = MOTECH_PEER_SEATS_MAX;
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &bad, &controller) == MOTECH_ERR_INVALID);
    bad = record;
    bad.controller = MOTECH_CONTROLLER_LOCAL_HUMAN;
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &bad, &controller) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_participants_remove(set, 1) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_participants_find(set, 1) == nullptr);
    MOTECH_TOY_EXPECT(r, motech_participants_remove(set, 1) == MOTECH_ERR_NOT_FOUND);
    record.id = 1;
    MoTechController hollow = controller;
    hollow.fill = nullptr;
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &record, &hollow) == MOTECH_ERR_INVALID);
    hollow = controller;
    hollow.table.abi_version = 0;
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &record, &hollow) != MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_participants_find(set, 1) == nullptr);
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &record, &controller) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_participants_find(set, 1) != nullptr);
}

/** One fill per tick in rising id order, with the repeat of a silent controller. */
static void check_fill(MoTechConformance *r, MoTechParticipants *set, Script *script) {
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t repeated = 0;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, 1, cmds, &repeated) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, script->calls == FULL_SET && script->ordered && repeated == 0);
    MOTECH_TOY_EXPECT(r, cmds[1].tick == 1 && cmds[1].seat == 0);
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, 1, cmds, &repeated) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, script->calls == FULL_SET);
    script->silent = true;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, 2, cmds, &repeated) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, repeated == UINT64_MAX);
    MOTECH_TOY_EXPECT(r, cmds[1].tick == 2 && cmds[1].impulse == 0);
    MOTECH_TOY_EXPECT(r, cmds[1].buttons == script->buttons);
    script->silent = false;
    MOTECH_TOY_EXPECT(r, motech_participants_remove(set, 0) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, SAMPLE_SEAT, cmds, &repeated) == MOTECH_OK);
    MoTechMoveCmd zero = {0};
    MOTECH_TOY_EXPECT(r, memcmp(&cmds[0], &zero, sizeof(zero)) == 0);
}

/** A swap takes effect at its tick and is refused for a filled tick or an unknown id. */
static void check_swap(MoTechConformance *r, MoTechParticipants *set, Script *next) {
    MoTechController controller = script_controller(next);
    MoTechParticipant record = {1, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t repeated = 0;
    MOTECH_TOY_EXPECT(r,
                      motech_participants_swap(set, &record, &controller, SWAP_TICK) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r,
                      motech_participants_fill(set, SWAP_TICK - 1, cmds, &repeated) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, next->calls == 0 && cmds[1].buttons != next->buttons);
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, SWAP_TICK, cmds, &repeated) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, next->calls == 1 && cmds[1].buttons == next->buttons);
    MOTECH_TOY_EXPECT(r, motech_participants_swap(set, &record, &controller, SWAP_TICK) ==
                             MOTECH_ERR_INVALID);
    record.id = 0;
    MOTECH_TOY_EXPECT(r, motech_participants_swap(set, &record, &controller, SWAP_TICK + 1) ==
                             MOTECH_ERR_NOT_FOUND);
}

/** Builds a set and runs the add, fill and swap checks on it. */
static void check_set(MoTechConformance *r) {
    MoTechParticipants *set = motech_participants_create();
    MOTECH_TOY_EXPECT(r, set != nullptr);
    if (!set) {
        return;
    }
    Script first = {.buttons = SAMPLE_BUTTONS, .ordered = true};
    Script next = {.buttons = SAMPLE_TICK, .ordered = true};
    check_add(r, set, &first);
    check_fill(r, set, &first);
    check_swap(r, set, &next);
    motech_participants_destroy(set);
    MOTECH_TOY_EXPECT(r, motech_participants_mask(nullptr) == 0);
}

/** A malformed command is never repeated, and a failure of a controller is returned as it is. */
static void check_bad_fills(MoTechConformance *r, MoTechParticipants *set, Script *script) {
    enum { GOOD_TICK = 1, BROKEN_TICK, SILENT_TICK, FAILED_TICK, REFUSED_TICK };
    const MoTechController controller = script_controller(script);
    const MoTechParticipant record = {0, MOTECH_CONTROLLER_BOT_AI, 0, 0};
    MOTECH_TOY_EXPECT(r, motech_participants_add(set, &record, &controller) == MOTECH_OK);
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t repeated = 0;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, GOOD_TICK, cmds, &repeated) == MOTECH_OK);
    script->buttons = SAMPLE_TICK;
    script->fraction = SAMPLE_FRACTION;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, BROKEN_TICK, cmds, &repeated) ==
                             MOTECH_ERR_FORMAT);
    MOTECH_TOY_EXPECT(r, cmds[0].buttons == 0 && cmds[0].action_fraction == 0);
    script->silent = true;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, SILENT_TICK, cmds, &repeated) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, cmds[0].buttons == SAMPLE_BUTTONS && repeated == 1);
    script->silent = false;
    script->failure = MOTECH_ERR_FULL;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, FAILED_TICK, cmds, &repeated) ==
                             MOTECH_ERR_FULL);
    const uint32_t calls = script->calls;
    MOTECH_TOY_EXPECT(r, motech_participants_fill(nullptr, REFUSED_TICK, cmds, &repeated) ==
                             MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, REFUSED_TICK, nullptr, &repeated) ==
                             MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_participants_fill(set, REFUSED_TICK, cmds, nullptr) ==
                             MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, script->calls == calls);
}

/** Runs the refused fills on a set of their own. */
static void check_fill_refusals(MoTechConformance *r) {
    MoTechParticipants *set = motech_participants_create();
    MOTECH_TOY_EXPECT(r, set != nullptr);
    if (!set) {
        return;
    }
    Script script = {.buttons = SAMPLE_BUTTONS, .ordered = true};
    check_bad_fills(r, set, &script);
    motech_participants_destroy(set);
}

/** A track without its bytes, past the address space or without an output is refused. */
static void check_bad_tracks(MoTechConformance *r, const uint8_t *bytes) {
    MoTechController out = {0};
    const MoTechReplayTrack empty = {nullptr, TRACK_COUNT, TRACK_FIRST};
    const MoTechReplayTrack endless = {bytes, SIZE_MAX, TRACK_FIRST};
    const MoTechReplayTrack good = {bytes, TRACK_COUNT, TRACK_FIRST};
    MOTECH_TOY_EXPECT(r, motech_replay_controller(&empty, &out) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_replay_controller(&endless, &out) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, motech_replay_controller(&good, nullptr) == MOTECH_ERR_INVALID);
    MOTECH_TOY_EXPECT(r, out.fill == nullptr);
}

/** A replay feeds its track by tick and refuses a misplaced command. */
static void check_replay(MoTechConformance *r) {
    uint8_t bytes[TRACK_COUNT * MOTECH_MOVE_CMD_BYTES] = {0};
    for (uint32_t i = 0; i < TRACK_COUNT; i++) {
        MoTechMoveCmd cmd = {.tick = TRACK_FIRST + i, .buttons = i};
        motech_move_cmd_write(&cmd, bytes + (size_t)i * MOTECH_MOVE_CMD_BYTES);
    }
    MoTechReplayTrack track = {bytes, TRACK_COUNT, TRACK_FIRST};
    MoTechController replay = {0};
    MOTECH_TOY_EXPECT(r, motech_replay_controller(&track, &replay) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, motech_replay_controller(nullptr, &replay) == MOTECH_ERR_INVALID);
    check_bad_tracks(r, bytes);
    if (!replay.fill) {
        return;
    }
    MoTechMoveCmd out = {0};
    MOTECH_TOY_EXPECT(r, replay.kind == MOTECH_CONTROLLER_REPLAY_DEMO);
    MOTECH_TOY_EXPECT(r, replay.fill(replay.self, 0, TRACK_FIRST + 1, &out) == MOTECH_OK);
    MOTECH_TOY_EXPECT(r, out.buttons == 1);
    MOTECH_TOY_EXPECT(r,
                      replay.fill(replay.self, 0, TRACK_FIRST - 1, &out) == MOTECH_ERR_NOT_FOUND);
    MOTECH_TOY_EXPECT(r, replay.fill(replay.self, 0, TRACK_FIRST + TRACK_COUNT, &out) ==
                             MOTECH_ERR_NOT_FOUND);
    bytes[0]++;
    MOTECH_TOY_EXPECT(r, replay.fill(replay.self, 0, TRACK_FIRST, &out) == MOTECH_ERR_FORMAT);
}

int motech_conformance_participant(MoTechConformance *report) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    check_bytes(report);
    check_repeat_and_ticks(report);
    check_action_view(report);
    check_set(report);
    check_fill_refusals(report);
    check_replay(report);
    return motech_toy_verdict(report);
}
