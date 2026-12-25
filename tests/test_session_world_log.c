#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "session/internal.h"

enum {
    MESSAGES_MAX = 80,
    ENTRY_HEAD_BYTES = 9,
    BASELINE_HEAD_BYTES = 13,
    TOTAL_AT = 5,
    OFFSET_AT = 9,
    KIND = 7,
    BOTH_PEERS = 6, /* bits 1 and 2 */
    FILL = 0x5a
};

static constexpr uint32_t LATE_PEER = 2;

/** One payload that the fake sink took. */
typedef struct Message {
    uint32_t peer;
    uint32_t channel;
    size_t size;
    uint8_t *data;
} Message;

/** The fake sink: it keeps every payload and can refuse one peer. */
typedef struct Wire {
    uint32_t count;
    uint32_t refused_peer; /* 0 refuses none */
    Message messages[MESSAGES_MAX];
} Wire;

/** A world that is the bytes of all applied entries. */
typedef struct World {
    uint8_t *bytes;
    size_t size;
    uint32_t loads;
    uint32_t kind;
} World;

static uint8_t g_host_bytes[MOTECH_LOG_BASELINE_MAX_BYTES];
static uint8_t g_client_bytes[MOTECH_LOG_BASELINE_MAX_BYTES];
static uint8_t g_entry[MOTECH_LOG_ENTRY_MAX_BYTES + 1];

/** Keeps a copy of one payload. */
static int wire_send(void *self, uint32_t peer, uint32_t channel, const void *data, size_t size) {
    Wire *wire = self;
    if (peer == wire->refused_peer || wire->count == MESSAGES_MAX) {
        return MOTECH_ERR_FULL;
    }
    Message *message = &wire->messages[wire->count];
    message->data = malloc(size);
    if (message->data == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    memcpy(message->data, data, size);
    message->peer = peer;
    message->channel = channel;
    message->size = size;
    wire->count++;
    return MOTECH_OK;
}

/** Frees the kept payloads. */
static void wire_clear(Wire *wire) {
    for (uint32_t i = 0; i < wire->count; i++) {
        free(wire->messages[i].data);
    }
    wire->count = 0;
}

/** Appends the data of one entry to the world. */
static int world_apply(void *self, uint32_t kind, const void *data, size_t size) {
    World *world = self;
    if (size > 0) {
        memcpy(world->bytes + world->size, data, size);
    }
    world->size += size;
    world->kind = kind;
    return MOTECH_OK;
}

/** Writes the whole world as the baseline. */
static int world_save(void *self, void *data, size_t capacity, size_t *size) {
    const World *world = self;
    if (world->size > capacity) {
        return MOTECH_ERR_FULL;
    }
    memcpy(data, world->bytes, world->size);
    *size = world->size;
    return MOTECH_OK;
}

/** Replaces the world with a baseline. */
static int world_load(void *self, const void *data, size_t size) {
    World *world = self;
    memcpy(world->bytes, data, size);
    world->size = size;
    world->loads++;
    return MOTECH_OK;
}

/** The replication table over one world. */
static MoTechReplicationOps world_ops(World *world) {
    return (MoTechReplicationOps){.table = MOTECH_TABLE_HEADER(MoTechReplicationOps),
                                  .self = world,
                                  .log_apply = world_apply,
                                  .baseline_save = world_save,
                                  .baseline_load = world_load};
}

/** A host and a client log that share one fake wire. */
typedef struct Pair {
    Wire wire;
    World host_world;
    World client_world;
    MoTechReplicationOps host_ops;
    MoTechReplicationOps client_ops;
    MoTechWorldLog *host;
    MoTechWorldLog *client;
} Pair;

/** Builds both logs over empty worlds. */
static bool pair_open(Pair *pair) {
    *pair =
        (Pair){.host_world = {.bytes = g_host_bytes}, .client_world = {.bytes = g_client_bytes}};
    pair->host_ops = world_ops(&pair->host_world);
    pair->client_ops = world_ops(&pair->client_world);
    MoTechWireSink sink = {.self = &pair->wire, .send = wire_send};
    pair->host = motech_world_log_create(&pair->host_ops, sink);
    pair->client = motech_world_log_create(&pair->client_ops, sink);
    CHECK(pair->host != nullptr && pair->client != nullptr);
    return pair->host != nullptr && pair->client != nullptr;
}

/** Frees both logs and the wire. */
static void pair_close(Pair *pair) {
    motech_world_log_destroy(pair->host);
    motech_world_log_destroy(pair->client);
    wire_clear(&pair->wire);
}

/** Applies a text on the host and appends it to the log. */
static int host_append(Pair *pair, uint32_t peer_mask, const char *text) {
    size_t size = strlen(text);
    CHECK_EQ(world_apply(&pair->host_world, KIND, text, size), MOTECH_OK);
    return motech_world_log_append(pair->host, peer_mask, KIND, text, size);
}

/** Gives the client one kept payload. */
static int deliver(Pair *pair, uint32_t index) {
    const Message *message = &pair->wire.messages[index];
    return motech_world_log_receive(pair->client, message->data, message->size);
}

/** An empty log still sends one chunk, which completes the join. */
static void test_empty_log(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    CHECK_EQ(pair.wire.count, 1u);
    CHECK_EQ(pair.wire.messages[0].size, (size_t)BASELINE_HEAD_BYTES);
    CHECK_EQ(pair.wire.messages[0].peer, 1u);
    CHECK_EQ(pair.wire.messages[0].channel, (uint32_t)MOTECH_NET_RELIABLE);
    CHECK_EQ(deliver(&pair, 0), 1);
    CHECK_EQ(pair.client_world.loads, 1u);
    CHECK_EQ(pair.client_world.size, 0u);
    CHECK_EQ(motech_world_log_newest(pair.client), 0u);
    pair_close(&pair);
}

/** The largest baseline arrives in full chunks and loads once. */
static void test_largest_baseline(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    memset(g_host_bytes, FILL, sizeof(g_host_bytes));
    g_host_bytes[MOTECH_BASELINE_CHUNK_BYTES] = 1;
    g_host_bytes[sizeof(g_host_bytes) - 1] = 2;
    pair.host_world.size = sizeof(g_host_bytes);
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    uint32_t chunks = (MOTECH_LOG_BASELINE_MAX_BYTES + MOTECH_BASELINE_CHUNK_BYTES - 1) /
                      MOTECH_BASELINE_CHUNK_BYTES;
    CHECK_EQ(pair.wire.count, chunks);
    for (uint32_t i = 0; i + 1 < pair.wire.count; i++) {
        CHECK_EQ(deliver(&pair, i), 0);
    }
    CHECK_EQ(deliver(&pair, pair.wire.count - 1), 1);
    CHECK_EQ(pair.client_world.loads, 1u);
    CHECK_EQ(pair.client_world.size, sizeof(g_host_bytes));
    CHECK(memcmp(g_client_bytes, g_host_bytes, sizeof(g_host_bytes)) == 0);
    pair_close(&pair);
}

/** A baseline above the maximum is refused and nothing is sent. */
static void test_baseline_above_maximum(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    pair.host_world.size = sizeof(g_host_bytes) + 1;
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_ERR_FULL);
    CHECK_EQ(pair.wire.count, 0u);
    pair_close(&pair);
}

