#include "motech/conformance.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "conformance_toy.h"

/**
 * @module Checks a Network plugin table alone and over a link of two endpoints. A reliable message
 * MUST arrive once and in order.
 */

constexpr uint16_t CHECK_PORT = 47800;
constexpr uint32_t CHECK_PEERS = 4;
constexpr MoTechNetPeerId UNKNOWN_PEER = UINT32_MAX;
constexpr uint32_t MESSAGES = 16;
constexpr uint32_t CHANNELS = 3;
constexpr uint64_t STEP_NS = 20000000; /* 20 ms per step of the link check */
constexpr uint32_t STEPS_MAX = 1500;   /* a wait gives up after 30 s */
constexpr uint32_t SETTLE_STEPS = 100; /* 2 s for stragglers */
constexpr uint32_t DRAIN_MAX = 256;    /* events taken from one side per step */
constexpr uint32_t CLIENT_CODE = 77;
constexpr uint32_t HOST_CODE = 91;
constexpr uint8_t MARK_INDEXED = 0x5A;
constexpr size_t PATTERN_PERIOD = 251;

/** The bytes of the connectionless probe. */
static const uint8_t PROBE[] = {'m', 'o', 't', 'e', 'c', 'h'};

/** What one side of the link has seen. */
typedef struct LinkSide {
    const MoTechNetApi *api;
    MoTechNetPeerId peer;
    uint32_t connects;
    uint32_t disconnects;
    uint32_t reason;
    uint32_t code;
    uint32_t probes;
    uint32_t whole; /* full size messages with the right bytes */
    uint32_t count[CHANNELS];
    uint32_t last[CHANNELS];
    bool seen[CHANNELS][MESSAGES];
    uint32_t disorder;
    uint32_t repeats;
    uint32_t stray; /* packets outside a connection and wrong receive times */
} LinkSide;

/** The state of one link check. */
typedef struct LinkRun {
    MoTechConformance *report;
    const MoTechConformanceLink *link;
    LinkSide host;
    LinkSide client;
    uint8_t *pattern; /* one byte more than the largest message */
} LinkRun;

/** True when the awaited state of a run has arrived. */
typedef bool (*LinkDone)(const LinkRun *run);

#define EXPECT_NET(r, cond) motech_toy_expect((r), (cond), #cond, __LINE__)

/** A listening config that every backend accepts. */
static MoTechNetConfig check_config(void) {
    return (MoTechNetConfig){
        .table = MOTECH_TABLE_HEADER(MoTechNetConfig),
        .role = MOTECH_NET_HOST,
        .options = MOTECH_NET_OPTION_IPV4 | MOTECH_NET_OPTION_OPEN_MATCH,
        .max_peers = CHECK_PEERS,
        .port = CHECK_PORT,
    };
}

/** Checks that open refuses a missing config, no role and no peer slot. */
static void check_open_refusals(MoTechConformance *r, const MoTechNetApi *api) {
    EXPECT_NET(r, api->open(api->self, nullptr) != MOTECH_OK);
    MoTechNetConfig bad = check_config();
    bad.role = MOTECH_NET_NONE;
    EXPECT_NET(r, api->open(api->self, &bad) != MOTECH_OK);
    bad = check_config();
    bad.max_peers = 0;
    EXPECT_NET(r, api->open(api->self, &bad) != MOTECH_OK);
}

/** Checks the bound address, the clock and the counters of an open host. */
static void check_reports(MoTechConformance *r, const MoTechNetApi *api) {
    bool in_process = (api->capabilities & MOTECH_NET_CAP_IN_PROCESS) != 0u;
    uint32_t family = in_process ? MOTECH_NET_FAMILY_LOOPBACK : MOTECH_NET_FAMILY_IPV4;
    MoTechNetAddress local = {0};
    EXPECT_NET(r, api->local_address(api->self, family, &local) == MOTECH_OK);
    EXPECT_NET(r, local.family == family && local.port == CHECK_PORT);
    uint64_t first = api->clock_ns(api->self);
    EXPECT_NET(r, api->clock_ns(api->self) >= first);
    MoTechNetStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetStats)};
    EXPECT_NET(r, api->stats(api->self, &stats) == MOTECH_OK);
    EXPECT_NET(r, stats.peer_count == 0u);
    MoTechNetStats cut = {0};
    EXPECT_NET(r, api->stats(api->self, &cut) != MOTECH_OK);
}

