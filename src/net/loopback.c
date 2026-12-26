#include "motech/net.h"
#include "motech/rng.h"
#include "window.h"

#include <stdlib.h>
#include <string.h>

/**
 * @module The in process network with seeded faults on a virtual clock. Equal configs and equal
 * calls MUST give equal deliveries.
 */

/*
 * The link: every datagram goes into one queue ordered by its due time on a virtual clock. The
 * network owns both ends, so a reliable message, a join or a disconnect draws the faults and
 * resends of all its chunks when it is sent. It then travels as one queue entry that is never due
 * before the reliable entry sent ahead of it.
 */

constexpr uint32_t LOOP_ENDPOINTS_MAX = 256;
constexpr uint32_t LOOP_PEERS_MAX = 256;
constexpr uint32_t LOOP_WIRE_MAX = 8192;    /* entries in flight on the whole network */
constexpr uint32_t LOOP_INBOX_MAX = 1024;   /* unreliable payloads waiting on one endpoint */
constexpr uint32_t LOOP_PENDING_MAX = 8192; /* reliable chunks of one peer not yet polled */
constexpr uint32_t LOOP_ODDS = 10000;
constexpr uint32_t LOOP_FAULT_STREAM = 0;
constexpr uint16_t LOOP_CLIENT_PORT_BASE = 49152;
constexpr uint64_t NS_PER_US = 1000;
constexpr uint64_t NS_PER_MS = 1000000;
constexpr uint64_t NS_PER_SECOND = 1000000000;
constexpr uint64_t LOOP_TICK_NS = 10 * NS_PER_MS; /* cadence of the timeout checks */
constexpr uint64_t LOOP_HOLD_NS = 5 * NS_PER_MS;  /* least extra delay of a reordered datagram */
constexpr uint64_t LOOP_TIMEOUT_NS = 5 * NS_PER_SECOND;
constexpr uint64_t LOOP_TIMEOUT_RESENDS = 8;
constexpr double TRANSIT_GAIN = 0.125;
constexpr double JITTER_GAIN = 0.0625;

/** What a datagram on the simulated wire carries. */
typedef enum LoopKind {
    LOOP_OPEN = 1,
    LOOP_ACCEPT,
    LOOP_REFUSE,
    LOOP_MESSAGE,
    LOOP_FIN,
    LOOP_DATA,
    LOOP_UNCONNECTED
} LoopKind;

/** One entry of the queue. */
typedef struct LoopDatagram {
    uint64_t due_ns;
    uint64_t order; /* breaks ties of due_ns in send order */
    uint64_t sent_ns;
    uint32_t kind; /* LoopKind */
    uint32_t source;
    uint32_t target;
    uint32_t conn;
    uint32_t seq;  /* DATA: number on its channel */
    uint32_t type; /* channel or refusal reason */
    uint32_t code;
    uint16_t port; /* target port */
    size_t size;
    uint8_t data[];
} LoopDatagram;

/** One event waiting for poll, with its own copy of the payload. */
typedef struct LoopEvent {
    struct LoopEvent *next;
    uint32_t source; /* sending endpoint and chunks of a reliable message */
    uint32_t conn;
    uint32_t chunks;
    MoTechNetEvent event;
    uint8_t data[];
} LoopEvent;

/** One connection as one of its two sides sees it. */
typedef struct LoopPeer {
    struct LoopPeer *next;
    MoTechNetPeerId id;
    uint32_t remote;
    uint32_t conn;
    uint16_t remote_port;
    bool up;
    bool stalled;             /* a reliable chunk never passed, so nothing reliable follows it */
    bool broken;              /* a message found no memory, so nothing follows it */
    uint64_t deadline_ns;     /* TIMEOUT at this time, 0 for none */
    uint64_t reliable_due_ns; /* due time of the newest reliable entry sent */
    uint32_t pending_chunks;
    uint32_t unreliable_sent;
    uint32_t sequenced_sent;
    uint32_t sequenced_newest;
    MoTechNetWindow unreliable;
    uint64_t last_receive_ns;
    uint64_t last_transit_ns;
    double transit_ns; /* smoothed */
    double jitter_ns;
    uint64_t offered;
    uint64_t dropped;
    uint64_t bytes_sent;
    uint64_t bytes_received;
} LoopPeer;

/** One place on the network that a transport table opens. */
typedef struct LoopEndpoint {
    MoTechNetLoopback *network;
    uint32_t index;
    bool open;
    uint32_t role;
    uint32_t max_peers;
    uint16_t port;
    MoTechNetPeerId next_peer;
    LoopPeer *peers;
    LoopEvent *head;
    LoopEvent *tail;
    LoopEvent *held; /* the event returned by the last poll */
    uint32_t droppable_events;
    MoTechNetStats counters;
} LoopEndpoint;

/** One virtual network: its clock, its random faults and its endpoints. */
struct MoTechNetLoopback {
    MoTechNetLoopbackConfig config;
    MoTechRng rng;
    uint64_t now_ns;
    uint64_t next_tick_ns;
    uint64_t order;
    uint32_t next_conn;
    uint32_t wire_count;
    LoopDatagram *wire[LOOP_WIRE_MAX]; /* a binary heap */
    LoopEndpoint endpoints[];
};

