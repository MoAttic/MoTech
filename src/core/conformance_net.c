#include "motech/conformance.h"

#include <stdio.h>
#include <string.h>

static void record_net(MoTechConformance *r, bool ok, const char *expr, int line) {
    if (ok) {
        r->passed++;
        return;
    }
    r->failed++;
    char text[192];
    (void)snprintf(text, sizeof(text), "conformance failed (line %d): %s", line, expr);
    if (!r->first_failure[0]) {
        (void)snprintf(r->first_failure, sizeof(r->first_failure), "%s", text);
    }
    if (r->log) {
        r->log(r->log_user, text);
    }
}

#define EXPECT_NET(r, cond) record_net((r), (cond), #cond, __LINE__)

int motech_conformance_net(MoTechConformance *r, const MoTechNetApi *api) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    EXPECT_NET(r, motech_net_api_valid(api));
    if (!motech_net_api_valid(api)) {
        return MOTECH_ERR_CONTRACT;
    }

    MoTechNetConfig bad = {MOTECH_NET_NONE, 0, 4, nullptr};
    EXPECT_NET(r, api->open(api->self, &bad) == MOTECH_ERR_INVALID);

    MoTechNetConfig cfg = {MOTECH_NET_LOOPBACK, 27960, 4, nullptr};
    EXPECT_NET(r, api->open(api->self, &cfg) == MOTECH_OK);
    EXPECT_NET(r, api->local_peer(api->self) != 0);

    MoTechNetPeerId peer = api->connect(api->self, "127.0.0.1", 27960);
    EXPECT_NET(r, peer != 0);

    MoTechNetEvent ev;
    EXPECT_NET(r, api->poll(api->self, &ev) == 1);
    EXPECT_NET(r, ev.kind == MOTECH_NET_EVENT_CONNECT && ev.peer == peer);

    const char payload[] = "motech-net";
    EXPECT_NET(r, api->send(api->self, peer, MOTECH_NET_RELIABLE, 7, payload, sizeof(payload)) ==
                      MOTECH_OK);
    EXPECT_NET(r, api->send(api->self, 0, MOTECH_NET_RELIABLE, 7, payload, sizeof(payload)) ==
                      MOTECH_ERR_INVALID);
    EXPECT_NET(r, api->send(api->self, peer, MOTECH_NET_RELIABLE, 7, payload,
                            MOTECH_NET_MAX_PACKET_BYTES + 1) == MOTECH_ERR_INVALID);

    EXPECT_NET(r, api->poll(api->self, &ev) == 1);
    EXPECT_NET(r, ev.kind == MOTECH_NET_EVENT_PACKET && ev.peer == peer);
    EXPECT_NET(r, ev.channel == MOTECH_NET_RELIABLE && ev.tick == 7);
    EXPECT_NET(r, ev.size == sizeof(payload) && ev.data != nullptr &&
                      memcmp(ev.data, payload, sizeof(payload)) == 0);

    MoTechNetStats st;
    EXPECT_NET(r, api->stats(api->self, &st) == MOTECH_OK);
    EXPECT_NET(r, st.peer_count >= 1 && st.bytes_sent >= sizeof(payload) &&
                      st.bytes_received >= sizeof(payload));
    EXPECT_NET(r, st.packet_loss >= 0.0f && st.packet_loss <= 1.0f);

    EXPECT_NET(r, api->disconnect(api->self, peer) == MOTECH_OK);
    EXPECT_NET(r, api->poll(api->self, &ev) == 1 && ev.kind == MOTECH_NET_EVENT_DISCONNECT);
    api->close(api->self);
    EXPECT_NET(r, api->local_peer(api->self) == 0);
    return r->failed == 0 ? MOTECH_OK : MOTECH_ERR_CONTRACT;
}