/** Checks the refusals of an open host with no peer. */
static void check_idle_refusals(MoTechConformance *r, const MoTechNetApi *api) {
    static const uint8_t large[MOTECH_NET_MAX_PAYLOAD_BYTES + 1];
    MoTechNetPeerStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    EXPECT_NET(r, api->send(api->self, UNKNOWN_PEER, MOTECH_NET_RELIABLE, large, 1) ==
                      MOTECH_ERR_NOT_FOUND);
    EXPECT_NET(r, api->disconnect(api->self, UNKNOWN_PEER, 0) == MOTECH_ERR_NOT_FOUND);
    EXPECT_NET(r, api->peer_stats(api->self, UNKNOWN_PEER, &stats) == MOTECH_ERR_NOT_FOUND);
    /* 0 is the invalid peer id */
    EXPECT_NET(r, api->send(api->self, 0, MOTECH_NET_RELIABLE, large, 1) == MOTECH_ERR_NOT_FOUND);
    EXPECT_NET(r, api->disconnect(api->self, 0, 0) == MOTECH_ERR_NOT_FOUND);
    MoTechNetAddress lan = {.family = MOTECH_NET_FAMILY_LAN, .port = CHECK_PORT};
    EXPECT_NET(r,
               api->send_unconnected(api->self, &lan, large, sizeof(large)) == MOTECH_ERR_INVALID);
    MoTechNetPeerId peer = 0;
    EXPECT_NET(r, api->connect(api->self, nullptr, &peer) != MOTECH_OK);
    MoTechNetEvent event = {0};
    EXPECT_NET(r, api->poll(api->self, &event) == 0);
}

int motech_conformance_net(MoTechConformance *report, const MoTechNetApi *api) {
    if (!report) {
        return MOTECH_ERR_INVALID;
    }
    int checked = motech_net_api_check(api);
    EXPECT_NET(report, checked == MOTECH_OK);
    if (checked != MOTECH_OK) {
        return MOTECH_ERR_CONTRACT;
    }
    check_open_refusals(report, api);
    MoTechNetConfig config = check_config();
    EXPECT_NET(report, api->open(api->self, &config) == MOTECH_OK);
    check_reports(report, api);
    check_idle_refusals(report, api);
    api->close(api->self);
    EXPECT_NET(report, api->open(api->self, &config) == MOTECH_OK);
    api->close(api->self);
    return motech_toy_verdict(report);
}

/** Records one indexed message and whether its channel kept its promise. */
static void note_indexed(LinkSide *side, uint32_t channel, uint32_t index) {
    if (channel >= CHANNELS || index >= MESSAGES) {
        side->stray++;
        return;
    }
    side->repeats += side->seen[channel][index] ? 1u : 0u;
    bool ordered = channel != MOTECH_NET_UNRELIABLE && side->count[channel] > 0;
    side->disorder += (ordered && index <= side->last[channel]) ? 1u : 0u;
    side->seen[channel][index] = true;
    side->last[channel] = index;
    side->count[channel]++;
}

/** Records one payload of the peer. */
static void note_packet(const LinkRun *run, LinkSide *side, const MoTechNetEvent *event) {
    const uint8_t *bytes = event->data;
    side->stray += (side->connects == 0u || event->peer != side->peer) ? 1u : 0u;
    if (event->size == 2 && bytes[0] == MARK_INDEXED) {
        note_indexed(side, event->channel, bytes[1]);
    } else if (event->size == MOTECH_NET_MAX_MESSAGE_BYTES &&
               memcmp(bytes, run->pattern, event->size) == 0) {
        side->whole++;
    }
}

