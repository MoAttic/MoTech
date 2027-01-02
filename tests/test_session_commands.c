#include "check.h"
#include "session/internal.h"

/* Byte offsets of the payloads, from the layouts in the private header. */
constexpr size_t BUNDLE_HEADER_BYTES = 22;
constexpr size_t SEAT_HEADER_BYTES = 5;
constexpr size_t SET_HEADER_BYTES = 17;
/* A change mask of 2 bytes and every member of a command. */
constexpr size_t FULL_COMMAND_BYTES = 29;
constexpr uint64_t WRAP = UINT64_C(1) << 32;

/* A command whose every member differs from that of the seed before it. */
static MoTechMoveCmd make_cmd(uint32_t seed) {
    MoTechMoveCmd cmd = {0};
    cmd.buttons = 1000u + seed;
    for (uint32_t a = 0; a < MOTECH_MOVE_CMD_AXES; a++) {
        cmd.axes[a] = (int16_t)(-100 * (int)a - (int)seed - 1);
    }
    cmd.yaw = 7000u + seed;
    cmd.pitch = 9000u + seed;
    cmd.impulse = (uint8_t)(seed + 1u);
    if (seed % 2u == 0) {
        cmd.flags = MOTECH_MOVE_TIMED;
        cmd.action_fraction = (uint8_t)(seed + 1u);
    }
    for (uint32_t k = 0; k < MOTECH_MOVE_CMD_TITLE_BYTES; k++) {
        cmd.title[k] = (uint8_t)(seed + k + 1u);
    }
    return cmd;
}

static MoTechBundle make_bundle(uint64_t seat_mask, uint32_t count, uint64_t newest) {
    MoTechBundle bundle = {
        .newest = newest, .ack = 41, .ack_bits = 0xa5a5a5a5u, .seat_mask = seat_mask};
    bundle.count = count;
    for (uint32_t s = 0; s < MOTECH_PEER_SEATS_MAX; s++) {
        bundle.seats[s].view = (MoTechTickTime){.tick = newest - 4u, .fraction = 190u + s};
        for (uint32_t i = 0; i < count; i++) {
            bundle.seats[s].cmds[i] = make_cmd(s * 16u + i);
        }
    }
    return bundle;
}

static void check_seat(const MoTechBundle *sent, const MoTechBundle *got, uint32_t s) {
    CHECK_EQ(got->seats[s].view.tick, sent->seats[s].view.tick);
    CHECK_EQ(got->seats[s].view.fraction, sent->seats[s].view.fraction);
    CHECK_EQ(got->seats[s].view.reserved, 0u);
    for (uint32_t i = 0; i < got->count; i++) {
        MoTechMoveCmd want = sent->seats[s].cmds[i];
        want.tick = (uint32_t)(sent->newest - i);
        want.seat = (uint8_t)s;
        CHECK(memcmp(&got->seats[s].cmds[i], &want, sizeof(want)) == 0);
    }
}

static void check_round_trip(const MoTechBundle *sent, uint64_t reference) {
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES];
    size_t size = 0;
    MoTechBundle got = {0};
    CHECK_EQ(motech_bundle_encode(sent, wire, sizeof(wire), &size), MOTECH_OK);
    CHECK_EQ(motech_bundle_decode(wire, size, reference, &got), MOTECH_OK);
    CHECK_EQ(got.newest, sent->newest);
    CHECK_EQ(got.ack, sent->ack);
    CHECK_EQ(got.ack_bits, sent->ack_bits);
    CHECK_EQ(got.seat_mask, sent->seat_mask);
    CHECK_EQ(got.count, sent->count);
    for (uint32_t s = 0; s < MOTECH_PEER_SEATS_MAX; s++) {
        if ((sent->seat_mask & (UINT64_C(1) << s)) != 0) {
            check_seat(sent, &got, s);
        }
    }
}