/** What the faults decided for one datagram. */
typedef struct LoopFate {
    bool lost;
    bool doubled;
    uint64_t delay_ns;
} LoopFate;

/** Adds two times of the virtual clock, which stops at its last value instead of wrapping. */
static uint64_t later_ns(uint64_t base, uint64_t add) {
    return add > UINT64_MAX - base ? UINT64_MAX : base + add;
}

/** The extra delay that lets later datagrams overtake a reordered one. */
static uint64_t reorder_hold_ns(const MoTechNetLoopbackConfig *config) {
    return (config->latency_us / 2 + (uint64_t)config->jitter_us) * NS_PER_US + LOOP_HOLD_NS;
}

/** The wait before a lost chunk is sent again: one round trip at its slowest. */
static uint64_t resend_ns(const MoTechNetLoopback *network) {
    const MoTechNetLoopbackConfig *c = &network->config;
    uint64_t one_way = ((uint64_t)c->latency_us + c->jitter_us) * NS_PER_US + reorder_hold_ns(c);
    return 2 * one_way;
}

/** The silence after which a peer is given up. */
static uint64_t timeout_ns(const MoTechNetLoopback *network) {
    return LOOP_TIMEOUT_NS + LOOP_TIMEOUT_RESENDS * resend_ns(network);
}

/** True when `a` leaves the wire before `b`. */
static bool due_before(const LoopDatagram *a, const LoopDatagram *b) {
    if (a->due_ns < b->due_ns) {
        return true;
    }
    return a->due_ns == b->due_ns && a->order < b->order;
}

/** Adds a datagram to the heap. The caller has checked the room. */
static void wire_push(MoTechNetLoopback *network, LoopDatagram *datagram) {
    datagram->order = ++network->order;
    uint32_t at = network->wire_count++;
    while (at > 0) {
        uint32_t parent = (at - 1) / 2;
        if (!due_before(datagram, network->wire[parent])) {
            break;
        }
        network->wire[at] = network->wire[parent];
        at = parent;
    }
    network->wire[at] = datagram;
}

/** Takes the earliest datagram off a heap that is not empty. */
static LoopDatagram *wire_pop(MoTechNetLoopback *network) {
    LoopDatagram *top = network->wire[0];
    LoopDatagram *last = network->wire[--network->wire_count];
    uint32_t at = 0;
    for (;;) {
        uint32_t child = at * 2 + 1;
        if (child >= network->wire_count) {
            break;
        }
        if (child + 1 < network->wire_count &&
            due_before(network->wire[child + 1], network->wire[child])) {
            child++;
        }
        if (!due_before(network->wire[child], last)) {
            break;
        }
        network->wire[at] = network->wire[child];
        at = child;
    }
    network->wire[at] = last;
    return top;
}

/** Makes a zeroed datagram with a copy of the payload, or returns nullptr. */
static LoopDatagram *datagram_new(LoopKind kind, const void *data, size_t size) {
    LoopDatagram *datagram = calloc(1, sizeof(*datagram) + size);
    if (datagram == nullptr) {
        return nullptr;
    }
    datagram->kind = kind;
    datagram->size = size;
    if (size > 0) {
        memcpy(datagram->data, data, size);
    }
    return datagram;
}

/** Draws true with the given odds per 10000. */
static bool fault_hits(MoTechNetLoopback *network, uint32_t odds) {
    uint32_t draw = 0;
    int rc = motech_rng_range_u32(&network->rng, 0, LOOP_ODDS, &draw);
    return rc == MOTECH_OK && draw < odds;
}

/**
 * Draws loss, duplicate, reorder and jitter in that order for one datagram, so equal calls give
 * equal runs. Counts the datagram for its sender.
 */
static LoopFate draw_fate(LoopEndpoint *from, LoopPeer *peer, size_t size) {
    MoTechNetLoopback *network = from->network;
    const MoTechNetLoopbackConfig *config = &network->config;
    LoopFate fate = {0};
    fate.lost = fault_hits(network, config->loss_per_10000);
    fate.doubled = fault_hits(network, config->duplicate_per_10000);
    bool reordered = fault_hits(network, config->reorder_per_10000);
    uint64_t span = (uint64_t)config->jitter_us + 1;
    uint64_t jitter_us = motech_rng_next_u32(&network->rng) % span;
    fate.delay_ns =
        (config->latency_us + jitter_us) * NS_PER_US + (reordered ? reorder_hold_ns(config) : 0);
    from->counters.bytes_sent += size + MOTECH_NET_OVERHEAD_BYTES;
    from->counters.packets_sent++;
    peer->offered++;
    peer->dropped += fate.lost ? 1u : 0u;
    peer->bytes_sent += size + MOTECH_NET_OVERHEAD_BYTES;
    return fate;
}

/** Fills in where a datagram of a peer comes from and goes to. */
static void address_datagram(const LoopEndpoint *from, const LoopPeer *peer,
                             LoopDatagram *datagram) {
    datagram->source = from->index;
    datagram->sent_ns = from->network->now_ns;
    datagram->target = peer->remote;
    datagram->port = peer->remote_port;
    datagram->conn = peer->conn;
}

