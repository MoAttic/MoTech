#include "check.h"
#include "motech/participant.h"

typedef struct Source {
    int rc;
    int calls;
    MoTechMoveCmd next;
    MoTechParticipantId last_id;
} Source;

static int source_fill(void *self, MoTechParticipantId participant, uint64_t tick,
                       MoTechMoveCmd *out) {
    (void)tick;
    Source *s = (Source *)self;
    s->calls++;
    s->last_id = participant;
    if (s->rc == MOTECH_OK) {
        *out = s->next;
    }
    return s->rc;
}

static MoTechController controller_of(Source *source, uint32_t kind) {
    return (MoTechController){.table = MOTECH_TABLE_HEADER(MoTechController),
                              .self = source,
                              .kind = kind,
                              .fill = source_fill};
}

static MoTechMoveCmd sample(void) {
    return (MoTechMoveCmd){.tick = 0x01020304u,
                           .buttons = 0x0A0B0C0Du,
                           .axes = {-32768, -1, 1, 32767},
                           .yaw = 0x11223344u,
                           .pitch = 0x55667788u,
                           .impulse = 9,
                           .action_fraction = 200,
                           .flags = MOTECH_MOVE_TIMED,
                           .seat = 7,
                           .title = {1, 2, 3, 4}};
}

static void test_wire(void) {
    MoTechMoveCmd cmd = sample();
    uint8_t bytes[MOTECH_MOVE_CMD_BYTES];
    motech_move_cmd_write(&cmd, bytes);
    CHECK_EQ(bytes[0], 0x04);
    CHECK_EQ(bytes[3], 0x01);
    CHECK_EQ(bytes[9], 0x80); /* high byte of the first axis */
    CHECK_EQ(bytes[24], 9);
    CHECK_EQ(bytes[25], 200); /* the action fraction */
    CHECK_EQ(bytes[26], 1);   /* the timed flag */
    CHECK_EQ(bytes[27], 7);
    CHECK_EQ(bytes[31], 4);
    MoTechMoveCmd back = {0};
    CHECK_EQ(motech_move_cmd_read(bytes, sizeof(bytes), &back), MOTECH_OK);
    CHECK_EQ(memcmp(&back, &cmd, sizeof(cmd)), 0);

    MoTechMoveCmd kept = back;
    CHECK_EQ(motech_move_cmd_read(nullptr, sizeof(bytes), &back), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_move_cmd_read(bytes, sizeof(bytes), nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_move_cmd_read(bytes, sizeof(bytes) - 1, &back), MOTECH_ERR_FORMAT);
    bytes[26] = 2; /* unknown flag */
    CHECK_EQ(motech_move_cmd_read(bytes, sizeof(bytes), &back), MOTECH_ERR_FORMAT);
    bytes[26] = 0; /* an action fraction without the timed flag */
    CHECK_EQ(motech_move_cmd_read(bytes, sizeof(bytes), &back), MOTECH_ERR_FORMAT);
    bytes[26] = MOTECH_MOVE_TIMED;
    bytes[27] = MOTECH_PEER_SEATS_MAX;
    CHECK_EQ(motech_move_cmd_read(bytes, sizeof(bytes), &back), MOTECH_ERR_FORMAT);
    CHECK_EQ(memcmp(&back, &kept, sizeof(back)), 0);
}

static void test_repeat_and_expand(void) {
    MoTechMoveCmd last = sample();
    MoTechMoveCmd out;
    motech_move_cmd_repeat(&last, 100, &out);
    CHECK_EQ(out.tick, 100u);
    CHECK_EQ(out.buttons, last.buttons);
    CHECK_EQ(out.axes[3], last.axes[3]);
    CHECK_EQ(out.yaw, last.yaw);
    CHECK_EQ(out.pitch, last.pitch);
    CHECK_EQ(out.title[2], 3);
    CHECK_EQ(out.impulse, 0);
    CHECK_EQ(out.flags, 0);
    CHECK_EQ(out.action_fraction, 0);
    motech_move_cmd_repeat(nullptr, 101, &out);
    CHECK_EQ(out.tick, 101u);
    CHECK_EQ(out.buttons, 0u);
    CHECK_EQ(out.yaw, 0u);

    uint64_t wrap = 1ull << 32;
    CHECK_EQ(motech_tick_expand(100, 105), 105u);
    CHECK_EQ(motech_tick_expand(100, 95), 95u);
    CHECK_EQ(motech_tick_expand(wrap - 2, 3), wrap + 3);
    CHECK_EQ(motech_tick_expand(wrap + 3, 0xfffffffeu), wrap - 2);
    CHECK_EQ(motech_tick_expand(2, 0xffffffffu), 0xffffffffu); /* never below 0 */
}

static void test_action_view_time(void) {
    MoTechMoveCmd cmd = sample();
    cmd.tick = 98;
    cmd.action_fraction = 64;
    MoTechTickTime view = {.tick = 90, .fraction = 32};
    MoTechTickTime out = {0};
    /* two ticks back, then the 192/256 of the interval that followed the action */
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, &out), MOTECH_OK);
    CHECK_EQ(out.tick, 87u);
    CHECK_EQ(out.fraction, 96u);
    view = (MoTechTickTime){.tick = 1, .fraction = 0};
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, &out), MOTECH_OK);
    CHECK_EQ(out.tick, 0u);
    CHECK_EQ(out.fraction, 0u);
    CHECK_EQ(motech_action_view_time(&cmd, &view, 97, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_action_view_time(nullptr, &view, 100, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_action_view_time(&cmd, nullptr, 100, &out), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, nullptr), MOTECH_ERR_INVALID);
    cmd.flags = 0;
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, &out), MOTECH_ERR_INVALID);
}

