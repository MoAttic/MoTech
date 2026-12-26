#include "base.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { SOCKET_BUFFER_BYTES = 1 << 20 };

static constexpr uint64_t NS_PER_SECOND = 1000000000;

/** A socket address of either family. */
typedef union NativeAddress {
    struct sockaddr any;
    struct sockaddr_in v4;
    struct sockaddr_in6 v6;
} NativeAddress;

int motech_netudp_system_start(void) {
    struct timespec now;
    return clock_gettime(CLOCK_MONOTONIC, &now) == 0 ? MOTECH_OK : MOTECH_ERR_IO;
}

void motech_netudp_system_stop(void) {
}

int motech_netudp_random(void *out, size_t size) {
#ifdef __ANDROID__
    arc4random_buf(out, size); /* it cannot fail, and getentropy needs Android 9 */
    return MOTECH_OK;
#else
    return getentropy(out, size) == 0 ? MOTECH_OK : MOTECH_ERR_IO;
#endif
}

uint64_t motech_netudp_clock_ns([[maybe_unused]] void *self) {
    struct timespec now = {0};
    (void)clock_gettime(CLOCK_MONOTONIC, &now); /* an open checked that this clock works */
    return (uint64_t)now.tv_sec * NS_PER_SECOND + (uint64_t)now.tv_nsec;
}

/** Converts an address record for the system and returns its size. */
static socklen_t to_native(const MoTechNetAddress *address, NativeAddress *out) {
    memset(out, 0, sizeof(*out));
    if (address->family == MOTECH_NET_FAMILY_IPV4) {
        out->v4.sin_family = AF_INET;
        out->v4.sin_port = htons(address->port);
        memcpy(&out->v4.sin_addr, address->bytes, sizeof(out->v4.sin_addr));
        return sizeof(out->v4);
    }
    out->v6.sin6_family = AF_INET6;
    out->v6.sin6_port = htons(address->port);
    out->v6.sin6_scope_id = address->scope;
    memcpy(&out->v6.sin6_addr, address->bytes, sizeof(out->v6.sin6_addr));
    return sizeof(out->v6);
}

/** Converts an address of the system to the canonical record. */
static MoTechNetAddress from_native(const NativeAddress *native) {
    MoTechNetAddress address = {0};
    if (native->any.sa_family == AF_INET) {
        address.family = MOTECH_NET_FAMILY_IPV4;
        address.port = ntohs(native->v4.sin_port);
        memcpy(address.bytes, &native->v4.sin_addr, sizeof(native->v4.sin_addr));
        return address;
    }
    address.family = MOTECH_NET_FAMILY_IPV6;
    address.port = ntohs(native->v6.sin6_port);
    address.scope = IN6_IS_ADDR_LINKLOCAL(&native->v6.sin6_addr) ? native->v6.sin6_scope_id : 0;
    memcpy(address.bytes, &native->v6.sin6_addr, sizeof(native->v6.sin6_addr));
    return address;
}

/** Sets the options of a new socket and binds it. */
static int prepare(int handle, uint32_t family, uint16_t port) {
    const int on = 1;
    const int buffer = SOCKET_BUFFER_BYTES;
    int flags = fcntl(handle, F_GETFL);
    if (flags < 0 || fcntl(handle, F_SETFL, (int)((uint32_t)flags | (uint32_t)O_NONBLOCK)) != 0 ||
        fcntl(handle, F_SETFD, FD_CLOEXEC) != 0) {
        return MOTECH_ERR_IO;
    }
    int rc = family == MOTECH_NET_FAMILY_IPV6
                 ? setsockopt(handle, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on))
                 : setsockopt(handle, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    if (rc != 0 || setsockopt(handle, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof(buffer)) != 0 ||
        setsockopt(handle, SOL_SOCKET, SO_SNDBUF, &buffer, sizeof(buffer)) != 0) {
        return MOTECH_ERR_IO;
    }
    MoTechNetAddress local = {.family = (uint8_t)family, .port = port};
    NativeAddress native;
    socklen_t size = to_native(&local, &native);
    return bind(handle, &native.any, size) == 0 ? MOTECH_OK : MOTECH_ERR_IO;
}

int motech_netudp_socket_open(NetudpSocket *out, uint32_t family, uint16_t port) {
    int handle = socket(family == MOTECH_NET_FAMILY_IPV6 ? AF_INET6 : AF_INET, SOCK_DGRAM, 0);
    if (handle < 0) {
        return MOTECH_ERR_IO;
    }
    int rc = prepare(handle, family, port);
    if (rc != MOTECH_OK) {
        (void)close(handle);
        return rc;
    }
    *out = (NetudpSocket){.handle = handle, .family = family};
    return MOTECH_OK;
}

