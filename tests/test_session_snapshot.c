#include "check.h"
#include "session/internal.h"

enum {
    SLOTS = 40,
    PAYLOAD = MOTECH_NET_MAX_PAYLOAD_BYTES,
    OWNER_BYTES = 8,
    OWNERS = (1u << 0) | (1u << 3)
};

/** The replicated record of the one test class. */
typedef struct Thing {
    uint32_t health;
    int32_t offset;
    float speed;
    float tilt;
    uint32_t heading;
} Thing;

/** A world of a few entities and one small state per participant. */
typedef struct World {
    bool alive[SLOTS];
    uint8_t generation[SLOTS];
    uint8_t rated[SLOTS];
    Thing things[SLOTS];
    uint8_t owners[MOTECH_PARTICIPANT_MAX][OWNER_BYTES];
} World;

static const MoTechFieldDef FIELDS[] = {
    {.offset = offsetof(Thing, health), .kind = MOTECH_FIELD_UINT, .bits = 7},
    {.offset = offsetof(Thing, offset), .kind = MOTECH_FIELD_SINT, .bits = 12},
    {.offset = offsetof(Thing, speed), .kind = MOTECH_FIELD_FLOAT, .bits = 32},
    {.offset = offsetof(Thing, tilt), .kind = MOTECH_FIELD_RANGE, .bits = 16, .min = -1, .max = 1},
    {.offset = offsetof(Thing, heading), .kind = MOTECH_FIELD_TURN, .bits = 16},
};

static const MoTechEntityClass CLASSES[] = {
    {.fields = FIELDS, .field_count = 5, .state_bytes = sizeof(Thing)}};

static World g_world;

/** Lists the live entities of the world. */
static int world_gather(void *self, MoTechEntityRef *out, uint32_t capacity) {
    World *world = self;
    uint32_t count = 0;
    for (uint32_t id = 0; id < SLOTS && count < capacity; id++) {
        if (world->alive[id]) {
            out[count++] = (MoTechEntityRef){(uint16_t)id, world->generation[id], 0};
        }
    }
    return (int)count;
}

/** Copies one entity record. */
static int world_read(void *self, const MoTechEntityRef *entity, void *state) {
    World *world = self;
    memcpy(state, &world->things[entity->id], sizeof(Thing));
    return MOTECH_OK;
}

/** Returns the rating that the test set for an entity. */
static uint8_t world_priority(void *self, const MoTechEntityRef *entity,
                              MoTechParticipantId viewer) {
    World *world = self;
    (void)viewer;
    return world->rated[entity->id];
}

/** Copies the state of one participant. */
static int world_save(void *self, MoTechParticipantId participant, void *state) {
    World *world = self;
    memcpy(state, world->owners[participant], OWNER_BYTES);
    return MOTECH_OK;
}

static const MoTechReplicationOps OPS = {.table = MOTECH_TABLE_HEADER(MoTechReplicationOps),
                                         .self = &g_world,
                                         .classes = CLASSES,
                                         .class_count = 1,
                                         .gather = world_gather,
                                         .read = world_read,
                                         .priority = world_priority};

static const MoTechSimOps SIM = {.table = MOTECH_TABLE_HEADER(MoTechSimOps),
                                 .self = &g_world,
                                 .participant_state_bytes = OWNER_BYTES,
                                 .participant_save = world_save};

/** One sender, one receiver and the last payload between them. */
typedef struct Link {
    MoTechSnapshotSender *sender;
    MoTechSnapshotReceiver *receiver;
    uint8_t data[PAYLOAD];
    size_t size;
    MoTechSnapshotHead head;
} Link;