static void test_bundle_round_trip(void) {
    MoTechBundle bundle = make_bundle(0x09u, MOTECH_SESSION_COMMANDS_USUAL, 500);
    check_round_trip(&bundle, 490);
    bundle = make_bundle(0x01u, 1, 0);
    bundle.seats[0].view.tick = 0;
    check_round_trip(&bundle, 0);
    bundle = make_bundle(0x80u, 4, WRAP + 1u);
    check_round_trip(&bundle, WRAP - 10u);
    check_round_trip(&bundle, WRAP + 10u);
}

/* All 8 seats with 8 commands fit one payload only with a lower count. */
static void test_bundle_lowers_count(void) {
    MoTechBundle bundle = make_bundle(0xffu, MOTECH_SESSION_COMMANDS_MAX, 900);
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES];
    size_t size = 0;
    MoTechBundle got = {0};
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_OK);
    CHECK_EQ(size, BUNDLE_HEADER_BYTES +
                       8u * (SEAT_HEADER_BYTES + 4u * FULL_COMMAND_BYTES));
    CHECK_EQ(motech_bundle_decode(wire, size, 900, &got), MOTECH_OK);
    CHECK_EQ(got.count, 4u);
    for (uint32_t s = 0; s < 8u; s++) {
        check_seat(&bundle, &got, s);
    }
    size_t untouched = 7;
    CHECK_EQ(motech_bundle_encode(&bundle, wire, 200, &untouched), MOTECH_ERR_FULL);
    CHECK_EQ(untouched, 7u);
}

/* The commands of 64 people on one machine go out in several payloads, each seat in one of them. */
static void test_bundle_splits_seats(void) {
    MoTechBundle bundle = make_bundle(UINT64_MAX, MOTECH_SESSION_COMMANDS_MAX, 900);
    const MoTechBundle whole = bundle;
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES];
    uint64_t left = UINT64_MAX;
    uint32_t payloads = 0;
    while (left != 0) {
        size_t size = 0;
        MoTechBundle got = {0};
        const int rc = motech_bundle_seats(&bundle, left, wire, sizeof(wire), &size);
        CHECK_EQ(rc, MOTECH_OK);
        if (rc != MOTECH_OK) {
            return;
        }
        const uint64_t sent = bundle.seat_mask;
        CHECK(sent != 0 && (sent & ~left) == 0);
        CHECK_EQ(motech_bundle_decode(wire, size, 900, &got), MOTECH_OK);
        CHECK_EQ(got.seat_mask, sent);
        CHECK(got.count >= MOTECH_SESSION_COMMANDS_MIN);
        for (uint32_t s = 0; s < MOTECH_PEER_SEATS_MAX; s++) {
            if ((sent & (UINT64_C(1) << s)) != 0) {
                check_seat(&whole, &got, s);
            }
        }
        left &= ~sent;
        payloads++;
    }
    CHECK_EQ(payloads, 4u);
    size_t size = 0;
    CHECK_EQ(motech_bundle_seats(&bundle, 1u, wire, 20, &size), MOTECH_ERR_FULL);
}

static void test_bundle_refuses_input(void) {
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES];
    size_t size = 0;
    MoTechBundle bundle = make_bundle(0x01u, 0, 100);
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    bundle = make_bundle(0x01u, 2, 0);
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    bundle = make_bundle(0x01u, 1, 100);
    bundle.seats[0].view.fraction = MOTECH_TICK_FRACTIONS;
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    bundle = make_bundle(0x01u, 1, 100);
    bundle.seats[0].cmds[0].flags = 0x80u;
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
}

static void test_bundle_refuses_payload(void) {
    MoTechBundle bundle = make_bundle(0x03u, 3, 100);
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES] = {0};
    size_t size = 0;
    MoTechBundle got = {.ack = 99};
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_OK);
    for (size_t cut = 0; cut < size; cut++) {
        CHECK_EQ(motech_bundle_decode(wire, cut, 100, &got), MOTECH_ERR_FORMAT);
    }
    CHECK_EQ(motech_bundle_decode(wire, size + 1u, 100, &got), MOTECH_ERR_FORMAT);
    size_t mask_high = BUNDLE_HEADER_BYTES + SEAT_HEADER_BYTES + 1u;
    wire[mask_high] |= 0x40u;
    CHECK_EQ(motech_bundle_decode(wire, size, 100, &got), MOTECH_ERR_FORMAT);
    wire[mask_high] ^= 0x40u;
    wire[0] = MOTECH_WIRE_COMMAND_SET;
    CHECK_EQ(motech_bundle_decode(wire, size, 100, &got), MOTECH_ERR_FORMAT);
    CHECK_EQ(got.ack, 99u);
}