void motech_netudp_socket_close(NetudpSocket *used) {
    if (used->family != MOTECH_NET_FAMILY_NONE) {
        (void)close((int)used->handle);
    }
    *used = (NetudpSocket){0};
}

int motech_netudp_socket_address(const NetudpSocket *used, MoTechNetAddress *out) {
    NativeAddress native = {0};
    socklen_t size = sizeof(native);
    if (getsockname((int)used->handle, &native.any, &size) != 0) {
        return MOTECH_ERR_IO;
    }
    *out = from_native(&native);
    return MOTECH_OK;
}

/** True for the errors of a socket that takes the datagram later. Systems may give two one value.
 */
static bool is_busy(int code) {
    static const int busy[] = {EAGAIN, EWOULDBLOCK, ENOBUFS, EINTR};
    for (size_t i = 0; i < sizeof busy / sizeof busy[0]; i++) {
        if (code == busy[i]) {
            return true;
        }
    }
    return false;
}

/** Sends one datagram to an address of the system. */
static int send_native(const NetudpSocket *used, const NativeAddress *to, socklen_t to_size,
                       NetudpSpan data) {
    ssize_t sent = sendto((int)used->handle, data.data, data.size, 0, &to->any, to_size);
    if (sent >= 0) {
        return MOTECH_OK;
    }
    return is_busy(errno) ? MOTECH_ERR_FULL : MOTECH_ERR_IO;
}

int motech_netudp_socket_send(const NetudpSocket *used, const MoTechNetAddress *to,
                              NetudpSpan data) {
    NativeAddress native;
    socklen_t size = to_native(to, &native);
    return send_native(used, &native, size, data);
}

/** Writes the target that reaches every host on the link of an interface address. */
static bool link_target(const struct ifaddrs *link, uint32_t family, uint16_t port,
                        MoTechNetAddress *out) {
    static const uint8_t all_nodes[] = {0xFF, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    const struct sockaddr *address = link->ifa_addr;
    if ((link->ifa_flags & IFF_UP) == 0u || address == nullptr) {
        return false;
    }
    NativeAddress native = {0};
    if (family == MOTECH_NET_FAMILY_IPV4) {
        const struct sockaddr *broadcast = link->ifa_broadaddr;
        if (address->sa_family != AF_INET || (link->ifa_flags & IFF_BROADCAST) == 0u ||
            broadcast == nullptr) {
            return false;
        }
        memcpy(&native.v4, broadcast, sizeof(native.v4));
        *out = from_native(&native);
        out->port = port;
        return true;
    }
    if (address->sa_family != AF_INET6 || (link->ifa_flags & IFF_MULTICAST) == 0u) {
        return false;
    }
    memcpy(&native.v6, address, sizeof(native.v6));
    if (!IN6_IS_ADDR_LINKLOCAL(&native.v6.sin6_addr)) {
        return false;
    }
    const char *name = link->ifa_name;
    uint32_t scope = name != nullptr ? if_nametoindex(name) : 0;
    if (scope == 0) {
        return false; /* the link went away since the list was made */
    }
    *out = (MoTechNetAddress){.family = MOTECH_NET_FAMILY_IPV6, .port = port, .scope = scope};
    memcpy(out->bytes, all_nodes, sizeof(all_nodes));
    return true;
}

int motech_netudp_socket_send_lan(const NetudpSocket *used, uint16_t port, NetudpSpan data) {
    struct ifaddrs *links = nullptr;
    if (getifaddrs(&links) != 0) {
        return MOTECH_ERR_IO;
    }
    int result = MOTECH_ERR_NOT_FOUND;
    for (const struct ifaddrs *link = links; link != nullptr; link = link->ifa_next) {
        MoTechNetAddress target;
        if (!link_target(link, used->family, port, &target)) {
            continue;
        }
        int rc = motech_netudp_socket_send(used, &target, data);
        result = result == MOTECH_OK ? MOTECH_OK : rc;
    }
    freeifaddrs(links);
    return result;
}

int motech_netudp_socket_receive(const NetudpSocket *used, uint8_t *out, size_t capacity,
                                 MoTechNetAddress *from, size_t *size) {
    NativeAddress native = {0};
    socklen_t native_size = sizeof(native);
    ssize_t got = recvfrom((int)used->handle, out, capacity, 0, &native.any, &native_size);
    if (got < 0) {
        return 0; /* nothing waits, or the report of an earlier send that no host took */
    }
    *from = from_native(&native);
    *size = (size_t)got;
    return 1;
}