/** Fills the world with `count` entities and builds both sides. */
static void link_open(Link *link, uint32_t count) {
    memset(&g_world, 0, sizeof(g_world));
    for (uint32_t id = 0; id < count; id++) {
        g_world.alive[id] = true;
        g_world.rated[id] = 10;
        g_world.things[id] = (Thing){100, -5, 2.5F, 0.5F, 0x12345678U};
    }
    g_world.owners[0][1] = 7;
    g_world.owners[3][7] = 9;
    *link = (Link){.sender = motech_snapshot_sender_create(&OPS, &SIM, 2),
                   .receiver = motech_snapshot_receiver_create(&OPS, &SIM)};
    CHECK(link->sender != nullptr);
    CHECK(link->receiver != nullptr);
}

/** Frees both sides. */
static void link_close(Link *link) {
    motech_snapshot_sender_destroy(link->sender);
    motech_snapshot_receiver_destroy(link->receiver);
}

/** Encodes the snapshot of a tick for peer 1. */
static int emit(Link *link, uint64_t tick, size_t capacity) {
    MoTechSnapshotTarget target = {
        .peer = 1, .log_newest = 4, .owners = OWNERS, .command_margin = -300};
    CHECK_EQ(motech_snapshot_begin(link->sender, tick), MOTECH_OK);
    return motech_snapshot_encode(link->sender, &target, link->data, capacity, &link->size);
}

/** Decodes the last payload. */
static int receive(Link *link) {
    return motech_snapshot_decode(link->receiver, link->data, link->size, &link->head);
}

/** Delivers a tick and confirms it to the sender. */
static void deliver(Link *link, uint64_t tick) {
    CHECK_EQ(emit(link, tick, PAYLOAD), MOTECH_OK);
    CHECK_EQ(receive(link), MOTECH_OK);
    motech_snapshot_ack(link->sender, 1, link->head.sequence, link->head.ack_bits);
}

/** Reads the views at a time and returns their count. */
static int views_at(const Link *link, uint64_t tick, uint32_t fraction, MoTechEntityView *out) {
    MoTechTickTime time = {.tick = tick, .fraction = fraction};
    return motech_snapshot_entities(link->receiver, &time, out, SLOTS);
}

/** Checks every value of a first snapshot. */
static void test_round_trip(void) {
    Link link;
    link_open(&link, 3);
    MoTechEntityView views[SLOTS];
    CHECK_EQ(views_at(&link, 10, 0, views), 0);
    deliver(&link, 10);
    CHECK_EQ(link.head.tick, 10);
    CHECK_EQ(link.head.sequence, 1);
    CHECK_EQ(link.head.log_newest, 4);
    CHECK_EQ(link.head.command_margin, -300);
    CHECK_EQ(views_at(&link, 10, 0, views), 3);
    const Thing *thing = views[2].older;
    CHECK_EQ(views[2].entity.id, 2);
    CHECK_EQ(thing->health, 100);
    CHECK_EQ(thing->offset, -5);
    CHECK_NEAR(thing->speed, 2.5, 0);
    CHECK_NEAR(thing->tilt, 0.5, 0.001);
    CHECK_EQ(thing->heading, 0x12340000U);
    uint8_t state[OWNER_BYTES];
    uint64_t tick = 0;
    CHECK_EQ(motech_snapshot_owner(link.receiver, 3, &tick, state), MOTECH_OK);
    CHECK_EQ(state[7], 9);
    CHECK_EQ(tick, 10);
    CHECK_EQ(motech_snapshot_owner(link.receiver, 1, &tick, state), MOTECH_ERR_NOT_FOUND);
    MoTechTickTime time = {.tick = 10};
    CHECK_EQ(motech_snapshot_entities(link.receiver, &time, views, 2), MOTECH_ERR_FULL);
    link_close(&link);
}

