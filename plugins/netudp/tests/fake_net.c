#include "fake_net.h"

#include "base.h"

#include <stdlib.h>
#include <string.h>

enum { FAKE_SOCKETS = 64, FAKE_QUEUE = 1024, FAKE_FIRST_PORT = 40000 };

/** One datagram that waits in a socket. */
typedef struct FakeDatagram {
    struct FakeDatagram *next;
    MoTechNetAddress from;
    size_t size;
    uint8_t bytes[];
} FakeDatagram;

/** One bound socket with its queue. */
typedef struct FakeSocket {
    uint32_t family; /* NONE when free */
    uint16_t port;
    FakeDatagram *head;
    FakeDatagram *tail;
    uint32_t count;
} FakeSocket;

static FakeSocket g_sockets[FAKE_SOCKETS];
/* An hour after its start, as on a machine that runs, so a time can be moved back by a timeout. */
static uint64_t g_now_ns = 3600000000000;
static uint64_t g_random = 0x9E3779B97F4A7C15ull;
static uint16_t g_next_port = FAKE_FIRST_PORT;
static bool g_link = true;
static uint8_t g_drop_kind;
static uint32_t g_drops;

void fake_net_advance(uint64_t elapsed_ns) {
    g_now_ns += elapsed_ns;
}

void fake_net_link(bool present) {
    g_link = present;
}

void fake_net_drop(uint8_t kind, uint32_t count) {
    g_drop_kind = kind;
    g_drops = count;
}

uint32_t fake_net_drops_left(void) {
    return g_drops;
}

int motech_netudp_system_start(void) {
    return MOTECH_OK;
}

void motech_netudp_system_stop(void) {
}

/* A fixed stream, so a failure repeats. Each draw differs, as nonces and keys must. */
int motech_netudp_random(void *out, size_t size) {
    uint8_t *bytes = out;
    for (size_t i = 0; i < size; i++) {
        g_random = g_random * 6364136223846793005ull + 1442695040888963407ull;
        bytes[i] = (uint8_t)(g_random >> 56);
    }
    return MOTECH_OK;
}

uint64_t motech_netudp_clock_ns([[maybe_unused]] void *self) {
    return g_now_ns;
}

/** The socket that holds a port of one family, or nullptr. */
static FakeSocket *holder(uint32_t family, uint16_t port) {
    for (int i = 0; i < FAKE_SOCKETS; i++) {
        if (g_sockets[i].family == family && g_sockets[i].port == port) {
            return &g_sockets[i];
        }
    }
    return nullptr;
}

/** The loopback address of a family at a port. */
static MoTechNetAddress loopback(uint32_t family, uint16_t port) {
    MoTechNetAddress address = {.family = (uint8_t)family, .port = port};
    if (family == MOTECH_NET_FAMILY_IPV6) {
        address.bytes[15] = 1;
    } else {
        address.bytes[0] = 127;
        address.bytes[3] = 1;
    }
    return address;
}

int motech_netudp_socket_open(NetudpSocket *out, uint32_t family, uint16_t port) {
    while (port == 0) {
        port = g_next_port++;
        port = holder(family, port) == nullptr ? port : 0;
    }
    if (holder(family, port) != nullptr) {
        return MOTECH_ERR_IO;
    }
    for (int i = 0; i < FAKE_SOCKETS; i++) {
        if (g_sockets[i].family == MOTECH_NET_FAMILY_NONE) {
            g_sockets[i] = (FakeSocket){.family = family, .port = port};
            *out = (NetudpSocket){.handle = i, .family = family};
            return MOTECH_OK;
        }
    }
    return MOTECH_ERR_IO;
}

void motech_netudp_socket_close(NetudpSocket *used) {
    if (used->family != MOTECH_NET_FAMILY_NONE) {
        FakeSocket *socket = &g_sockets[used->handle];
        while (socket->head != nullptr) {
            FakeDatagram *next = socket->head->next;
            free(socket->head);
            socket->head = next;
        }
        *socket = (FakeSocket){0};
    }
    *used = (NetudpSocket){0};
}

int motech_netudp_socket_address(const NetudpSocket *used, MoTechNetAddress *out) {
    *out =
        (MoTechNetAddress){.family = (uint8_t)used->family, .port = g_sockets[used->handle].port};
    return MOTECH_OK;
}

/** Puts one datagram into the queue of a socket. */
static void deliver(FakeSocket *to, const MoTechNetAddress *from, NetudpSpan data) {
    if (to->count == FAKE_QUEUE) {
        return;
    }
    FakeDatagram *datagram = malloc(sizeof(FakeDatagram) + data.size);
    if (datagram == nullptr) {
        return;
    }
    *datagram = (FakeDatagram){.from = *from, .size = data.size};
    if (data.size > 0) {
        memcpy(datagram->bytes, data.data, data.size);
    }
    if (to->head == nullptr) {
        to->head = datagram;
    } else {
        to->tail->next = datagram;
    }
    to->tail = datagram;
    to->count++;
}

int motech_netudp_socket_send(const NetudpSocket *used, const MoTechNetAddress *to,
                              NetudpSpan data) {
    if (g_drops > 0 && data.size > 0 && data.data[0] == g_drop_kind) {
        g_drops--;
        return MOTECH_OK; /* lost on the way, as the sender cannot tell */
    }
    MoTechNetAddress local = loopback(to->family, to->port);
    FakeSocket *target = holder(to->family, to->port);
    if (target != nullptr && memcmp(local.bytes, to->bytes, sizeof(local.bytes)) == 0) {
        MoTechNetAddress from = loopback(used->family, g_sockets[used->handle].port);
        deliver(target, &from, data);
    }
    return MOTECH_OK;
}

int motech_netudp_socket_send_lan(const NetudpSocket *used, uint16_t port, NetudpSpan data) {
    if (!g_link) {
        return MOTECH_ERR_NOT_FOUND;
    }
    FakeSocket *target = holder(used->family, port);
    if (target != nullptr) {
        MoTechNetAddress from = loopback(used->family, g_sockets[used->handle].port);
        deliver(target, &from, data);
    }
    return MOTECH_OK;
}

int motech_netudp_socket_receive(const NetudpSocket *used, uint8_t *out, size_t capacity,
                                 MoTechNetAddress *from, size_t *size) {
    FakeSocket *socket = &g_sockets[used->handle];
    FakeDatagram *datagram = socket->head;
    if (datagram == nullptr) {
        return 0;
    }
    socket->head = datagram->next;
    socket->count--;
    *from = datagram->from;
    *size = datagram->size < capacity ? datagram->size : capacity;
    memcpy(out, datagram->bytes, *size);
    free(datagram);
    return 1;
}