/** Records one event of one side. */
static void tally(const LinkRun *run, LinkSide *side, const MoTechNetEvent *event) {
    side->stray += event->receive_ns > side->api->clock_ns(side->api->self) ? 1u : 0u;
    if (event->size > 0 && event->data == nullptr) {
        side->stray++; /* a size without its bytes is never read */
        return;
    }
    if (event->kind == MOTECH_NET_EVENT_CONNECT) {
        side->connects++;
        side->peer = event->peer;
    } else if (event->kind == MOTECH_NET_EVENT_DISCONNECT) {
        side->disconnects++;
        side->reason = event->reason;
        side->code = event->code;
    } else if (event->kind == MOTECH_NET_EVENT_PACKET) {
        note_packet(run, side, event);
    } else if (event->kind == MOTECH_NET_EVENT_UNCONNECTED && event->size == sizeof(PROBE) &&
               memcmp(event->data, PROBE, sizeof(PROBE)) == 0) {
        side->probes++;
    }
}

/** Takes the waiting events of one side. */
static void drain(const LinkRun *run, LinkSide *side) {
    for (uint32_t i = 0; i < DRAIN_MAX; i++) {
        MoTechNetEvent event = {0};
        if (side->api->poll(side->api->self, &event) != 1) {
            return;
        }
        tally(run, side, &event);
    }
}

/** Lets one step of time pass and takes what arrived. */
static void step(LinkRun *run) {
    run->link->elapse(run->link->user, STEP_NS);
    drain(run, &run->host);
    drain(run, &run->client);
}

/** Steps until the awaited state arrives or the wait gives up. */
static bool wait_for(LinkRun *run, LinkDone done) {
    for (uint32_t i = 0; i < STEPS_MAX && !done(run); i++) {
        step(run);
    }
    return done(run);
}

/** True when both sides reported the connection. */
static bool both_connected(const LinkRun *run) {
    return run->host.connects > 0u && run->client.connects > 0u;
}

/** True when the host holds every reliable message. */
static bool reliable_complete(const LinkRun *run) {
    return run->host.count[MOTECH_NET_RELIABLE] >= MESSAGES;
}

/** True when both full size messages arrived. */
static bool whole_complete(const LinkRun *run) {
    return run->host.whole > 0u && run->client.whole > 0u;
}

/** True when the host saw its peer end. */
static bool host_ended(const LinkRun *run) {
    return run->host.disconnects > 0u;
}

/** True when the client saw its peer end. */
static bool client_ended(const LinkRun *run) {
    return run->client.disconnects > 0u;
}

/** Forgets what both sides saw. */
static void reset_sides(LinkRun *run) {
    run->host = (LinkSide){.api = run->link->host};
    run->client = (LinkSide){.api = run->link->client};
}

/** Connects the client and waits for both sides. */
static bool join(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *client = run->link->client;
    reset_sides(run);
    MoTechNetPeerId peer = 0;
    EXPECT_NET(r, client->connect(client->self, &run->link->address, &peer) == MOTECH_OK);
    EXPECT_NET(r, peer != 0u);
    bool connected = wait_for(run, both_connected);
    EXPECT_NET(r, connected);
    EXPECT_NET(r, run->client.peer == peer);
    return connected;
}

/** Sends numbered messages on every channel and checks the promise of each. */
static void check_channels(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *client = run->link->client;
    for (uint32_t i = 0; i < MESSAGES; i++) {
        uint8_t message[] = {MARK_INDEXED, (uint8_t)i};
        for (uint32_t channel = 0; channel < CHANNELS; channel++) {
            EXPECT_NET(r, client->send(client->self, run->client.peer, channel, message,
                                       sizeof(message)) == MOTECH_OK);
        }
        step(run);
    }
    EXPECT_NET(r, wait_for(run, reliable_complete));
    for (uint32_t i = 0; i < SETTLE_STEPS; i++) {
        step(run);
    }
    EXPECT_NET(r, run->host.count[MOTECH_NET_RELIABLE] == MESSAGES);
    EXPECT_NET(r, run->host.count[MOTECH_NET_SEQUENCED] > 0u);
    EXPECT_NET(r, run->host.count[MOTECH_NET_UNRELIABLE] > 0u);
    EXPECT_NET(r, run->host.repeats == 0u);
    EXPECT_NET(r, run->host.disorder == 0u);
}