/** A peer that joins between two entries gets the first in its baseline and then the second. */
static void test_late_join(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    CHECK_EQ(host_append(&pair, 0, "first"), MOTECH_OK);
    CHECK_EQ(pair.wire.count, 0u);
    CHECK_EQ(motech_world_log_welcome(pair.host, LATE_PEER), MOTECH_OK);
    CHECK_EQ(host_append(&pair, 1u << LATE_PEER, "second"), MOTECH_OK);
    CHECK_EQ(pair.wire.count, 2u);
    CHECK_EQ(pair.wire.messages[1].peer, (uint32_t)LATE_PEER);
    CHECK_EQ(deliver(&pair, 0), 1);
    CHECK_EQ(motech_world_log_newest(pair.client), 1u);
    CHECK_EQ(deliver(&pair, 1), 0);
    CHECK_EQ(motech_world_log_newest(pair.client), 2u);
    CHECK_EQ(motech_world_log_newest(pair.host), 2u);
    CHECK_EQ(pair.client_world.kind, (uint32_t)KIND);
    CHECK_EQ(pair.client_world.size, pair.host_world.size);
    CHECK(memcmp(g_client_bytes, g_host_bytes, pair.host_world.size) == 0);
    pair_close(&pair);
}

/** An oversize entry takes no number and sends nothing. The largest one passes. */
static void test_entry_sizes(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    CHECK_EQ(motech_world_log_append(pair.host, BOTH_PEERS, KIND, g_entry, sizeof(g_entry)),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_log_append(pair.host, BOTH_PEERS, KIND, nullptr, 1), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_log_newest(pair.host), 0u);
    CHECK_EQ(pair.wire.count, 0u);
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    CHECK_EQ(motech_world_log_append(pair.host, 1u << 1, KIND, g_entry, MOTECH_LOG_ENTRY_MAX_BYTES),
             MOTECH_OK);
    CHECK_EQ(deliver(&pair, 0), 1);
    CHECK_EQ(deliver(&pair, 1), 0);
    CHECK_EQ(pair.client_world.size, (size_t)MOTECH_LOG_ENTRY_MAX_BYTES);
    pair_close(&pair);
}

/** A refused peer is reported, and the other peer still gets the entry. */
static void test_refused_peer(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    pair.wire.refused_peer = 1;
    CHECK_EQ(host_append(&pair, BOTH_PEERS, "x"), MOTECH_ERR_FULL);
    CHECK_EQ(pair.wire.count, 1u);
    CHECK_EQ(pair.wire.messages[0].peer, (uint32_t)LATE_PEER);
    pair_close(&pair);
}

