#include "ref_net.h"

#include <stdlib.h>
#include <string.h>

constexpr size_t REF_NET_MAX_PEERS = 16;
constexpr size_t REF_NET_QUEUE_CAP = 64;

typedef struct QueuedEvent {
    MoTechNetEventKind kind;
    MoTechNetPeerId peer;
    MoTechNetChannel channel;
    uint64_t tick;
    uint8_t data[MOTECH_NET_MAX_PACKET_BYTES];
    size_t size;
} QueuedEvent;

struct RefNet {
    bool open;
    MoTechNetRole role;
    uint32_t max_peers;
    MoTechNetPeerId next_peer;
    MoTechNetPeerId peers[REF_NET_MAX_PEERS];
    bool active[REF_NET_MAX_PEERS];
    uint32_t peer_count;
    QueuedEvent queue[REF_NET_QUEUE_CAP];
    size_t q_head;
    size_t q_count;
    uint8_t last_payload[MOTECH_NET_MAX_PACKET_BYTES];
    uint64_t bytes_sent;
    uint64_t bytes_received;
};

static bool push_event(RefNet *n, MoTechNetEventKind kind, MoTechNetPeerId peer,
                       MoTechNetChannel ch, uint64_t tick, const void *data, size_t size) {
    if (n->q_count >= REF_NET_QUEUE_CAP || size > MOTECH_NET_MAX_PACKET_BYTES) {
        return false;
    }
    size_t idx = (n->q_head + n->q_count) % REF_NET_QUEUE_CAP;
    QueuedEvent *ev = &n->queue[idx];
    ev->kind = kind;
    ev->peer = peer;
    ev->channel = ch;
    ev->tick = tick;
    ev->size = size;
    if (size > 0 && data) {
        memcpy(ev->data, data, size);
    }
    n->q_count++;
    return true;
}

static bool has_peer(const RefNet *n, MoTechNetPeerId peer) {
    for (size_t i = 0; i < REF_NET_MAX_PEERS; i++) {
        if (n->active[i] && n->peers[i] == peer) {
            return true;
        }
    }
    return false;
}

static int net_open(void *self, const MoTechNetConfig *cfg) {
    RefNet *n = (RefNet *)self;
    if (!n || !cfg || cfg->role == MOTECH_NET_NONE || cfg->max_peers == 0 ||
        cfg->max_peers > REF_NET_MAX_PEERS) {
        return MOTECH_ERR_INVALID;
    }
    memset(n, 0, sizeof(*n));
    n->open = true;
    n->role = cfg->role;
    n->max_peers = cfg->max_peers;
    n->next_peer = 2;
    return MOTECH_OK;
}

static void net_close(void *self) {
    RefNet *n = (RefNet *)self;
    if (!n) {
        return;
    }
    memset(n, 0, sizeof(*n));
}

static MoTechNetPeerId net_connect(void *self, const char *address, uint16_t port) {
    RefNet *n = (RefNet *)self;
    (void)port;
    if (!n || !n->open || !address || !*address || n->peer_count >= n->max_peers) {
        return 0;
    }
    for (size_t i = 0; i < REF_NET_MAX_PEERS; i++) {
        if (!n->active[i]) {
            MoTechNetPeerId id = n->next_peer++;
            n->active[i] = true;
            n->peers[i] = id;
            n->peer_count++;
            (void)push_event(n, MOTECH_NET_EVENT_CONNECT, id, MOTECH_NET_RELIABLE, 0, nullptr, 0);
            return id;
        }
    }
    return 0;
}

static int net_disconnect(void *self, MoTechNetPeerId peer) {
    RefNet *n = (RefNet *)self;
    if (!n || !n->open || peer == 0) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < REF_NET_MAX_PEERS; i++) {
        if (n->active[i] && n->peers[i] == peer) {
            n->active[i] = false;
            n->peers[i] = 0;
            n->peer_count--;
            (void)push_event(n, MOTECH_NET_EVENT_DISCONNECT, peer, MOTECH_NET_RELIABLE, 0, nullptr,
                             0);
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_NOT_FOUND;
}

static int net_send(void *self, MoTechNetPeerId peer, MoTechNetChannel channel, uint64_t tick,
                    const void *data, size_t size) {
    RefNet *n = (RefNet *)self;
    if (!n || !n->open || peer == 0 || (size > 0 && !data) || size > MOTECH_NET_MAX_PACKET_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    switch (channel) {
    case MOTECH_NET_UNRELIABLE:
    case MOTECH_NET_RELIABLE:
    case MOTECH_NET_SNAPSHOT:
        break;
    default:
        return MOTECH_ERR_INVALID;
    }
    if (!has_peer(n, peer)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!push_event(n, MOTECH_NET_EVENT_PACKET, peer, channel, tick, data, size)) {
        return MOTECH_ERR_FULL;
    }
    n->bytes_sent += size;
    return MOTECH_OK;
}

static int net_poll(void *self, MoTechNetEvent *out) {
    RefNet *n = (RefNet *)self;
    if (!n || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (!n->open || n->q_count == 0) {
        return 0;
    }
    const QueuedEvent *ev = &n->queue[n->q_head];
    out->kind = ev->kind;
    out->peer = ev->peer;
    out->channel = ev->channel;
    out->tick = ev->tick;
    out->size = ev->size;
    if (ev->size > 0) {
        memcpy(n->last_payload, ev->data, ev->size);
        out->data = n->last_payload;
        n->bytes_received += ev->size;
    } else {
        out->data = nullptr;
    }
    n->q_head = (n->q_head + 1) % REF_NET_QUEUE_CAP;
    n->q_count--;
    return 1;
}

static int net_stats(void *self, MoTechNetStats *out) {
    const RefNet *n = (const RefNet *)self;
    if (!n || !out) {
        return MOTECH_ERR_INVALID;
    }
    out->rtt_ms = 0.0f;
    out->packet_loss = 0.0f;
    out->bytes_sent = n->bytes_sent;
    out->bytes_received = n->bytes_received;
    out->peer_count = n->peer_count;
    return MOTECH_OK;
}

static MoTechNetPeerId net_local_peer(void *self) {
    const RefNet *n = (const RefNet *)self;
    return (n && n->open) ? 1u : 0u;
}

RefNet *ref_net_create(void) {
    return (RefNet *)calloc(1, sizeof(RefNet));
}

void ref_net_destroy(RefNet *net) {
    free(net);
}

void ref_net_api(RefNet *net, MoTechNetApi *out) {
    out->self = net;
    out->open = net_open;
    out->close = net_close;
    out->connect = net_connect;
    out->disconnect = net_disconnect;
    out->send = net_send;
    out->poll = net_poll;
    out->stats = net_stats;
    out->local_peer = net_local_peer;
}