/** Checks that a delta carries only what changed and blends between ticks. */
static void test_delta(void) {
    Link link;
    link_open(&link, 3);
    deliver(&link, 10);
    size_t full = link.size;
    g_world.things[1].health = 1;
    g_world.owners[0][1] = 8;
    deliver(&link, 12);
    CHECK(link.size < full);
    MoTechEntityView views[SLOTS];
    CHECK_EQ(views_at(&link, 11, 0, views), 3);
    CHECK_NEAR(views[1].blend, 0.5, 0);
    CHECK_EQ(((const Thing *)views[1].older)->health, 100);
    CHECK_EQ(((const Thing *)views[1].newer)->health, 1);
    CHECK_EQ(views_at(&link, 3, 0, views), 3);
    CHECK_NEAR(views[1].blend, 0, 0);
    CHECK(views[1].older == views[1].newer);
    CHECK_EQ(views_at(&link, 40, 0, views), 3);
    CHECK_EQ(((const Thing *)views[1].older)->health, 1);
    uint8_t state[OWNER_BYTES];
    uint64_t tick = 0;
    CHECK_EQ(motech_snapshot_owner(link.receiver, 0, &tick, state), MOTECH_OK);
    CHECK_EQ(state[1], 8);
    CHECK_EQ(motech_snapshot_owner(link.receiver, 3, &tick, state), MOTECH_OK);
    CHECK_EQ(state[7], 9);
    link_close(&link);
}

/** Checks loss, the ack bits, an unknown baseline and a forgotten peer. */
static void test_loss(void) {
    Link link;
    link_open(&link, 2);
    deliver(&link, 1);
    CHECK_EQ(emit(&link, 2, PAYLOAD), MOTECH_OK);
    CHECK_EQ(emit(&link, 3, PAYLOAD), MOTECH_OK);
    CHECK_EQ(receive(&link), MOTECH_OK);
    CHECK_EQ(link.head.sequence, 3);
    CHECK_EQ(link.head.ack_bits, 2);
    CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    motech_snapshot_ack(link.sender, 1, 3, 2);
    CHECK_EQ(emit(&link, 4, PAYLOAD), MOTECH_OK);
    MoTechSnapshotReceiver *late = motech_snapshot_receiver_create(&OPS, &SIM);
    CHECK_EQ(motech_snapshot_decode(late, link.data, link.size, &link.head), MOTECH_ERR_NOT_FOUND);
    motech_snapshot_forget(link.sender, 1);
    CHECK_EQ(emit(&link, 5, PAYLOAD), MOTECH_OK);
    CHECK_EQ(motech_snapshot_decode(late, link.data, link.size, &link.head), MOTECH_OK);
    CHECK_EQ(link.head.sequence, 1);
    motech_snapshot_receiver_destroy(late);
    link_close(&link);
}

/** Checks hidden entities, despawns and a reused id. */
static void test_removal(void) {
    Link link;
    link_open(&link, 3);
    deliver(&link, 1);
    g_world.rated[0] = 0;
    g_world.alive[1] = false;
    g_world.generation[2] = 1;
    deliver(&link, 2);
    MoTechEntityView views[SLOTS];
    CHECK_EQ(views_at(&link, 1, 0, views), 3);
    CHECK(views[2].older == views[2].newer);
    CHECK_EQ(views_at(&link, 2, 0, views), 1);
    CHECK_EQ(views[0].entity.id, 2);
    CHECK_EQ(views[0].entity.generation, 1);
    link_close(&link);
}

/** Checks that a small payload still delivers every entity over several snapshots. */
static void test_budget(void) {
    Link link;
    link_open(&link, SLOTS);
    size_t capacity = 128;
    MoTechEntityView views[SLOTS];
    int seen = 0;
    for (uint64_t tick = 1; tick <= 8 && seen < SLOTS; tick++) {
        CHECK_EQ(emit(&link, tick, capacity), MOTECH_OK);
        CHECK(link.size <= capacity);
        CHECK_EQ(receive(&link), MOTECH_OK);
        motech_snapshot_ack(link.sender, 1, link.head.sequence, link.head.ack_bits);
        int count = views_at(&link, tick, 0, views);
        CHECK(count > seen);
        seen = count;
    }
    CHECK_EQ(seen, SLOTS);
    CHECK_EQ(emit(&link, 20, 24), MOTECH_ERR_FULL);
    link_close(&link);
}

