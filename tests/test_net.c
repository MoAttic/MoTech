#include "check.h"
#include "motech/conformance.h"
#include "motech/net.h"
#include "motech/pack.h"
#include "ref_net.h"

static void test_sequence_order(void) {
    CHECK(!motech_net_sequence_newer(0, 0));
    CHECK(motech_net_sequence_newer(1, 0));
    CHECK(!motech_net_sequence_newer(0, 1));
    CHECK(motech_net_sequence_newer(0, 65535));
    CHECK(!motech_net_sequence_newer(65535, 0));
    CHECK(motech_net_sequence_newer(10, 65530));
    CHECK(!motech_net_sequence_newer(65530, 10));
}

static void test_loopback_and_broadcast(void) {
    RefNet *net = ref_net_create();
    CHECK(net != nullptr);
    MoTechNetApi api;
    ref_net_api(net, &api);
    CHECK(motech_net_api_valid(&api));

    MoTechNetApi broken = api;
    broken.poll = nullptr;
    CHECK(!motech_net_api_valid(&broken));
    CHECK(!motech_net_api_valid(nullptr));

    MoTechNetConfig bad = {MOTECH_NET_NONE, 0, 4, nullptr};
    CHECK_EQ(api.open(api.self, &bad), MOTECH_ERR_INVALID);
    CHECK_EQ(api.local_peer(api.self), 0u);

    MoTechNetConfig cfg = {MOTECH_NET_LOOPBACK, 27960, 4, nullptr};
    CHECK_EQ(api.open(api.self, &cfg), MOTECH_OK);
    CHECK_EQ(api.local_peer(api.self), 1u);

    MoTechNetPeerId p1 = api.connect(api.self, "127.0.0.1", 27960);
    MoTechNetPeerId p2 = api.connect(api.self, "127.0.0.1", 27961);
    CHECK(p1 != 0 && p2 != 0 && p1 != p2);

    MoTechNetEvent ev;
    CHECK_EQ(api.poll(api.self, &ev), 1);
    CHECK_EQ(ev.kind, MOTECH_NET_EVENT_CONNECT);
    CHECK_EQ(ev.peer, p1);
    CHECK_EQ(api.poll(api.self, &ev), 1);
    CHECK_EQ(ev.kind, MOTECH_NET_EVENT_CONNECT);
    CHECK_EQ(ev.peer, p2);

    const char msg[] = "snap42";
    MoTechNetPeerId targets[] = {p1, p2};
    CHECK_EQ(motech_net_broadcast(&api, targets, 2, MOTECH_NET_SNAPSHOT, 42, msg, sizeof(msg)),
             MOTECH_OK);
    CHECK_EQ(motech_net_broadcast(&api, targets, 2, MOTECH_NET_SNAPSHOT, 42, msg,
                                  MOTECH_NET_MAX_PACKET_BYTES + 1),
             MOTECH_ERR_INVALID);

    CHECK_EQ(api.poll(api.self, &ev), 1);
    CHECK_EQ(ev.kind, MOTECH_NET_EVENT_PACKET);
    CHECK_EQ(ev.peer, p1);
    CHECK_EQ(ev.channel, MOTECH_NET_SNAPSHOT);
    CHECK_EQ(ev.tick, 42u);
    CHECK_EQ(ev.size, sizeof(msg));
    CHECK_STR((const char *)ev.data, "snap42");

    CHECK_EQ(api.poll(api.self, &ev), 1);
    CHECK_EQ(ev.peer, p2);

    MoTechNetStats st;
    CHECK_EQ(api.stats(api.self, &st), MOTECH_OK);
    CHECK_EQ(st.peer_count, 2u);
    CHECK_EQ(st.bytes_sent, sizeof(msg) * 2u);
    CHECK_EQ(st.bytes_received, sizeof(msg) * 2u);

    CHECK_EQ(api.disconnect(api.self, p1), MOTECH_OK);
    CHECK_EQ(api.disconnect(api.self, p1), MOTECH_ERR_NOT_FOUND);
    CHECK_EQ(api.poll(api.self, &ev), 1);
    CHECK_EQ(ev.kind, MOTECH_NET_EVENT_DISCONNECT);
    CHECK_EQ(ev.peer, p1);

    api.close(api.self);
    CHECK_EQ(api.local_peer(api.self), 0u);
    ref_net_destroy(net);
}