/** Checks the payload limit of each channel and the refused channel value. */
static void check_limits(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *api = run->link->client;
    MoTechNetPeerId peer = run->client.peer;
    const uint8_t *bytes = run->pattern;
    size_t over = MOTECH_NET_MAX_PAYLOAD_BYTES + 1;
    EXPECT_NET(r, api->send(api->self, peer, MOTECH_NET_UNRELIABLE, bytes, over - 1) == MOTECH_OK);
    EXPECT_NET(r, api->send(api->self, peer, MOTECH_NET_UNRELIABLE, bytes, over) ==
                      MOTECH_ERR_INVALID);
    EXPECT_NET(r,
               api->send(api->self, peer, MOTECH_NET_SEQUENCED, bytes, over) == MOTECH_ERR_INVALID);
    EXPECT_NET(r, api->send(api->self, peer, MOTECH_NET_RELIABLE, bytes,
                            MOTECH_NET_MAX_MESSAGE_BYTES + 1) == MOTECH_ERR_INVALID);
    EXPECT_NET(r, api->send(api->self, peer, CHANNELS, bytes, 1) == MOTECH_ERR_INVALID);
}

/** Sends a message of the largest size each way. */
static void check_whole_messages(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *host = run->link->host;
    const MoTechNetApi *client = run->link->client;
    EXPECT_NET(r, client->send(client->self, run->client.peer, MOTECH_NET_RELIABLE, run->pattern,
                               MOTECH_NET_MAX_MESSAGE_BYTES) == MOTECH_OK);
    EXPECT_NET(r, host->send(host->self, run->host.peer, MOTECH_NET_RELIABLE, run->pattern,
                             MOTECH_NET_MAX_MESSAGE_BYTES) == MOTECH_OK);
    EXPECT_NET(r, wait_for(run, whole_complete));
}

/** Sends the connectionless probe until one copy arrives. */
static void check_unconnected(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *client = run->link->client;
    for (uint32_t i = 0; i < SETTLE_STEPS && run->host.probes == 0u; i++) {
        EXPECT_NET(r, client->send_unconnected(client->self, &run->link->address, PROBE,
                                               sizeof(PROBE)) == MOTECH_OK);
        step(run);
    }
    EXPECT_NET(r, run->host.probes > 0u);
}

/** Checks the link quality report and the peer count. */
static void check_peer_stats(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *api = run->link->client;
    MoTechNetPeerStats peer = {.table = MOTECH_TABLE_HEADER(MoTechNetPeerStats)};
    EXPECT_NET(r, api->peer_stats(api->self, run->client.peer, &peer) == MOTECH_OK);
    EXPECT_NET(r, peer.bytes_sent > 0u && peer.bytes_received > 0u);
    EXPECT_NET(r, peer.packet_loss >= 0.0f && peer.packet_loss <= 1.0f);
    EXPECT_NET(r, peer.rtt_ms >= 0.0f && peer.jitter_ms >= 0.0f);
    EXPECT_NET(r, isfinite(peer.rtt_ms) && isfinite(peer.jitter_ms));
    MoTechNetPeerStats cut = {0};
    EXPECT_NET(r, api->peer_stats(api->self, run->client.peer, &cut) != MOTECH_OK);
    EXPECT_NET(r, peer.last_receive_ns > 0u && peer.last_receive_ns <= api->clock_ns(api->self));
    MoTechNetStats stats = {.table = MOTECH_TABLE_HEADER(MoTechNetStats)};
    EXPECT_NET(r, api->stats(api->self, &stats) == MOTECH_OK);
    EXPECT_NET(r, stats.peer_count == 1u && stats.packets_sent > 0u);
}