/* Null outputs, ticks at the top of the range and counts no array can have. */
static void test_hostile_edges(void) {
    MoTechMoveCmd cmd = sample();
    uint8_t bytes[MOTECH_MOVE_CMD_BYTES] = {0};
    motech_move_cmd_write(nullptr, bytes);
    CHECK_EQ(bytes[0], 0);
    motech_move_cmd_write(&cmd, nullptr);
    motech_move_cmd_repeat(&cmd, 1, nullptr);

    CHECK_EQ(motech_tick_expand(UINT64_MAX, 0), UINT64_MAX - UINT32_MAX);
    CHECK_EQ(motech_tick_expand(UINT64_MAX, UINT32_MAX), UINT64_MAX);

    cmd.tick = 100;
    cmd.action_fraction = 255;
    MoTechTickTime view = {.tick = UINT64_MAX, .fraction = MOTECH_TICK_FRACTIONS - 1};
    MoTechTickTime out = {0};
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, &out), MOTECH_OK);
    CHECK_EQ(out.tick, UINT64_MAX);
    CHECK_EQ(out.fraction, 254u);
    view.fraction = MOTECH_TICK_FRACTIONS;
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, &out), MOTECH_ERR_INVALID);
    view.fraction = UINT32_MAX;
    CHECK_EQ(motech_action_view_time(&cmd, &view, 100, &out), MOTECH_ERR_INVALID);

    MoTechReplayTrack track = {.bytes = bytes, .count = SIZE_MAX / MOTECH_MOVE_CMD_BYTES + 1};
    MoTechController replay;
    CHECK_EQ(motech_replay_controller(&track, &replay), MOTECH_ERR_INVALID);
    track = (MoTechReplayTrack){.bytes = nullptr, .count = 1};
    CHECK_EQ(motech_replay_controller(&track, &replay), MOTECH_ERR_INVALID);
}

static void test_add_refusals(void) {
    MoTechParticipants *set = motech_participants_create();
    CHECK(set != nullptr);
    Source source = {.rc = MOTECH_OK};
    MoTechController bot = controller_of(&source, MOTECH_CONTROLLER_BOT_AI);
    MoTechParticipant who = {.id = 3, .controller = MOTECH_CONTROLLER_BOT_AI};
    CHECK_EQ(motech_participants_add(nullptr, &who, &bot), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_participants_add(set, nullptr, &bot), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_participants_add(set, &who, nullptr), MOTECH_ERR_INVALID);
    MoTechParticipant bad = who;
    bad.id = MOTECH_PARTICIPANT_MAX;
    CHECK_EQ(motech_participants_add(set, &bad, &bot), MOTECH_ERR_INVALID);
    bad = who;
    bad.seat = MOTECH_PEER_SEATS_MAX;
    CHECK_EQ(motech_participants_add(set, &bad, &bot), MOTECH_ERR_INVALID);
    bad = who;
    bad.controller = MOTECH_CONTROLLER_LOCAL_HUMAN;
    CHECK_EQ(motech_participants_add(set, &bad, &bot), MOTECH_ERR_INVALID);
    MoTechController broken = bot;
    broken.fill = nullptr;
    CHECK_EQ(motech_participants_add(set, &who, &broken), MOTECH_ERR_INVALID);
    broken = bot;
    broken.table.struct_size = sizeof(MoTechTableHeader);
    CHECK_EQ(motech_participants_add(set, &who, &broken), MOTECH_ERR_CONTRACT);
    broken = bot;
    broken.table.abi_version = 0;
    CHECK_EQ(motech_participants_add(set, &who, &broken), MOTECH_ERR_VERSION);
    CHECK_EQ(motech_participants_mask(set), 0u);
    CHECK_EQ(motech_participants_mask(nullptr), 0u);
    CHECK(motech_participants_find(set, 3) == nullptr);
    CHECK_EQ(motech_participants_add(set, &who, &bot), MOTECH_OK);
    CHECK_EQ(motech_participants_add(set, &who, &bot), MOTECH_ERR_EXISTS);
    CHECK_EQ(motech_participants_mask(set), 1ull << 3);
    CHECK_EQ(motech_participants_remove(set, 4), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_participants_remove(set, 3), MOTECH_OK);
    CHECK_EQ(motech_participants_mask(set), 0u);
    motech_participants_destroy(set);
    motech_participants_destroy(nullptr);
}