static void test_manifest_hook(void) {
    RefNet *net = ref_net_create();
    MoTechNetApi api;
    ref_net_api(net, &api);
    MoTechNetConfig cfg = {MOTECH_NET_LOOPBACK, 27960, 4, nullptr};
    CHECK_EQ(api.open(api.self, &cfg), MOTECH_OK);
    MoTechNetPeerId good = api.connect(api.self, "127.0.0.1", 27960);
    MoTechNetPeerId evil = api.connect(api.self, "127.0.0.1", 27961);
    CHECK(good != 0 && evil != 0);

    MoTechDigest mine;
    MoTechDigest theirs;
    motech_pack_sha256("pack one", 8, &mine);
    motech_pack_sha256("pack two", 8, &theirs);
    CHECK_EQ(MOTECH_NET_MANIFEST_BYTES, sizeof(mine.bytes));

    CHECK_EQ(motech_net_manifest_verify(mine.bytes, mine.bytes, sizeof(mine.bytes)), MOTECH_OK);
    CHECK_EQ(motech_net_manifest_verify(mine.bytes, theirs.bytes, sizeof(theirs.bytes)),
             MOTECH_ERR_VERSION);
    CHECK_EQ(motech_net_manifest_verify(mine.bytes, mine.bytes, 31), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_net_manifest_verify(mine.bytes, mine.bytes, 33), MOTECH_ERR_FORMAT);
    CHECK_EQ(motech_net_manifest_verify(nullptr, mine.bytes, 32), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_manifest_verify(mine.bytes, nullptr, 32), MOTECH_ERR_INVALID);

    /* a peer with the same content stays, a peer with other content is disconnected */
    CHECK_EQ(motech_net_manifest_accept(&api, good, mine.bytes, mine.bytes, 32), MOTECH_OK);
    CHECK_EQ(motech_net_manifest_accept(&api, evil, mine.bytes, theirs.bytes, 32),
             MOTECH_ERR_VERSION);
    CHECK_EQ(api.disconnect(api.self, evil), MOTECH_ERR_NOT_FOUND); /* already gone */
    CHECK_EQ(api.disconnect(api.self, good), MOTECH_OK);
    CHECK_EQ(motech_net_manifest_accept(&api, 0, mine.bytes, mine.bytes, 32), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_net_manifest_accept(nullptr, good, mine.bytes, mine.bytes, 32),
             MOTECH_ERR_INVALID);

    /* announce goes out on the reliable channel */
    MoTechNetPeerId peers[] = {api.connect(api.self, "127.0.0.1", 27962)};
    CHECK_EQ(motech_net_manifest_announce(&api, peers, 1, 7, mine.bytes), MOTECH_OK);
    CHECK_EQ(motech_net_manifest_announce(&api, peers, 1, 7, nullptr), MOTECH_ERR_INVALID);
    api.close(api.self);
    ref_net_destroy(net);
}

static void test_conformance_net(void) {
    RefNet *net = ref_net_create();
    MoTechNetApi api;
    ref_net_api(net, &api);
    MoTechConformance rep;
    motech_conformance_init(&rep, nullptr, nullptr);
    CHECK_EQ(motech_conformance_net(&rep, &api), MOTECH_OK);
    CHECK_EQ(rep.failed, 0u);
    CHECK(rep.passed > 0u);
    ref_net_destroy(net);
}

int main(void) {
    test_begin();
    test_sequence_order();
    test_loopback_and_broadcast();
    test_manifest_hook();
    test_conformance_net();
    return test_finish();
}