static void test_repeats(void) {
    CHECK_EQ(motech_bundle_repeats(3, 0.03f), 4u);
    CHECK_EQ(motech_bundle_repeats(3, 0.01f), 3u);
    CHECK_EQ(motech_bundle_repeats(3, 0.0f), 2u);
    CHECK_EQ(motech_bundle_repeats(2, 0.0f), 2u);
    CHECK_EQ(motech_bundle_repeats(8, 0.5f), 8u);
    CHECK_EQ(motech_bundle_repeats(0, 0.0f), 2u);
    CHECK_EQ(motech_bundle_repeats(20, 0.01f), 8u);
}

static void test_command_set(void) {
    MoTechCommandSet set = {.tick = WRAP + 5u, .mask = (UINT64_C(1) << 63) | 0x5u};
    for (uint32_t id = 0; id < MOTECH_PARTICIPANT_MAX; id++) {
        if ((set.mask & (UINT64_C(1) << id)) != 0) {
            set.cmds[id] = make_cmd(id);
            set.cmds[id].tick = (uint32_t)set.tick;
        }
    }
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES] = {0};
    size_t size = 0;
    MoTechCommandSet got = {0};
    CHECK_EQ(motech_command_set_encode(&set, wire, sizeof(wire), &size), MOTECH_OK);
    CHECK_EQ(motech_command_set_decode(wire, size, &got), MOTECH_OK);
    CHECK_EQ(got.tick, set.tick);
    CHECK_EQ(got.mask, set.mask);
    CHECK(memcmp(got.cmds, set.cmds, sizeof(set.cmds)) == 0);
    for (size_t cut = 0; cut < size; cut++) {
        CHECK_EQ(motech_command_set_decode(wire, cut, &got), MOTECH_ERR_FORMAT);
    }
    CHECK_EQ(motech_command_set_decode(wire, size + 1u, &got), MOTECH_ERR_FORMAT);
    wire[SET_HEADER_BYTES + 1u] |= 0x80u;
    CHECK_EQ(motech_command_set_decode(wire, size, &got), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_command_set_encode(&set, wire, SET_HEADER_BYTES, &size), MOTECH_ERR_FULL);
}

static void test_store(void) {
    MoTechCommandStore *store = motech_command_store_create();
    CHECK(store != nullptr);
    if (store == nullptr) {
        return;
    }
    MoTechStoredCommand first = {.cmd = make_cmd(2), .has_view = true};
    MoTechStoredCommand other = {.cmd = make_cmd(3)};
    CHECK(motech_command_store_find(store, 5, 10) == nullptr);
    CHECK_EQ(motech_command_store_put(store, 5, 10, &first), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, 5, 10, &first), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, 5, 10, &other), MOTECH_ERR_EXISTS);
    const MoTechStoredCommand *found = motech_command_store_find(store, 5, 10);
    CHECK(found != nullptr && found->has_view && found->cmd.buttons == first.cmd.buttons);
    CHECK(motech_command_store_find(store, 6, 10) == nullptr);
    CHECK_EQ(motech_command_store_put(store, 5, 10 + 256, &other), MOTECH_OK);
    CHECK(motech_command_store_find(store, 5, 10) == nullptr);
    CHECK_EQ(motech_command_store_put(store, 5, 10, &first), MOTECH_ERR_READONLY);
    CHECK_EQ(motech_command_store_put(store, 5, 11, &first), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, 6, 10, &first), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, MOTECH_PARTICIPANT_MAX, 1, &first),
             MOTECH_ERR_INVALID);
    motech_command_store_destroy(store);
}