/** An entry before the baseline, a repeat, a gap and a cut payload are refused. */
static void test_entry_order(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    CHECK_EQ(host_append(&pair, 1u << 1, "a"), MOTECH_OK);
    CHECK_EQ(host_append(&pair, 1u << 1, "b"), MOTECH_OK);
    CHECK_EQ(deliver(&pair, 1), MOTECH_ERR_FORMAT); /* before the baseline */
    CHECK_EQ(deliver(&pair, 0), 1);
    CHECK_EQ(deliver(&pair, 0), MOTECH_ERR_FORMAT); /* baseline again */
    CHECK_EQ(deliver(&pair, 2), MOTECH_ERR_FORMAT); /* gap */
    CHECK_EQ(deliver(&pair, 1), 0);
    CHECK_EQ(deliver(&pair, 1), MOTECH_ERR_FORMAT); /* repeat */
    const Message *next = &pair.wire.messages[2];
    CHECK_EQ(motech_world_log_receive(pair.client, next->data, ENTRY_HEAD_BYTES - 1),
             MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_world_log_receive(pair.client, next->data, 0), MOTECH_ERR_FORMAT);
    next->data[0] = MOTECH_WIRE_HASH;
    CHECK_EQ(deliver(&pair, 2), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_world_log_newest(pair.client), 1u);
    CHECK_EQ(pair.client_world.size, 1u);
    pair_close(&pair);
}

/** A chunk out of order, a repeated chunk, a changed total and a wrong length are refused. */
static void test_chunk_order(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    pair.host_world.size = (size_t)MOTECH_BASELINE_CHUNK_BYTES * 2;
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    CHECK_EQ(pair.wire.count, 2u);
    CHECK_EQ(deliver(&pair, 1), MOTECH_ERR_FORMAT); /* starts past offset 0 */
    CHECK_EQ(deliver(&pair, 0), 0);
    CHECK_EQ(deliver(&pair, 0), MOTECH_ERR_FORMAT); /* repeat */
    Message *last = &pair.wire.messages[1];
    CHECK_EQ(motech_world_log_receive(pair.client, last->data, last->size - 1), MOTECH_ERR_FORMAT);
    last->data[TOTAL_AT] ^= 1;
    CHECK_EQ(deliver(&pair, 1), MOTECH_ERR_FORMAT);
    last->data[TOTAL_AT] ^= 1;
    last->data[OFFSET_AT] ^= 1;
    CHECK_EQ(deliver(&pair, 1), MOTECH_ERR_FORMAT);
    last->data[OFFSET_AT] ^= 1;
    CHECK_EQ(pair.client_world.loads, 0u);
    CHECK_EQ(deliver(&pair, 1), 1);
    CHECK_EQ(pair.client_world.loads, 1u);
    pair_close(&pair);
}

/** A huge size or total is refused before a byte is copied, and a null log is ignored. */
static void test_hostile_sizes(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    CHECK_EQ(motech_world_log_append(pair.host, BOTH_PEERS, KIND, g_entry, SIZE_MAX),
             MOTECH_ERR_INVALID);
    CHECK_EQ(motech_world_log_newest(pair.host), 0u);
    uint8_t chunk[BASELINE_HEAD_BYTES] = {MOTECH_WIRE_BASELINE};
    memset(chunk + TOTAL_AT, UINT8_MAX, OFFSET_AT - TOTAL_AT);
    CHECK_EQ(motech_world_log_receive(pair.client, chunk, sizeof(chunk)), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_world_log_receive(pair.client, chunk, BASELINE_HEAD_BYTES - 1),
             MOTECH_ERR_FORMAT);
    CHECK_EQ(pair.client_world.loads, 0u);
    /* the refused total left no trace, so a good baseline still loads */
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    CHECK_EQ(deliver(&pair, 0), 1);
    pair_close(&pair);
    motech_world_log_destroy(nullptr);
}

/** A later chunk that covers other entries and an empty baseline with a byte are refused. */
static void test_chunk_mismatch(void) {
    Pair pair;
    if (!pair_open(&pair)) {
        return;
    }
    pair.host_world.size = (size_t)MOTECH_BASELINE_CHUNK_BYTES + 1;
    CHECK_EQ(motech_world_log_welcome(pair.host, 1), MOTECH_OK);
    CHECK_EQ(deliver(&pair, 0), 0);
    pair.wire.messages[1].data[1] ^= 1; /* the covered number follows the kind byte */
    CHECK_EQ(deliver(&pair, 1), MOTECH_ERR_FORMAT);
    CHECK_EQ(pair.client_world.loads, 0u);
    pair_close(&pair);

    if (!pair_open(&pair)) {
        return;
    }
    uint8_t chunk[BASELINE_HEAD_BYTES + 1] = {MOTECH_WIRE_BASELINE};
    CHECK_EQ(motech_world_log_receive(pair.client, chunk, sizeof(chunk)), MOTECH_ERR_FORMAT);
    CHECK_EQ(pair.client_world.loads, 0u);
    pair_close(&pair);
}

int main(void) {
    test_begin();
    test_chunk_mismatch();
    test_empty_log();
    test_largest_baseline();
    test_baseline_above_maximum();
    test_late_join();
    test_entry_sizes();
    test_refused_peer();
    test_entry_order();
    test_chunk_order();
    test_hostile_sizes();
    return test_finish();
}
