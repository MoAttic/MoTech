#include "motech/net.h"

static bool channel_valid(MoTechNetChannel channel) {
    switch (channel) {
    case MOTECH_NET_UNRELIABLE:
    case MOTECH_NET_RELIABLE:
    case MOTECH_NET_SNAPSHOT:
        return true;
    default:
        return false;
    }
}

bool motech_net_api_valid(const MoTechNetApi *api) {
    return api != nullptr && api->open != nullptr && api->close != nullptr &&
           api->connect != nullptr && api->disconnect != nullptr && api->send != nullptr &&
           api->poll != nullptr && api->stats != nullptr && api->local_peer != nullptr;
}

bool motech_net_sequence_newer(uint16_t a, uint16_t b) {
    uint16_t diff = (uint16_t)(a - b);
    return diff != 0u && diff < 32768u;
}

int motech_net_broadcast(const MoTechNetApi *api, const MoTechNetPeerId *peers, size_t peer_count,
                         MoTechNetChannel channel, uint64_t tick, const void *data, size_t size) {
    if (!motech_net_api_valid(api) || !channel_valid(channel)) {
        return MOTECH_ERR_INVALID;
    }
    if ((peer_count > 0 && !peers) || (size > 0 && !data) || size > MOTECH_NET_MAX_PACKET_BYTES) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < peer_count; i++) {
        if (peers[i] == 0) {
            return MOTECH_ERR_INVALID;
        }
        int rc = api->send(api->self, peers[i], channel, tick, data, size);
        if (rc != MOTECH_OK) {
            return rc;
        }
    }
    return MOTECH_OK;
}