/** Sends a datagram once through the faults and owns it from here. */
static int send_once(LoopEndpoint *from, LoopPeer *peer, LoopDatagram *datagram) {
    if (datagram == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechNetLoopback *network = from->network;
    if (network->wire_count >= LOOP_WIRE_MAX) {
        free(datagram);
        return MOTECH_ERR_FULL;
    }
    address_datagram(from, peer, datagram);
    LoopFate fate = draw_fate(from, peer, datagram->size);
    if (fate.lost) {
        free(datagram);
        return MOTECH_OK;
    }
    datagram->due_ns = later_ns(network->now_ns, fate.delay_ns);
    wire_push(network, datagram);
    if (fate.doubled && network->wire_count < LOOP_WIRE_MAX) {
        LoopDatagram *copy = malloc(sizeof(*copy) + datagram->size);
        if (copy != nullptr) {
            memcpy(copy, datagram, sizeof(*copy) + datagram->size);
            wire_push(network, copy);
        }
    }
    return MOTECH_OK;
}

/** The number of chunks a reliable entry of this size is split into. */
static uint32_t chunk_count(size_t size) {
    return size == 0 ? 1u : (uint32_t)((size - 1) / MOTECH_NET_MAX_PAYLOAD_BYTES + 1);
}

/** Resends one chunk until it passes. False when the link stays silent for the whole timeout. */
static bool chunk_arrival(LoopEndpoint *from, LoopPeer *peer, size_t size, uint64_t *after_ns) {
    uint64_t wait = 0;
    uint64_t timeout = timeout_ns(from->network);
    while (wait < timeout) {
        LoopFate fate = draw_fate(from, peer, size);
        if (!fate.lost) {
            *after_ns = wait + fate.delay_ns;
            return true;
        }
        wait += resend_ns(from->network);
    }
    return false;
}

/**
 * Sends an entry that arrives once and in order, and owns it from here. When a chunk never passes,
 * the peer is given up after the timeout. Later entries are dropped, so none overtakes the gap and
 * none moves that time.
 */
static int send_reliable(LoopEndpoint *from, LoopPeer *peer, LoopDatagram *datagram) {
    if (datagram == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechNetLoopback *network = from->network;
    if (network->wire_count >= LOOP_WIRE_MAX) {
        free(datagram);
        return MOTECH_ERR_FULL;
    }
    if (peer->stalled) {
        free(datagram);
        return MOTECH_OK;
    }
    address_datagram(from, peer, datagram);
    uint64_t latest = 0;
    size_t left = datagram->size;
    for (uint32_t i = chunk_count(datagram->size); i > 0; i--) {
        size_t take = left < MOTECH_NET_MAX_PAYLOAD_BYTES ? left : MOTECH_NET_MAX_PAYLOAD_BYTES;
        uint64_t after = 0;
        if (!chunk_arrival(from, peer, take, &after)) {
            peer->stalled = true;
            peer->deadline_ns = later_ns(network->now_ns, timeout_ns(network));
            free(datagram);
            return MOTECH_OK;
        }
        latest = after > latest ? after : latest;
        left -= take;
    }
    uint64_t due = later_ns(network->now_ns, latest);
    peer->reliable_due_ns = due > peer->reliable_due_ns ? due : peer->reliable_due_ns;
    datagram->due_ns = peer->reliable_due_ns;
    wire_push(network, datagram);
    return MOTECH_OK;
}

/** Sends a reliable entry without a payload. */
static int send_control(LoopEndpoint *from, LoopPeer *peer, LoopKind kind, uint32_t code) {
    LoopDatagram *datagram = datagram_new(kind, nullptr, 0);
    if (datagram != nullptr) {
        datagram->code = code;
    }
    return send_reliable(from, peer, datagram);
}

/** The loopback address of an endpoint and port. */
static MoTechNetAddress loop_address(uint32_t endpoint, uint16_t port) {
    MoTechNetAddress address = {.family = MOTECH_NET_FAMILY_LOOPBACK, .port = port};
    address.bytes[0] = (uint8_t)endpoint;
    return address;
}

/** True for the events that a full inbox may lose. */
static bool droppable(const MoTechNetEvent *event) {
    bool payload = event->kind == MOTECH_NET_EVENT_PACKET && event->channel != MOTECH_NET_RELIABLE;
    return payload || event->kind == MOTECH_NET_EVENT_UNCONNECTED;
}

/** Queues a copy of an event for poll. A full inbox or no memory gives nullptr. */
static LoopEvent *push_event(LoopEndpoint *to, const MoTechNetEvent *event) {
    if (droppable(event) && to->droppable_events >= LOOP_INBOX_MAX) {
        return nullptr;
    }
    LoopEvent *node = calloc(1, sizeof(*node) + event->size);
    if (node == nullptr) {
        return nullptr;
    }
    node->event = *event;
    node->event.receive_ns = to->network->now_ns;
    node->event.data = nullptr;
    if (event->size > 0) {
        memcpy(node->data, event->data, event->size);
        node->event.data = node->data;
    }
    if (to->tail != nullptr) {
        to->tail->next = node;
    } else {
        to->head = node;
    }
    to->tail = node;
    to->droppable_events += droppable(event) ? 1u : 0u;
    return node;
}

/** An event of one peer with its source address filled in. */
static MoTechNetEvent peer_event(const LoopPeer *peer, MoTechNetEventKind kind) {
    MoTechNetEvent event = {.kind = kind, .peer = peer->id};
    event.address = loop_address(peer->remote, peer->remote_port);
    return event;
}

/** Unlinks and frees a peer of an endpoint. */
static void peer_remove(LoopEndpoint *owner, LoopPeer *peer) {
    LoopPeer **link = &owner->peers;
    while (*link != nullptr && *link != peer) {
        link = &(*link)->next;
    }
    if (*link != nullptr) {
        *link = peer->next;
        free(peer);
    }
}

/** Reports the end of a peer to its endpoint and forgets it. */
static void peer_end(LoopEndpoint *owner, LoopPeer *peer, MoTechNetReason reason, uint32_t code) {
    MoTechNetEvent event = peer_event(peer, MOTECH_NET_EVENT_DISCONNECT);
    event.reason = reason;
    event.code = code;
    (void)push_event(owner, &event);
    peer_remove(owner, peer);
}

/** Counts the peers that are up, or all peers. */
static uint32_t peer_count(const LoopEndpoint *endpoint, bool up_only) {
    uint32_t count = 0;
    for (const LoopPeer *p = endpoint->peers; p != nullptr; p = p->next) {
        count += (p->up || !up_only) ? 1u : 0u;
    }
    return count;
}

/** Finds a peer by its id, or returns nullptr. */
static LoopPeer *find_peer(const LoopEndpoint *endpoint, MoTechNetPeerId id) {
    for (LoopPeer *p = endpoint->peers; p != nullptr; p = p->next) {
        if (p->id == id) {
            return p;
        }
    }
    return nullptr;
}

/** Finds the side of a connection that faces a remote endpoint, or returns nullptr. */
static LoopPeer *find_connection(const LoopEndpoint *endpoint, uint32_t remote, uint32_t conn) {
    for (LoopPeer *p = endpoint->peers; p != nullptr; p = p->next) {
        if (p->conn == conn && p->remote == remote) {
            return p;
        }
    }
    return nullptr;
}

/** Adds a peer that is not up yet, or returns nullptr. */
static LoopPeer *peer_add(LoopEndpoint *owner, uint32_t remote, uint16_t port, uint32_t conn) {
    LoopPeer *peer = calloc(1, sizeof(*peer));
    if (peer == nullptr) {
        return nullptr;
    }
    peer->id = ++owner->next_peer;
    peer->remote = remote;
    peer->remote_port = port;
    peer->conn = conn;
    peer->next = owner->peers;
    owner->peers = peer;
    return peer;
}

/** Host: admits a new client or refuses it for lack of a slot. */
static void accept_join(LoopEndpoint *host, const LoopDatagram *open) {
    uint16_t port = host->network->endpoints[open->source].port;
    if (peer_count(host, false) >= host->max_peers) {
        LoopPeer passing = {.remote = open->source, .remote_port = port, .conn = open->conn};
        LoopDatagram *refusal = datagram_new(LOOP_REFUSE, nullptr, 0);
        if (refusal != nullptr) {
            refusal->type = MOTECH_NET_REASON_FULL;
        }
        (void)send_reliable(host, &passing, refusal); /* a client that misses it times out */
        return;
    }
    LoopPeer *peer = peer_add(host, open->source, port, open->conn);
    if (peer == nullptr) {
        return;
    }
    peer->up = true;
    MoTechNetEvent event = peer_event(peer, MOTECH_NET_EVENT_CONNECT);
    if (send_control(host, peer, LOOP_ACCEPT, 0) != MOTECH_OK ||
        push_event(host, &event) == nullptr) {
        peer_remove(host, peer);
    }
}

/** Delivers a datagram of the unreliable or sequenced channel. */
static void receive_data(LoopEndpoint *owner, LoopPeer *peer, const LoopDatagram *datagram) {
    bool fresh = false;
    if (datagram->type == MOTECH_NET_SEQUENCED) {
        fresh = motech_net_serial_newer(datagram->seq, peer->sequenced_newest);
        peer->sequenced_newest = fresh ? datagram->seq : peer->sequenced_newest;
    } else {
        fresh = motech_net_window_take(&peer->unreliable, datagram->seq);
    }
    if (!fresh) {
        owner->counters.packets_refused++;
        return;
    }
    MoTechNetEvent event = peer_event(peer, MOTECH_NET_EVENT_PACKET);
    event.channel = datagram->type;
    event.data = datagram->data;
    event.size = datagram->size;
    (void)push_event(owner, &event); /* a full inbox loses it, as a full socket buffer would */
}

/** Delivers a reliable message. A peer that cannot take it is given up, never skipped over. */
static void receive_message(LoopEndpoint *owner, LoopPeer *peer, const LoopDatagram *datagram) {
    MoTechNetEvent event = peer_event(peer, MOTECH_NET_EVENT_PACKET);
    event.channel = MOTECH_NET_RELIABLE;
    event.data = datagram->data;
    event.size = datagram->size;
    LoopEvent *node = push_event(owner, &event);
    if (node == nullptr) {
        peer->broken = true;
        return;
    }
    node->source = datagram->source;
    node->conn = datagram->conn;
    node->chunks = chunk_count(datagram->size);
}

/** Updates what the peer knows about the link from one arrival. */
static void note_arrival(const LoopEndpoint *owner, LoopPeer *peer, const LoopDatagram *datagram) {
    uint64_t now = owner->network->now_ns;
    uint64_t transit = now - datagram->sent_ns;
    if (peer->bytes_received > 0) {
        uint64_t last = peer->last_transit_ns;
        uint64_t change = transit > last ? transit - last : last - transit;
        peer->jitter_ns += ((double)change - peer->jitter_ns) * JITTER_GAIN;
        peer->transit_ns += ((double)transit - peer->transit_ns) * TRANSIT_GAIN;
    } else {
        peer->transit_ns = (double)transit;
    }
    peer->last_transit_ns = transit;
    peer->last_receive_ns = now;
    peer->bytes_received += datagram->size + MOTECH_NET_OVERHEAD_BYTES;
}

/** Client: the host took the join. Without memory to report it, the join times out. */
static void receive_accept(LoopEndpoint *owner, LoopPeer *peer) {
    MoTechNetEvent event = peer_event(peer, MOTECH_NET_EVENT_CONNECT);
    if (push_event(owner, &event) != nullptr) {
        peer->up = true;
        peer->deadline_ns = 0;
    }
}

/** Handles a datagram of a known connection. */
static void deliver_to_peer(LoopEndpoint *owner, LoopPeer *peer, const LoopDatagram *datagram) {
    note_arrival(owner, peer, datagram);
    if (peer->broken) {
        return; /* a later message or goodbye must not pass the lost one */
    }
    if (datagram->kind == LOOP_FIN) {
        peer_end(owner, peer, MOTECH_NET_REASON_REMOTE, datagram->code);
    } else if (datagram->kind == LOOP_REFUSE && !peer->up) {
        peer_end(owner, peer, (MoTechNetReason)datagram->type, 0);
    } else if (datagram->kind == LOOP_ACCEPT && !peer->up) {
        receive_accept(owner, peer);
    } else if (datagram->kind == LOOP_MESSAGE && peer->up) {
        receive_message(owner, peer, datagram);
    } else if (datagram->kind == LOOP_DATA && peer->up) {
        receive_data(owner, peer, datagram);
    }
}

/** Reports a datagram that has no peer. */
static void receive_unconnected(LoopEndpoint *owner, const LoopDatagram *datagram) {
    MoTechNetEvent event = {.kind = MOTECH_NET_EVENT_UNCONNECTED};
    uint16_t port = owner->network->endpoints[datagram->source].port;
    event.address = loop_address(datagram->source, port);
    event.data = datagram->data;
    event.size = datagram->size;
    (void)push_event(owner, &event);
}

/** Hands a due datagram to its target and frees it. */
static void deliver(MoTechNetLoopback *network, LoopDatagram *datagram) {
    LoopEndpoint *to = &network->endpoints[datagram->target];
    if (to->open) {
        to->counters.bytes_received += datagram->size + MOTECH_NET_OVERHEAD_BYTES;
        to->counters.packets_received++;
        bool for_port = datagram->port == to->port;
        LoopPeer *peer = find_connection(to, datagram->source, datagram->conn);
        if (datagram->kind == LOOP_UNCONNECTED) {
            if (for_port) {
                receive_unconnected(to, datagram);
            }
        } else if (peer != nullptr) {
            deliver_to_peer(to, peer, datagram);
        } else if (datagram->kind == LOOP_OPEN && for_port && to->role == MOTECH_NET_HOST) {
            accept_join(to, datagram);
        }
    }
    free(datagram);
}

/**
 * Gives up the peers of an endpoint whose other side is gone or silent. True when a later timer run
 * can still change something.
 */
static bool service_endpoint(LoopEndpoint *owner) {
    MoTechNetLoopback *network = owner->network;
    bool pending = false;
    LoopPeer *next = nullptr;
    for (LoopPeer *peer = owner->peers; peer != nullptr; peer = next) {
        next = peer->next;
        LoopEndpoint *remote = &network->endpoints[peer->remote];
        if (peer->deadline_ns == 0 &&
            find_connection(remote, owner->index, peer->conn) == nullptr) {
            /* twice the timeout, so that a disconnect still on the wire arrives first */
            peer->deadline_ns = later_ns(network->now_ns, 2 * timeout_ns(network));
        }
        /* An ended peer can orphan one that this run already looked at. */
        pending = pending || peer->broken || peer->deadline_ns != 0;
        bool expired = peer->deadline_ns != 0 && network->now_ns >= peer->deadline_ns;
        if (peer->broken || expired) {
            peer_end(owner, peer, MOTECH_NET_REASON_TIMEOUT, 0);
        }
    }
    return pending;
}

/** Runs the timers of every endpoint. False when no later run can change anything. */
static bool service_all(MoTechNetLoopback *network) {
    bool pending = false;
    for (uint32_t i = 0; i < network->config.endpoint_count; i++) {
        pending = service_endpoint(&network->endpoints[i]) || pending;
    }
    return pending;
}

/** True when any endpoint has a peer, so timers must run. */
static bool has_peers(const MoTechNetLoopback *network) {
    for (uint32_t i = 0; i < network->config.endpoint_count; i++) {
        if (network->endpoints[i].peers != nullptr) {
            return true;
        }
    }
    return false;
}

/** The time of the next timer run, or UINT64_MAX while no peer needs one. */
static uint64_t next_timer_ns(MoTechNetLoopback *network) {
    if (network->next_tick_ns < network->now_ns) {
        network->next_tick_ns =
            later_ns(network->now_ns - network->now_ns % LOOP_TICK_NS, LOOP_TICK_NS);
    }
    return has_peers(network) ? network->next_tick_ns : UINT64_MAX;
}

/** Runs every datagram and timer due up to `until`, in time order, and moves the clock there. */
static void pump(MoTechNetLoopback *network, uint64_t until) {
    for (;;) {
        uint64_t arrival = network->wire_count > 0 ? network->wire[0]->due_ns : UINT64_MAX;
        uint64_t tick = next_timer_ns(network);
        uint64_t next = arrival < tick ? arrival : tick;
        /* UINT64_MAX is also the last time of the clock, so only an empty wire ends there */
        bool idle = network->wire_count == 0 && tick == UINT64_MAX;
        if (next > until || idle) {
            break;
        }
        network->now_ns = next;
        if (arrival <= tick) {
            deliver(network, wire_pop(network));
            continue;
        }
        /* With an empty wire and no deadline, a far target needs no more timer runs. */
        if (!service_all(network) && network->wire_count == 0) {
            break;
        }
        network->next_tick_ns = later_ns(network->next_tick_ns, LOOP_TICK_NS);
    }
    network->now_ns = until;
}

/** Frees every peer and event of an endpoint and closes it. */
static void endpoint_reset(LoopEndpoint *endpoint) {
    while (endpoint->peers != nullptr) {
        peer_remove(endpoint, endpoint->peers);
    }
    while (endpoint->head != nullptr) {
        LoopEvent *node = endpoint->head;
        endpoint->head = node->next;
        free(node);
    }
    free(endpoint->held);
    endpoint->held = nullptr;
    endpoint->tail = nullptr;
    endpoint->droppable_events = 0;
    endpoint->open = false;
}

/** Checks a config against what an in process endpoint offers. */
static int open_check(const MoTechNetConfig *config) {
    if (config == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc =
        motech_table_check(&config->table, MOTECH_TABLE_BYTES_THROUGH(MoTechNetConfig, passphrase));
    if (rc != MOTECH_OK) {
        return rc;
    }
    uint32_t known = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_IPV6 | MOTECH_NET_OPTION_OPEN_MATCH;
    bool host = config->role == MOTECH_NET_HOST;
    bool role_ok = host ? config->port != 0 : config->role == MOTECH_NET_CLIENT;
    bool peers_ok = config->max_peers >= 1 && config->max_peers <= LOOP_PEERS_MAX;
    bool secret = config->passphrase_size != 0 || config->passphrase != nullptr;
    bool refused = !role_ok || !peers_ok || secret;
    if (refused || (config->options & ~known) != 0u) {
        return MOTECH_ERR_INVALID;
    }
    return MOTECH_OK;
}

/** Opens an endpoint in the role of the config. */
static int loop_open(void *self, const MoTechNetConfig *config) {
    LoopEndpoint *endpoint = self;
    int rc = open_check(config);
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (endpoint->open) {
        return MOTECH_ERR_EXISTS;
    }
    endpoint->open = true;
    endpoint->role = config->role;
    endpoint->max_peers = config->max_peers;
    endpoint->port =
        config->port != 0 ? config->port : (uint16_t)(LOOP_CLIENT_PORT_BASE + endpoint->index);
    endpoint->counters = (MoTechNetStats){0};
    return MOTECH_OK;
}

/** Closes an endpoint. Its peers learn of it by timeout. */
static void loop_close(void *self) {
    endpoint_reset(self);
}

/** Starts a join of the endpoint named by the address. */
static int loop_connect(void *self, const MoTechNetAddress *address, MoTechNetPeerId *out) {
    LoopEndpoint *endpoint = self;
    MoTechNetLoopback *network = endpoint->network;
    bool refused = !endpoint->open || endpoint->role != MOTECH_NET_CLIENT || address == nullptr;
    refused = refused || out == nullptr || address->family != MOTECH_NET_FAMILY_LOOPBACK;
    if (refused || address->bytes[0] >= network->config.endpoint_count) {
        return MOTECH_ERR_INVALID;
    }
    if (peer_count(endpoint, false) >= endpoint->max_peers) {
        return MOTECH_ERR_FULL;
    }
    LoopPeer *peer = peer_add(endpoint, address->bytes[0], address->port, ++network->next_conn);
    if (peer == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    peer->deadline_ns = later_ns(network->now_ns, timeout_ns(network));
    int rc = send_control(endpoint, peer, LOOP_OPEN, 0);
    if (rc != MOTECH_OK) {
        peer_remove(endpoint, peer);
        return rc;
    }
    *out = peer->id;
    return MOTECH_OK;
}

/** Ends a peer after its queued messages, with a code for the other side. */
static int loop_disconnect(void *self, MoTechNetPeerId id, uint32_t code) {
    LoopEndpoint *endpoint = self;
    LoopPeer *peer = find_peer(endpoint, id);
    if (peer == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    int rc = send_control(endpoint, peer, LOOP_FIN, code);
    if (rc != MOTECH_OK) {
        return rc;
    }
    peer_end(endpoint, peer, MOTECH_NET_REASON_LOCAL, code);
    return MOTECH_OK;
}

/** Sends one unreliable or sequenced datagram. */
static int send_data(LoopEndpoint *from, LoopPeer *peer, uint32_t channel, const void *data,
                     size_t size) {
    LoopDatagram *datagram = datagram_new(LOOP_DATA, data, size);
    if (datagram != nullptr) {
        datagram->type = channel;
        datagram->seq =
            channel == MOTECH_NET_SEQUENCED ? ++peer->sequenced_sent : ++peer->unreliable_sent;
    }
    return send_once(from, peer, datagram);
}

/** Sends one reliable message within the bound of the peer. */
static int send_message(LoopEndpoint *from, LoopPeer *peer, const void *data, size_t size) {
    uint32_t chunks = chunk_count(size);
    if (peer->pending_chunks + chunks > LOOP_PENDING_MAX) {
        return MOTECH_ERR_FULL;
    }
    int rc = send_reliable(from, peer, datagram_new(LOOP_MESSAGE, data, size));
    peer->pending_chunks += rc == MOTECH_OK ? chunks : 0u;
    return rc;
}

/** Queues one payload on a channel. */
static int loop_send(void *self, MoTechNetPeerId id, uint32_t channel, const void *data,
                     size_t size) {
    LoopEndpoint *endpoint = self;
    LoopPeer *peer = find_peer(endpoint, id);
    if (peer == nullptr || !peer->up) {
        return MOTECH_ERR_NOT_FOUND;
    }
    bool reliable = channel == MOTECH_NET_RELIABLE;
    size_t limit = reliable ? MOTECH_NET_MAX_MESSAGE_BYTES : MOTECH_NET_MAX_PAYLOAD_BYTES;
    bool missing_data = size > 0 && data == nullptr;
    if (channel > MOTECH_NET_RELIABLE || size > limit || missing_data) {
        return MOTECH_ERR_INVALID;
    }
    return reliable ? send_message(endpoint, peer, data, size)
                    : send_data(endpoint, peer, channel, data, size);
}

/** True when a connectionless target is the LAN or an endpoint of this network. */
static bool target_valid(const MoTechNetLoopback *network, const MoTechNetAddress *to) {
    if (to == nullptr) {
        return false;
    }
    if (to->family == MOTECH_NET_FAMILY_LAN) {
        return true;
    }
    return to->family == MOTECH_NET_FAMILY_LOOPBACK &&
           to->bytes[0] < network->config.endpoint_count;
}

/** Sends a datagram without a peer to one endpoint, or to all of them for the LAN target. */
static int loop_send_unconnected(void *self, const MoTechNetAddress *to, const void *data,
                                 size_t size) {
    LoopEndpoint *from = self;
    uint32_t count = from->network->config.endpoint_count;
    bool missing_data = size > 0 && data == nullptr;
    bool refused = !from->open || !target_valid(from->network, to);
    if (refused || size > MOTECH_NET_MAX_PAYLOAD_BYTES || missing_data) {
        return MOTECH_ERR_INVALID;
    }
    bool lan = to->family == MOTECH_NET_FAMILY_LAN;
    uint32_t first = lan ? 0 : to->bytes[0];
    uint32_t end = lan ? count : first + 1;
    for (uint32_t i = first; i < end; i++) {
        bool skipped = lan;
        if (skipped) {
            skipped = i == from->index || !from->network->endpoints[i].open;
        }
        if (skipped) {
            continue;
        }
        LoopPeer passing = {.remote = i, .remote_port = to->port};
        int rc = send_once(from, &passing, datagram_new(LOOP_UNCONNECTED, data, size));
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}

/** Frees the room a polled reliable message held at its sender. */
static void release_chunks(MoTechNetLoopback *network, const LoopEndpoint *receiver,
                           const LoopEvent *node) {
    if (node->chunks == 0) {
        return;
    }
    LoopPeer *sender =
        find_connection(&network->endpoints[node->source], receiver->index, node->conn);
    if (sender != nullptr) {
        sender->pending_chunks -= node->chunks;
    }
}

/** Writes the oldest waiting event. */
static int loop_poll(void *self, MoTechNetEvent *out) {
    LoopEndpoint *endpoint = self;
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (!endpoint->open) {
        return 0;
    }
    pump(endpoint->network, endpoint->network->now_ns);
    free(endpoint->held);
    endpoint->held = nullptr;
    LoopEvent *node = endpoint->head;
    if (node == nullptr) {
        return 0;
    }
    endpoint->head = node->next;
    if (endpoint->head == nullptr) {
        endpoint->tail = nullptr;
    }
    endpoint->droppable_events -= droppable(&node->event) ? 1u : 0u;
    release_chunks(endpoint->network, endpoint, node);
    endpoint->held = node;
    *out = node->event;
    return 1;
}

/** Reports the counters of an endpoint. */
static int loop_stats(void *self, MoTechNetStats *out) {
    const LoopEndpoint *endpoint = self;
    if (out == nullptr || !endpoint->open) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&out->table, MOTECH_TABLE_BYTES_THROUGH(MoTechNetStats, reserved));
    if (rc != MOTECH_OK) {
        return rc;
    }
    MoTechTableHeader table = out->table;
    *out = endpoint->counters;
    out->table = table;
    out->peer_count = peer_count(endpoint, true);
    return MOTECH_OK;
}

/** Reports the link quality of one peer. The loss is what the link dropped of its datagrams. */
static int loop_peer_stats(void *self, MoTechNetPeerId id, MoTechNetPeerStats *out) {
    const LoopPeer *peer = find_peer(self, id);
    if (peer == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(&out->table,
                                MOTECH_TABLE_BYTES_THROUGH(MoTechNetPeerStats, last_receive_ns));
    if (rc != MOTECH_OK) {
        return rc;
    }
    out->rtt_ms = (float)(2.0 * peer->transit_ns / (double)NS_PER_MS);
    out->jitter_ms = (float)(peer->jitter_ns / (double)NS_PER_MS);
    out->packet_loss =
        peer->offered > 0 ? (float)((double)peer->dropped / (double)peer->offered) : 0.0f;
    out->reserved = 0;
    out->bytes_sent = peer->bytes_sent;
    out->bytes_received = peer->bytes_received;
    out->last_receive_ns = peer->last_receive_ns;
    return MOTECH_OK;
}

/** Reports the bound loopback address. */
static int loop_local_address(void *self, uint32_t family, MoTechNetAddress *out) {
    const LoopEndpoint *endpoint = self;
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    if (family != MOTECH_NET_FAMILY_LOOPBACK) {
        return MOTECH_ERR_UNSUPPORTED;
    }
    if (!endpoint->open) {
        return MOTECH_ERR_NOT_FOUND;
    }
    *out = loop_address(endpoint->index, endpoint->port);
    return MOTECH_OK;
}

/** Reads the virtual clock. */
static uint64_t loop_clock_ns(void *self) {
    const LoopEndpoint *endpoint = self;
    return endpoint->network->now_ns;
}

int motech_net_loopback_create(const MoTechNetLoopbackConfig *config, MoTechNetLoopback **out) {
    if (config == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_table_check(
        &config->table, MOTECH_TABLE_BYTES_THROUGH(MoTechNetLoopbackConfig, endpoint_count));
    if (rc != MOTECH_OK) {
        return rc;
    }
    bool odds_bad = config->loss_per_10000 > LOOP_ODDS || config->duplicate_per_10000 > LOOP_ODDS ||
                    config->reorder_per_10000 > LOOP_ODDS;
    if (odds_bad || config->endpoint_count < 1 || config->endpoint_count > LOOP_ENDPOINTS_MAX) {
        return MOTECH_ERR_INVALID;
    }
    MoTechNetLoopback *network =
        calloc(1, sizeof(*network) + config->endpoint_count * sizeof(network->endpoints[0]));
    if (network == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    network->config = *config;
    motech_rng_seed(&network->rng, config->seed, LOOP_FAULT_STREAM);
    for (uint32_t i = 0; i < config->endpoint_count; i++) {
        network->endpoints[i].network = network;
        network->endpoints[i].index = i;
    }
    *out = network;
    return MOTECH_OK;
}

void motech_net_loopback_destroy(MoTechNetLoopback *network) {
    if (network == nullptr) {
        return;
    }
    for (uint32_t i = 0; i < network->config.endpoint_count; i++) {
        endpoint_reset(&network->endpoints[i]);
    }
    for (uint32_t i = 0; i < network->wire_count; i++) {
        free(network->wire[i]);
    }
    free(network);
}

int motech_net_loopback_api(MoTechNetLoopback *network, uint32_t endpoint, MoTechNetApi *out) {
    if (network == nullptr || out == nullptr || endpoint >= network->config.endpoint_count) {
        return MOTECH_ERR_INVALID;
    }
    *out = (MoTechNetApi){
        .table = MOTECH_TABLE_HEADER(MoTechNetApi),
        .self = &network->endpoints[endpoint],
        .capabilities = MOTECH_NET_CAP_IN_PROCESS | MOTECH_NET_CAP_DISCOVERY,
        .open = loop_open,
        .close = loop_close,
        .connect = loop_connect,
        .disconnect = loop_disconnect,
        .send = loop_send,
        .send_unconnected = loop_send_unconnected,
        .poll = loop_poll,
        .stats = loop_stats,
        .peer_stats = loop_peer_stats,
        .local_address = loop_local_address,
        .clock_ns = loop_clock_ns,
    };
    return MOTECH_OK;
}

void motech_net_loopback_advance(MoTechNetLoopback *network, uint64_t elapsed_ns) {
    if (network != nullptr) {
        pump(network, later_ns(network->now_ns, elapsed_ns));
    }
}