/** Checks values that the schema cannot hold and slots that do not exist. */
static void test_refusals(void) {
    Link link;
    link_open(&link, 1);
    g_world.things[0].health = 128;
    CHECK_EQ(motech_snapshot_begin(link.sender, 1), MOTECH_ERR_CONTRACT);
    g_world.things[0].health = 0;
    g_world.things[0].offset = 2048;
    CHECK_EQ(motech_snapshot_begin(link.sender, 1), MOTECH_ERR_CONTRACT);
    g_world.things[0].offset = -2048;
    g_world.things[0].tilt = 1.5F;
    CHECK_EQ(motech_snapshot_begin(link.sender, 1), MOTECH_ERR_CONTRACT);
    MoTechSnapshotTarget target = {.peer = 3};
    CHECK_EQ(motech_snapshot_encode(link.sender, &target, link.data, PAYLOAD, &link.size),
             MOTECH_ERR_INVALID);
    link_close(&link);
}

/** Checks that every cut and a trailing byte are refused without harm. */
static void test_malformed(void) {
    Link link;
    link_open(&link, 2);
    CHECK_EQ(emit(&link, 1, PAYLOAD), MOTECH_OK);
    size_t whole = link.size;
    for (size_t cut = 0; cut < whole; cut++) {
        link.size = cut;
        CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    }
    link.data[whole] = 0;
    link.size = whole + 1;
    CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    link.size = whole;
    link.data[0] = MOTECH_WIRE_HASH;
    CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    link.data[0] = MOTECH_WIRE_SNAPSHOT;
    CHECK_EQ(receive(&link), MOTECH_OK);
    link_close(&link);
}

/** Checks a first snapshot past the 32 bit wrap, about 50 days into a match at 984 Hz. */
static void test_late_join_past_wrap(void) {
    constexpr uint64_t wrap = UINT64_C(1) << 32;
    Link link;
    link_open(&link, 1);
    /* The joiner starts ahead of the host, so the first snapshot lies behind its anchor. */
    motech_snapshot_anchor(link.receiver, wrap + 100);
    deliver(&link, wrap - 3);
    CHECK_EQ(link.head.tick, wrap - 3);
    deliver(&link, wrap + 40);
    CHECK_EQ(link.head.tick, wrap + 40);
    MoTechEntityView views[SLOTS];
    CHECK_EQ(views_at(&link, wrap, 0, views), 1);
    CHECK_EQ(views_at(&link, wrap, MOTECH_TICK_FRACTIONS, views), MOTECH_ERR_INVALID);
    motech_snapshot_anchor(nullptr, 0);
    link_close(&link);
}

