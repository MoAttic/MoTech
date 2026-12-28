#ifndef MOTECH_NETUDP_NATIVE_ADDRESS_H
#define MOTECH_NETUDP_NATIVE_ADDRESS_H

#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include "motech/net.h"

/* The address records of the two socket files. Both systems name the same fields. */

/** A socket address of either family. */
typedef union NativeAddress {
    struct sockaddr any;
    struct sockaddr_in v4;
    struct sockaddr_in6 v6;
} NativeAddress;

/** Converts an address record for the system and returns its size. */
static inline size_t to_native(const MoTechNetAddress *address, NativeAddress *out) {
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
static inline MoTechNetAddress from_native(const NativeAddress *native) {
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

#endif
