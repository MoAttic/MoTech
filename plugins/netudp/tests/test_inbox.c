/*
 * The reliable receiver without memory for a chunk. The peer stays, the chunk is not confirmed, and
 * no later message passes it. The reliable channel in this test is built with calloc renamed to
 * test_inbox_calloc, so a chosen allocation can fail. The sender side is checked here too.
 */
#undef calloc

#include <stdlib.h>

#include "check.h"
#include "internal.h"

static constexpr uint32_t LOSS_EVERY = 5;
static constexpr uint32_t FIRST = UINT32_MAX - 10; /* the sequence numbers wrap during the run */

void *test_inbox_calloc(size_t count, size_t size);

static bool g_fail;

void *test_inbox_calloc(size_t count, size_t size) {
    if (g_fail) {
        g_fail = false;
        return nullptr;
    }
    return calloc(count, size);
}

/* Stores message `number` as one chunk. */
static void arrive(NetudpPeer *peer, uint32_t number) {
    uint8_t body[sizeof(number)];
    memcpy(body, &number, sizeof(number));
    const NetudpFrame frame = {.kind = NETUDP_FRAME_RELIABLE,
                               .flags = NETUDP_FLAG_LAST,
                               .value = FIRST + number,
                               .body = {body, sizeof(body)}};
    CHECK(motech_netudp_inbox_store(peer, &frame));
}

/* Hands out every whole message and checks that each is the next in order. */
static void take(MoTechNetUdp *net, NetudpPeer *peer, uint32_t *next) {
    MoTechNetEvent event = {0};
    net->ready = peer;
    while (motech_netudp_inbox_pop(net, &event) == 1) {
        uint32_t number = 0;
        CHECK(event.size == sizeof(number));
        memcpy(&number, event.data, sizeof(number));
        CHECK(number == *next);
        (*next)++;
    }
}

/* One second of a message each tick. Some find no memory, and the next one arrives before them. */
static void check_rate(uint32_t hz) {
    MoTechNetUdp *net = nullptr;
    CHECK(motech_netudp_create(&net) == MOTECH_OK);
    if (net == nullptr) {
        return;
    }
    static NetudpPeer peer;
    peer = (NetudpPeer){.id = 1, .inbox = {.base = FIRST, .edge = FIRST}};
    uint32_t next = 0;
    for (uint32_t tick = 0; tick < hz; tick++) {
        if (tick % LOSS_EVERY != 0) {
            arrive(&peer, tick);
            take(net, &peer, &next);
            continue;
        }
        g_fail = true;
        arrive(&peer, tick);
        CHECK(!g_fail);
        CHECK(peer.inbox.edge == FIRST + tick);
        CHECK(peer.inbox.ack_due);
        arrive(&peer, tick + 1);
        take(net, &peer, &next);
        CHECK(next == tick);
        arrive(&peer, tick); /* sent again */
        take(net, &peer, &next);
        CHECK(next == tick + 2);
    }
    CHECK(next >= hz);
    motech_netudp_chunks_free(&peer);
    motech_netudp_destroy(net);
}

/* Acknowledges across the wrap, with a gap, with an old ACK and with malformed ones. */
static void check_ack_wrap(void) {
    static NetudpPeer peer;
    peer = (NetudpPeer){
        .id = 1,
        .outbox = {.next_sequence = UINT32_MAX - 3, .window = 32.0, .threshold = 32.0},
    };
    for (uint32_t i = 0; i < 8; i++) {
        CHECK(motech_netudp_outbox_push(&peer, (NetudpSpan){nullptr, 0}, 0) == MOTECH_OK);
    }
    for (NetudpChunk *c = peer.outbox.head; c != nullptr; c = c->next) {
        c->sends = 1;
    }
    uint8_t map[NETUDP_ACK_BYTES] = {0};
    const NetudpSpan whole = {map, sizeof(map)};
    CHECK(!motech_netudp_outbox_ack(&peer, peer.outbox.next_sequence + 1, whole, 0));
    CHECK(!motech_netudp_outbox_ack(&peer, 0, (NetudpSpan){map, sizeof(map) - 1}, 0));
    CHECK(peer.outbox.count == 8);
    map[0] = 2; /* chunk 1 is missing and chunk 2 arrived */
    CHECK(motech_netudp_outbox_ack(&peer, 1, whole, 0));
    CHECK(peer.outbox.count == 3 && peer.outbox.head->sequence == 1);
    CHECK(!peer.outbox.head->acked && peer.outbox.head->next->acked);
    map[0] = 0;
    CHECK(motech_netudp_outbox_ack(&peer, UINT32_MAX - 2, whole, 0));
    CHECK(peer.outbox.count == 3);
    CHECK(motech_netudp_outbox_ack(&peer, peer.outbox.next_sequence, whole, 0));
    CHECK(peer.outbox.count == 0 && peer.outbox.head == nullptr && peer.outbox.tail == nullptr);
}

/* A full queue and a message without memory change nothing, and the end of a peer still fits. */
static void check_full_outbox(void) {
    static NetudpPeer peer;
    static const uint8_t two_chunks[MOTECH_NET_MAX_PAYLOAD_BYTES + 1];
    const NetudpSpan message = {two_chunks, sizeof(two_chunks)};
    const NetudpSpan empty = {nullptr, 0};
    peer = (NetudpPeer){.id = 1};
    g_fail = true;
    CHECK(motech_netudp_outbox_push(&peer, message, 0) == MOTECH_ERR_NOMEM);
    CHECK(peer.outbox.count == 0 && peer.outbox.head == nullptr && peer.outbox.next_sequence == 0);
    uint32_t taken = 0;
    while (taken < NETUDP_OUTBOX_CHUNKS - 1 &&
           motech_netudp_outbox_push(&peer, empty, 0) == MOTECH_OK) {
        taken++;
    }
    CHECK(taken == NETUDP_OUTBOX_CHUNKS - 1);
    CHECK(motech_netudp_outbox_push(&peer, message, 0) == MOTECH_ERR_FULL);
    CHECK(motech_netudp_outbox_push(&peer, empty, 0) == MOTECH_OK);
    CHECK(motech_netudp_outbox_push(&peer, empty, 0) == MOTECH_ERR_FULL);
    CHECK(peer.outbox.count == NETUDP_OUTBOX_CHUNKS);
    CHECK(motech_netudp_outbox_push(&peer, empty, NETUDP_FLAG_END) == MOTECH_OK);
    motech_netudp_chunks_free(&peer);
}

int main(void) {
    check_ack_wrap();
    check_full_outbox();
    check_rate(37);
    check_rate(984);
    return finish("test_inbox");
}