/* A local set seats every human of one machine, up to a whole match. */
static void test_local_seats(uint32_t seats) {
    MoTechParticipants *set = motech_participants_create();
    CHECK(set != nullptr);
    Source human = {.rc = MOTECH_OK, .next = sample()};
    MoTechController local = controller_of(&human, MOTECH_CONTROLLER_LOCAL_HUMAN);
    uint64_t want = 0;
    for (uint32_t seat = 0; seat < seats; seat++) {
        MoTechParticipant who = {.id = (MoTechParticipantId)seat,
                                 .controller = MOTECH_CONTROLLER_LOCAL_HUMAN,
                                 .seat = (uint8_t)seat};
        CHECK_EQ(motech_participants_add(set, &who, &local), MOTECH_OK);
        want |= 1ull << seat;
    }
    CHECK_EQ(motech_participants_mask(set), want);
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t repeated = 1;
    CHECK_EQ(motech_participants_fill(set, 10, cmds, &repeated), MOTECH_OK);
    CHECK_EQ(human.calls, (int)seats);
    CHECK_EQ(repeated, 0u);
    for (uint32_t seat = 0; seat < seats; seat++) {
        const MoTechParticipant *found = motech_participants_find(set, (MoTechParticipantId)seat);
        CHECK(found != nullptr && found->seat == seat);
        CHECK_EQ(cmds[seat].buttons, human.next.buttons);
        CHECK_EQ(cmds[seat].seat, 0);
    }
    MoTechParticipant last = {.id = (MoTechParticipantId)(seats - 1),
                              .controller = MOTECH_CONTROLLER_LOCAL_HUMAN,
                              .seat = (uint8_t)(seats - 1)};
    CHECK_EQ(motech_participants_swap(set, &last, &local, 11), MOTECH_OK);
    motech_participants_destroy(set);
}

/* True when the set holds the participant and the controller drives it. */
static bool is_driven_by(const MoTechParticipants *set, MoTechParticipantId id, uint32_t kind) {
    const MoTechParticipant *found = motech_participants_find(set, id);
    return found != nullptr && found->controller == kind;
}

static void test_fill_and_swap(void) {
    MoTechParticipants *set = motech_participants_create();
    Source human = {.rc = MOTECH_OK, .next = sample()};
    Source bot = {.rc = MOTECH_ERR_NOT_FOUND};
    MoTechController first = controller_of(&human, MOTECH_CONTROLLER_LOCAL_HUMAN);
    MoTechController second = controller_of(&bot, MOTECH_CONTROLLER_BOT_AI);
    MoTechParticipant who = {.id = 63, .controller = MOTECH_CONTROLLER_LOCAL_HUMAN, .seat = 7};
    CHECK_EQ(motech_participants_add(set, &who, &first), MOTECH_OK);
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t repeated = 1;
    CHECK_EQ(motech_participants_fill(set, 10, cmds, &repeated), MOTECH_OK);
    CHECK_EQ(human.last_id, 63);
    CHECK_EQ(cmds[63].tick, 10u);
    CHECK_EQ(cmds[63].seat, 0);
    CHECK_EQ(cmds[63].impulse, 9);
    CHECK_EQ(cmds[0].buttons, 0u);
    CHECK_EQ(repeated, 0u);
    CHECK_EQ(motech_participants_fill(set, 10, cmds, &repeated), MOTECH_ERR_INVALID);
    CHECK_EQ(human.calls, 1);

    MoTechParticipant next = {.id = 63, .controller = MOTECH_CONTROLLER_BOT_AI};
    CHECK_EQ(motech_participants_swap(set, &next, &second, 10), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_participants_swap(set, &next, &second, 12), MOTECH_OK);
    CHECK_EQ(motech_participants_fill(set, 11, cmds, &repeated), MOTECH_OK);
    CHECK(is_driven_by(set, 63, MOTECH_CONTROLLER_LOCAL_HUMAN));
    CHECK_EQ(motech_participants_fill(set, 12, cmds, &repeated), MOTECH_OK);
    CHECK(is_driven_by(set, 63, MOTECH_CONTROLLER_BOT_AI));
    CHECK_EQ(bot.calls, 1);
    CHECK_EQ(repeated, 1ull << 63);
    CHECK_EQ(cmds[63].buttons, human.next.buttons); /* the last command survives the swap */
    CHECK_EQ(cmds[63].impulse, 0);

    next.id = 5;
    CHECK_EQ(motech_participants_swap(set, &next, &second, 20), MOTECH_ERR_NOT_FOUND);
    bot.rc = MOTECH_ERR_IO;
    CHECK_EQ(motech_participants_fill(set, 13, cmds, &repeated), MOTECH_ERR_IO);
    CHECK_EQ(motech_participants_fill(set, 14, nullptr, &repeated), MOTECH_ERR_INVALID);
    motech_participants_destroy(set);
}