/** The client leaves, then joins again and the host removes it. */
static void check_end_reasons(LinkRun *run) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *host = run->link->host;
    const MoTechNetApi *client = run->link->client;
    MoTechNetPeerId peer = run->client.peer;
    EXPECT_NET(r, client->disconnect(client->self, peer, CLIENT_CODE) == MOTECH_OK);
    EXPECT_NET(r, client->disconnect(client->self, peer, CLIENT_CODE) == MOTECH_ERR_NOT_FOUND);
    EXPECT_NET(r, wait_for(run, host_ended));
    EXPECT_NET(r, run->host.reason == MOTECH_NET_REASON_REMOTE && run->host.code == CLIENT_CODE);
    EXPECT_NET(r, run->client.reason == MOTECH_NET_REASON_LOCAL);
    EXPECT_NET(r, run->host.stray == 0u && run->client.stray == 0u);
    if (!join(run)) {
        return;
    }
    EXPECT_NET(r, host->disconnect(host->self, run->host.peer, HOST_CODE) == MOTECH_OK);
    EXPECT_NET(r, wait_for(run, client_ended));
    EXPECT_NET(r, run->client.reason == MOTECH_NET_REASON_REMOTE && run->client.code == HOST_CODE);
}

/** Opens the client again with a config and waits for its join to fail for one reason. */
static void check_join_fails(LinkRun *run, const MoTechNetConfig *config, MoTechNetReason reason) {
    MoTechConformance *r = run->report;
    const MoTechNetApi *client = run->link->client;
    client->close(client->self);
    EXPECT_NET(r, client->open(client->self, config) == MOTECH_OK);
    reset_sides(run);
    MoTechNetPeerId peer = 0;
    EXPECT_NET(r, client->connect(client->self, &run->link->address, &peer) == MOTECH_OK);
    EXPECT_NET(r, wait_for(run, client_ended));
    EXPECT_NET(r, run->client.reason == (uint32_t)reason);
    EXPECT_NET(r, run->client.connects == 0u && run->host.connects == 0u);
}

/** Runs the checks of one opened pair of endpoints. */
static void run_link(LinkRun *run) {
    if (!join(run)) {
        return;
    }
    check_channels(run);
    check_limits(run);
    check_whole_messages(run);
    check_unconnected(run);
    check_peer_stats(run);
    check_end_reasons(run);
    if (run->link->wrong_config != nullptr) {
        check_join_fails(run, run->link->wrong_config, MOTECH_NET_REASON_PASSPHRASE);
    }
    run->link->host->close(run->link->host->self);
    check_join_fails(run, run->link->client_config, MOTECH_NET_REASON_TIMEOUT);
}

/** True when the link description is complete. */
static bool link_complete(const MoTechConformanceLink *link) {
    bool configured =
        link != nullptr && link->host_config != nullptr && link->client_config != nullptr;
    bool hosted =
        configured && link->elapse != nullptr && motech_net_api_check(link->host) == MOTECH_OK;
    return hosted && motech_net_api_check(link->client) == MOTECH_OK;
}

int motech_conformance_net_link(MoTechConformance *report, const MoTechConformanceLink *link) {
    if (!report || !link_complete(link)) {
        return MOTECH_ERR_INVALID;
    }
    LinkRun run = {.report = report, .link = link};
    run.pattern = malloc(MOTECH_NET_MAX_MESSAGE_BYTES + 1);
    if (run.pattern == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    for (size_t i = 0; i <= MOTECH_NET_MAX_MESSAGE_BYTES; i++) {
        run.pattern[i] = (uint8_t)(i % PATTERN_PERIOD);
    }
    EXPECT_NET(report, link->host->open(link->host->self, link->host_config) == MOTECH_OK);
    EXPECT_NET(report, link->client->open(link->client->self, link->client_config) == MOTECH_OK);
    run_link(&run);
    link->client->close(link->client->self);
    link->host->close(link->host->self);
    free(run.pattern);
    return motech_toy_verdict(report);
}