/* Forgetting drops the ticks from a point on and frees their places for new commands. */
static void test_store_forget(void) {
    MoTechCommandStore *store = motech_command_store_create();
    CHECK(store != nullptr);
    if (store == nullptr) {
        return;
    }
    MoTechStoredCommand first = {.cmd = make_cmd(2)};
    MoTechStoredCommand other = {.cmd = make_cmd(3)};
    for (uint64_t tick = WRAP - 2; tick < WRAP + 2; tick++) {
        CHECK_EQ(motech_command_store_put(store, 0, tick, &first), MOTECH_OK);
    }
    CHECK_EQ(motech_command_store_put(store, 1, WRAP, &first), MOTECH_OK);
    motech_command_store_forget(store, 0, WRAP);
    motech_command_store_forget(store, MOTECH_PARTICIPANT_MAX, 0);
    CHECK(motech_command_store_find(store, 0, WRAP - 1) != nullptr);
    CHECK(motech_command_store_find(store, 0, WRAP) == nullptr);
    CHECK(motech_command_store_find(store, 1, WRAP) != nullptr);
    CHECK_EQ(motech_command_store_put(store, 0, WRAP + 1, &other), MOTECH_OK);
    motech_command_store_destroy(store);
}

/* Null arguments, counts past the limit and a loss that is not a number. */
static void test_hostile(void) {
    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES] = {MOTECH_WIRE_BUNDLE};
    size_t size = 0;
    MoTechBundle bundle = make_bundle(0x01u, 1, 100);
    MoTechCommandSet set = {0};
    CHECK_EQ(motech_bundle_encode(nullptr, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_bundle_encode(&bundle, nullptr, sizeof(wire), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_bundle_decode(nullptr, 1, 0, &bundle), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_bundle_decode(wire, 1, 0, nullptr), MOTECH_ERR_INVALID);
    bundle.count = UINT32_MAX;
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    bundle.count = MOTECH_SESSION_COMMANDS_MAX + 1u;
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_set_encode(nullptr, wire, sizeof(wire), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_set_encode(&set, nullptr, sizeof(wire), &size), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_set_encode(&set, wire, sizeof(wire), nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_set_decode(nullptr, 1, &set), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_set_decode(wire, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(size, 0u);
    CHECK_EQ(motech_bundle_repeats(3, NAN), 3u);
    CHECK_EQ(motech_bundle_repeats(3, INFINITY), 4u);
    CHECK_EQ(motech_bundle_repeats(3, -INFINITY), 2u);
    CHECK_EQ(motech_bundle_repeats(UINT32_MAX, 1.0f), MOTECH_SESSION_COMMANDS_MAX);

    MoTechCommandStore *store = motech_command_store_create();
    CHECK(store != nullptr);
    if (store == nullptr) {
        return;
    }
    MoTechStoredCommand command = {.cmd = make_cmd(1)};
    CHECK_EQ(motech_command_store_put(nullptr, 0, 1, &command), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_store_put(store, 0, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_command_store_put(store, 0, UINT64_MAX, &command), MOTECH_OK);
    CHECK(motech_command_store_find(store, 0, UINT64_MAX) != nullptr);
    CHECK(motech_command_store_find(store, MOTECH_PARTICIPANT_MAX, UINT64_MAX) == nullptr);
    CHECK(motech_command_store_find(nullptr, 0, 0) == nullptr);
    motech_command_store_forget(nullptr, 0, 0);
    motech_command_store_destroy(store);
    motech_command_store_destroy(nullptr);
}

/* A far command that was forgotten no longer pushes the near ticks out of the store. */
static void test_store_forget_far_tick(void) {
    MoTechCommandStore *store = motech_command_store_create();
    CHECK(store != nullptr);
    if (store == nullptr) {
        return;
    }
    MoTechStoredCommand command = {.cmd = make_cmd(2)};
    CHECK_EQ(motech_command_store_put(store, 0, 5, &command), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, 0, WRAP, &command), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, 0, 6, &command), MOTECH_ERR_READONLY);
    motech_command_store_forget(store, 0, 6);
    CHECK(motech_command_store_find(store, 0, 5) != nullptr);
    CHECK_EQ(motech_command_store_put(store, 0, 6, &command), MOTECH_OK);
    motech_command_store_forget(store, 0, 0);
    CHECK_EQ(motech_command_store_put(store, 0, 0, &command), MOTECH_OK);
    motech_command_store_destroy(store);
}

/* The last ticks cross the wire whole, and a bundle reaching before tick 0 is refused. */
static void test_tick_limits(void) {
    MoTechBundle bundle = make_bundle(0x01u, 3, UINT64_MAX);
    check_round_trip(&bundle, UINT64_MAX - 3u);
    check_round_trip(&bundle, UINT64_MAX);

    uint8_t wire[MOTECH_NET_MAX_PAYLOAD_BYTES] = {0};
    size_t size = 0;
    bundle = make_bundle(0x01u, 3, 100);
    CHECK_EQ(motech_bundle_encode(&bundle, wire, sizeof(wire), &size), MOTECH_OK);
    memset(wire + 3, 0, 4); /* the newest tick follows kind, mask and count */
    wire[3] = 1;
    MoTechBundle got = {0};
    CHECK_EQ(motech_bundle_decode(wire, size, 0, &got), MOTECH_ERR_FORMAT);

    MoTechCommandSet set = {.tick = UINT64_MAX, .mask = 1};
    set.cmds[0] = make_cmd(1);
    set.cmds[0].tick = UINT32_MAX;
    MoTechCommandSet back = {0};
    CHECK_EQ(motech_command_set_encode(&set, wire, sizeof(wire), &size), MOTECH_OK);
    CHECK_EQ(motech_command_set_decode(wire, size, &back), MOTECH_OK);
    CHECK_EQ(back.tick, UINT64_MAX);
    CHECK_EQ(back.cmds[0].tick, UINT32_MAX);

    MoTechCommandStore *store = motech_command_store_create();
    CHECK(store != nullptr);
    if (store == nullptr) {
        return;
    }
    MoTechStoredCommand command = {.cmd = make_cmd(2)};
    CHECK_EQ(motech_command_store_put(store, 0, UINT64_MAX - 1u, &command), MOTECH_OK);
    CHECK_EQ(motech_command_store_put(store, 0, UINT64_MAX, &command), MOTECH_OK);
    motech_command_store_forget(store, 0, UINT64_MAX);
    CHECK(motech_command_store_find(store, 0, UINT64_MAX) == nullptr);
    CHECK(motech_command_store_find(store, 0, UINT64_MAX - 1u) != nullptr);
    motech_command_store_destroy(store);
}

/* Odd rates such as 1, 37 and 984 Hz match however the fraction is written, and only themselves. */
static void test_odd_rates(void) {
    static const uint64_t hz[] = {1, 37, 984};
    constexpr uint64_t second_ns = UINT64_C(1000000000);
    uint8_t digests[3][MOTECH_SESSION_DIGEST_BYTES];
    for (size_t i = 0; i < 3; i++) {
        MoTechMatchRules rules = {.tick_rate = {hz[i], second_ns}};
        motech_match_digest(&rules, nullptr, digests[i]);
        rules.tick_rate = (MoTechTickRate){hz[i] * 3u, second_ns * 3u};
        uint8_t scaled[MOTECH_SESSION_DIGEST_BYTES];
        motech_match_digest(&rules, nullptr, scaled);
        CHECK(memcmp(scaled, digests[i], sizeof(scaled)) == 0);
    }
    CHECK(memcmp(digests[0], digests[1], sizeof(digests[0])) != 0);
    CHECK(memcmp(digests[1], digests[2], sizeof(digests[0])) != 0);
}

int main(void) {
    test_begin();
    test_tick_limits();
    test_odd_rates();
    test_store_forget();
    test_store_forget_far_tick();
    test_bundle_round_trip();
    test_bundle_lowers_count();
    test_bundle_splits_seats();
    test_bundle_refuses_input();
    test_bundle_refuses_payload();
    test_repeats();
    test_command_set();
    test_store();
    test_hostile();
    return test_finish();
}