/* A fill refuses what a reader refuses, and never repeats a refused command. */
static void test_fill_refuses_bad_flags(void) {
    constexpr uint8_t stray = 0x80u;
    static const struct {
        uint8_t flags;
        uint8_t action_fraction;
    } bad[] = {{MOTECH_MOVE_TIMED << 1, 0}, {MOTECH_MOVE_TIMED | stray, 1}, {UINT8_MAX, 0}, {0, 1}};
    MoTechParticipants *set = motech_participants_create();
    Source source = {.rc = MOTECH_OK, .next = sample()};
    MoTechController bot = controller_of(&source, MOTECH_CONTROLLER_BOT_AI);
    MoTechParticipant who = {.id = 2, .controller = MOTECH_CONTROLLER_BOT_AI};
    CHECK_EQ(motech_participants_add(set, &who, &bot), MOTECH_OK);
    MoTechMoveCmd cmds[MOTECH_PARTICIPANT_MAX];
    uint64_t repeated = 0;
    uint64_t tick = 1;
    CHECK_EQ(motech_participants_fill(set, tick, cmds, &repeated), MOTECH_OK);
    const uint32_t good = cmds[who.id].buttons;
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        source.rc = MOTECH_OK;
        source.next.buttons = ~good;
        source.next.flags = bad[i].flags;
        source.next.action_fraction = bad[i].action_fraction;
        CHECK_EQ(motech_participants_fill(set, ++tick, cmds, &repeated), MOTECH_ERR_FORMAT);
        CHECK_EQ(cmds[who.id].buttons, 0u);
        CHECK_EQ(cmds[who.id].flags, 0);
        source.rc = MOTECH_ERR_NOT_FOUND;
        CHECK_EQ(motech_participants_fill(set, ++tick, cmds, &repeated), MOTECH_OK);
        CHECK_EQ(cmds[who.id].buttons, good);
    }
    motech_participants_destroy(set);

    MoTechMoveCmd cmd = sample();
    cmd.flags = MOTECH_MOVE_TIMED | stray;
    MoTechTickTime view = {.tick = cmd.tick};
    MoTechTickTime out = {0};
    CHECK_EQ(motech_action_view_time(&cmd, &view, cmd.tick, &out), MOTECH_ERR_INVALID);
}

static void test_replay(void) {
    uint8_t bytes[2 * MOTECH_MOVE_CMD_BYTES];
    MoTechMoveCmd cmd = sample();
    cmd.tick = 50;
    motech_move_cmd_write(&cmd, bytes);
    cmd.tick = 99; /* disagrees with its place, tick 51 */
    motech_move_cmd_write(&cmd, bytes + MOTECH_MOVE_CMD_BYTES);
    MoTechReplayTrack track = {.bytes = bytes, .count = 2, .first_tick = 50};
    MoTechController replay;
    CHECK_EQ(motech_replay_controller(nullptr, &replay), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_replay_controller(&track, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_replay_controller(&track, &replay), MOTECH_OK);
    CHECK_EQ(replay.kind, (uint32_t)MOTECH_CONTROLLER_REPLAY_DEMO);
    MoTechMoveCmd out;
    CHECK_EQ(replay.fill(replay.self, 0, 50, &out), MOTECH_OK);
    CHECK_EQ(out.tick, 50u);
    CHECK_EQ(out.buttons, cmd.buttons);
    CHECK_EQ(replay.fill(replay.self, 0, 49, &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(replay.fill(replay.self, 0, 52, &out), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(replay.fill(replay.self, 0, 51, &out), MOTECH_ERR_FORMAT);
}

int main(void) {
    test_begin();
    test_wire();
    test_repeat_and_expand();
    test_action_view_time();
    test_hostile_edges();
    test_add_refusals();
    test_local_seats(9);
    test_local_seats(16);
    test_local_seats(MOTECH_PARTICIPANT_MAX);
    test_fill_and_swap();
    test_fill_refuses_bad_flags();
    test_replay();
    return test_finish();
}