/** Checks floats that are not numbers, null arguments and sizes outside their range. */
static void test_hostile(void) {
    static const float wild[] = {NAN, INFINITY, -INFINITY};
    Link link;
    link_open(&link, 1);
    for (size_t i = 0; i < 3; i++) {
        g_world.things[0].tilt = wild[i];
        CHECK_EQ(motech_snapshot_begin(link.sender, 1), MOTECH_ERR_CONTRACT);
    }
    g_world.things[0].tilt = 0;
    CHECK(motech_snapshot_sender_create(&OPS, &SIM, 0) == nullptr);
    CHECK(motech_snapshot_sender_create(&OPS, &SIM, MOTECH_SESSION_PEERS_MAX + 1) == nullptr);
    CHECK(motech_snapshot_sender_create(nullptr, &SIM, 1) == nullptr);
    CHECK(motech_snapshot_receiver_create(&OPS, nullptr) == nullptr);
    CHECK_EQ(motech_snapshot_begin(nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_snapshot_encode(link.sender, nullptr, link.data, PAYLOAD, &link.size),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_snapshot_decode(link.receiver, nullptr, 0, &link.head), MOTECH_ERR_INVALID);
    motech_snapshot_ack(nullptr, 1, 1, 0);
    motech_snapshot_ack(link.sender, UINT32_MAX, 1, 0);
    motech_snapshot_forget(link.sender, 0);
    deliver(&link, 1);
    MoTechEntityView views[SLOTS];
    const MoTechTickTime time = {.tick = UINT64_MAX};
    CHECK_EQ(motech_snapshot_entities(link.receiver, &time, views, SLOTS), 1);
    CHECK_EQ(motech_snapshot_entities(link.receiver, nullptr, views, SLOTS), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_snapshot_entities(link.receiver, &time, nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_snapshot_entities(link.receiver, &time, nullptr, 0), MOTECH_ERR_FULL);
    uint8_t state[OWNER_BYTES];
    uint64_t tick = 0;
    CHECK_EQ(motech_snapshot_owner(link.receiver, MOTECH_PARTICIPANT_MAX, &tick, state),
             MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(motech_snapshot_owner(link.receiver, 0, nullptr, state), MOTECH_ERR_INVALID);
    link_close(&link);
}

/** Writes a sequence over the one of the last payload, which follows its kind byte. */
static void restamp(Link *link, uint32_t sequence) {
    for (size_t i = 0; i < sizeof(sequence); i++) {
        link->data[1 + i] = (uint8_t)(sequence >> (8 * i));
    }
}

/** Checks the sequence wrap, about 50 days into a match with a snapshot every tick at 984 Hz. */
static void test_sequence_wraps(void) {
    Link link;
    link_open(&link, 1);
    CHECK_EQ(emit(&link, 1, PAYLOAD), MOTECH_OK);
    restamp(&link, UINT32_MAX);
    CHECK_EQ(receive(&link), MOTECH_OK);
    g_world.things[0].health = 1;
    CHECK_EQ(emit(&link, 2, PAYLOAD), MOTECH_OK); /* sequence 2, past the wrap */
    CHECK_EQ(receive(&link), MOTECH_OK);
    CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    restamp(&link, 0);
    CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    restamp(&link, UINT32_MAX);
    CHECK_EQ(receive(&link), MOTECH_ERR_FORMAT);
    MoTechEntityView views[SLOTS];
    CHECK_EQ(views_at(&link, 5, 0, views), 1);
    CHECK_EQ(((const Thing *)views[0].older)->health, 1);
    link_close(&link);
}

/** Checks the last ticks and acks that name snapshots no sender has sent. */
static void test_last_ticks(void) {
    Link link;
    link_open(&link, 1);
    motech_snapshot_anchor(link.receiver, UINT64_MAX - 100);
    deliver(&link, UINT64_MAX - 3);
    CHECK_EQ(link.head.tick, UINT64_MAX - 3);
    motech_snapshot_ack(link.sender, 1, UINT32_MAX, UINT32_MAX);
    motech_snapshot_ack(link.sender, 1, 0, UINT32_MAX);
    g_world.things[0].health = 1;
    deliver(&link, UINT64_MAX);
    CHECK_EQ(link.head.tick, UINT64_MAX);
    MoTechEntityView views[SLOTS];
    CHECK_EQ(views_at(&link, UINT64_MAX - 1, 0, views), 1);
    CHECK_EQ(((const Thing *)views[0].older)->health, 100);
    CHECK_EQ(((const Thing *)views[0].newer)->health, 1);
    CHECK(views[0].blend > 0.0F && views[0].blend < 1.0F);
    link_close(&link);
}

/** Runs the snapshot tests. */
int main(void) {
    test_begin();
    test_sequence_wraps();
    test_last_ticks();
    test_late_join_past_wrap();
    test_round_trip();
    test_delta();
    test_loss();
    test_removal();
    test_budget();
    test_refusals();
    test_malformed();
    test_hostile();
    return test_finish();
}
