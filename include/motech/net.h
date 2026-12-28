#ifndef MOTECH_NET_H
#define MOTECH_NET_H

#include <stddef.h>
#include <stdint.h>

#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module Layer 1 of netplay: the Network plugin contract. It moves bytes between addresses and
 * knows nothing about ticks, seats or games. Backends plug in behind one table. The loopback
 * backend below serves tests and the seats of a listen host, and external backends serve sockets. A
 * backend that leaves the process MUST encrypt every packet of a peer.
 */

typedef uint32_t MoTechNetPeerId; /* 0 is invalid */

/* The largest datagram a backend puts on the wire, as UDP payload bytes. It fits the smallest IPv6
 * path without a split. */
#define MOTECH_NET_MAX_PACKET_BYTES 1200u
/* The part of a datagram a backend may use for its header, packet counter and seal. */
#define MOTECH_NET_OVERHEAD_BYTES 40u
/* The largest payload of one send on a datagram channel, or of one connectionless datagram. */
#define MOTECH_NET_MAX_PAYLOAD_BYTES (MOTECH_NET_MAX_PACKET_BYTES - MOTECH_NET_OVERHEAD_BYTES)
/* The largest message on the reliable channel. The backend splits it into chunks. */
#define MOTECH_NET_MAX_MESSAGE_BYTES 65536u
#define MOTECH_NET_PASSPHRASE_MIN_BYTES 4u
#define MOTECH_NET_PASSPHRASE_MAX_BYTES 128u

/**
 * The role of an open transport.
 * @behavior Tells a backend whether to listen for peers or to connect to one host.
 * @invariant MOTECH_NET_NONE is 0 and open refuses it.
 */
typedef enum MoTechNetRole {
    MOTECH_NET_NONE = 0,
    MOTECH_NET_HOST,
    MOTECH_NET_CLIENT
} MoTechNetRole;

/**
 * The delivery promise of a send.
 * @behavior `UNRELIABLE` delivers a datagram at most once in any order. `SEQUENCED` delivers a
 * datagram at most once and drops one that is older than the newest delivered. `RELIABLE` delivers
 * every message once and in order.
 * @invariant A loss on one channel never delays another. A backend refuses unknown values with
 * MOTECH_ERR_INVALID.
 */
typedef enum MoTechNetChannel {
    MOTECH_NET_UNRELIABLE = 0,
    MOTECH_NET_SEQUENCED,
    MOTECH_NET_RELIABLE
} MoTechNetChannel;

/**
 * The address family of a record.
 * @behavior Names IPv4, IPv6, the loopback backend, or every host on the local links.
 * @invariant LAN is valid only as the target of send_unconnected. The backend then sends an IPv4
 * broadcast and an IPv6 link local multicast.
 */
typedef enum MoTechNetFamily {
    MOTECH_NET_FAMILY_NONE = 0,
    MOTECH_NET_FAMILY_IPV4 = 1,
    MOTECH_NET_FAMILY_IPV6 = 2,
    MOTECH_NET_FAMILY_LOOPBACK = 3,
    MOTECH_NET_FAMILY_LAN = 4
} MoTechNetFamily;

/* The bytes of the longest address and of a digest that two sides compare. */
constexpr size_t MOTECH_NET_ADDRESS_BYTES = 16;
constexpr size_t MOTECH_NET_DIGEST_BYTES = 32;

/**
 * One network address.
 * @behavior Holds the family, the port in host order, the IPv6 scope and the address bytes in
 * network order. IPv4 uses the first 4 bytes and `LOOPBACK` uses the first byte as an endpoint
 * index.
 * @invariant The record is 24 bytes with no padding. Unused bytes, the unused scope and reserved
 * are 0, so two equal addresses have equal bytes.
 */
typedef struct MoTechNetAddress {
    uint8_t family; /* MoTechNetFamily */
    uint8_t reserved;
    uint16_t port;
    uint32_t scope;
    uint8_t bytes[MOTECH_NET_ADDRESS_BYTES];
} MoTechNetAddress;

/**
 * Reads a numeric address.
 * @behavior Accepts IPv4 or IPv6 text with an optional port, such as "192.0.2.1:27960" or
 * "[2001:db8::1]:27960". A numeric scope follows a percent sign. Without a port it uses
 * `default_port`.
 * @invariant A name or any other text returns MOTECH_ERR_FORMAT and writes nothing.
 */
[[nodiscard]] int motech_net_address_parse(const char *text, uint16_t default_port,
                                           MoTechNetAddress *out);
/**
 * Writes an address as text.
 * @behavior Writes a terminated text that motech_net_address_parse reads back to the same record.
 * @invariant A buffer that is too small returns MOTECH_ERR_FULL and writes nothing. A null
 * argument and a record that the parser cannot produce, such as a `LOOPBACK` or `LAN` one, return
 * MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_net_address_format(const MoTechNetAddress *address, char *text,
                                            size_t size);
/**
 * Compares two addresses.
 * @behavior Returns true when every byte of both records is equal.
 * @invariant A null argument gives false.
 */
[[nodiscard]] bool motech_net_address_equal(const MoTechNetAddress *a, const MoTechNetAddress *b);

/**
 * The option bits of a config.
 * @behavior `IPV4` and `IPV6` open one socket each. `OPEN_MATCH` lets anyone join without a
 * passphrase.
 * @invariant An open with neither family is refused by a socket backend. OPEN_MATCH and a
 * passphrase exclude each other. Packets stay encrypted in both cases.
 */
typedef enum MoTechNetOptions : uint32_t {
    MOTECH_NET_OPTION_IPV4 = 1,
    MOTECH_NET_OPTION_IPV6 = 2,
    MOTECH_NET_OPTION_OPEN_MATCH = 4
} MoTechNetOptions;

/**
 * The settings of an open transport.
 * @behavior Sets the role, the options, the local port, the peer limit and the passphrase. A socket
 * backend runs the CPace password exchange with the passphrase and derives one key pair per peer
 * from it. With `OPEN_MATCH` it runs the same exchange with an empty passphrase.
 * @invariant max_peers is at least 1. Port 0 lets a client take any free port and is refused for a
 * host. A socket backend refuses a passphrase outside the length bounds and refuses a config with
 * neither a passphrase nor OPEN_MATCH. The passphrase is not logged and is not read after open.
 */
typedef struct MoTechNetConfig {
    MoTechTableHeader table;
    uint32_t role;    /* MoTechNetRole */
    uint32_t options; /* MoTechNetOptions bits */
    uint32_t max_peers;
    uint16_t port;
    uint16_t passphrase_size;
    const char *passphrase MOTECH_COUNTED_BY(passphrase_size);
} MoTechNetConfig;

/**
 * The kinds of poll event.
 * @behavior `CONNECT` names a peer that proved the passphrase and `DISCONNECT` ends a peer.
 * `PACKET` carries a payload of a peer. `UNCONNECTED` carries a datagram of an address without a
 * peer.
 * @invariant No PACKET arrives before the CONNECT or after the DISCONNECT of its peer.
 */
typedef enum MoTechNetEventKind {
    MOTECH_NET_EVENT_CONNECT = 1,
    MOTECH_NET_EVENT_DISCONNECT,
    MOTECH_NET_EVENT_PACKET,
    MOTECH_NET_EVENT_UNCONNECTED
} MoTechNetEventKind;

/**
 * Why a peer ended.
 * @behavior `REMOTE` means the other side disconnected and gave the code of the event. `PASSPHRASE`
 * means the password exchange failed. `LIMITED` means the host refuses more attempts for now.
 * @invariant NONE is 0 and appears only on events other than DISCONNECT.
 */
typedef enum MoTechNetReason {
    MOTECH_NET_REASON_NONE = 0,
    MOTECH_NET_REASON_LOCAL,
    MOTECH_NET_REASON_REMOTE,
    MOTECH_NET_REASON_TIMEOUT,
    MOTECH_NET_REASON_PASSPHRASE,
    MOTECH_NET_REASON_LIMITED,
    MOTECH_NET_REASON_FULL,
    MOTECH_NET_REASON_VERSION
} MoTechNetReason;

/**
 * One received event.
 * @behavior Carries the kind, the peer, the channel and the end reason with the code of the remote
 * side. It also carries the arrival time on the clock of the transport, the source address and a
 * payload view.
 * @invariant The caller zeroes the record before poll. data stays valid until the next poll or
 * close. A payload arrives decrypted and authenticated, except for UNCONNECTED.
 */
typedef struct MoTechNetEvent {
    uint32_t kind; /* MoTechNetEventKind */
    MoTechNetPeerId peer;
    uint32_t channel; /* MoTechNetChannel */
    uint32_t reason;  /* MoTechNetReason */
    uint32_t code;
    uint32_t reserved;
    uint64_t receive_ns;
    MoTechNetAddress address;
    const void *data MOTECH_SIZED_BY(size);
    size_t size;
} MoTechNetEvent;

/**
 * The counters of a whole transport.
 * @behavior Reports bytes and datagrams in both directions, refused datagrams and live peers.
 * @invariant The caller sets the size prefix. The byte counters include the overhead of the
 * backend.
 */
typedef struct MoTechNetStats {
    MoTechTableHeader table;
    uint64_t bytes_sent;
    uint64_t bytes_received;
    uint64_t packets_sent;
    uint64_t packets_received;
    uint64_t packets_refused; /* bad seal, replay, bad cookie or bad size */
    uint32_t peer_count;
    uint32_t reserved;
} MoTechNetStats;

/**
 * The link quality of one peer.
 * @behavior Reports the smoothed round trip time, the arrival jitter, the loss ratio, the bytes in
 * both directions and the arrival time of the last datagram.
 * @invariant The caller sets the size prefix. packet_loss is from 0 to 1. last_receive_ns is on the
 * clock of the transport.
 */
typedef struct MoTechNetPeerStats {
    MoTechTableHeader table;
    float rtt_ms;
    float jitter_ms;
    float packet_loss;
    uint32_t reserved;
    uint64_t bytes_sent;
    uint64_t bytes_received;
    uint64_t last_receive_ns;
} MoTechNetPeerStats;

/**
 * What a backend offers.
 * @behavior `ENCRYPTED` seals every packet of a peer, `DISCOVERY` accepts the LAN target,
 * `IN_PROCESS` never leaves the process.
 * @invariant A backend that is not IN_PROCESS must be ENCRYPTED. motech_net_api_check enforces it.
 */
typedef enum MoTechNetCaps : uint32_t {
    MOTECH_NET_CAP_ENCRYPTED = 1,
    MOTECH_NET_CAP_DISCOVERY = 2,
    MOTECH_NET_CAP_IN_PROCESS = 4
} MoTechNetCaps;

/**
 * The Network plugin table.
 * @behavior open and close bound every other call. connect starts a join and writes the new peer
 * id, and `CONNECT` or `DISCONNECT` then reports its outcome. disconnect hands `code` to the remote
 * side. send queues one payload. send_unconnected sends one plain datagram, which carries discovery
 * only. poll writes one event and returns 1, or returns 0 when none waits. clock_ns is the
 * monotonic clock of every receive time. local_address reports the bound address of a family.
 * @invariant No call blocks. An unknown peer returns MOTECH_ERR_NOT_FOUND, a payload above the
 * limit of its channel returns MOTECH_ERR_INVALID and a full queue returns MOTECH_ERR_FULL. A
 * backend allocates no peer slot before the remote address returned a cookie, and it never answers
 * an unknown address with more bytes than it received.
 */
typedef struct MoTechNetApi {
    MoTechTableHeader table;
    void *self;
    uint32_t capabilities; /* MoTechNetCaps bits */
    uint32_t reserved;
    int (*open)(void *self, const MoTechNetConfig *config);
    void (*close)(void *self);
    int (*connect)(void *self, const MoTechNetAddress *address, MoTechNetPeerId *out);
    int (*disconnect)(void *self, MoTechNetPeerId peer, uint32_t code);
    int (*send)(void *self, MoTechNetPeerId peer, uint32_t channel, const void *data, size_t size);
    int (*send_unconnected)(void *self, const MoTechNetAddress *to, const void *data, size_t size);
    int (*poll)(void *self, MoTechNetEvent *out);
    int (*stats)(void *self, MoTechNetStats *out);
    int (*peer_stats)(void *self, MoTechNetPeerId peer, MoTechNetPeerStats *out);
    int (*local_address)(void *self, uint32_t family, MoTechNetAddress *out);
    uint64_t (*clock_ns)(void *self);
} MoTechNetApi;

/**
 * Checks a Network plugin table.
 * @behavior Returns MOTECH_OK when the size prefix, every callback and the capabilities are right.
 * @invariant Returns the refusals of motech_table_check, or MOTECH_ERR_CONTRACT on a null callback,
 * on an unknown capability and on a backend that is neither IN_PROCESS nor ENCRYPTED.
 */
[[nodiscard]] int motech_net_api_check(const MoTechNetApi *api);
/**
 * Answers the stats call of a backend from its own counters.
 * @behavior Writes the counters and the number of peers and keeps the table header of the caller.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument and the refusals of motech_table_check.
 * A refused call writes nothing.
 */
[[nodiscard]] int motech_net_stats_write(const MoTechNetStats *counters, uint32_t peer_count,
                                         MoTechNetStats *out);
/**
 * Compares two 16 bit sequence numbers across the wrap.
 * @behavior Returns true when `a` is newer than `b`.
 * @invariant Equal numbers give false.
 */
[[nodiscard]] bool motech_net_sequence_newer(uint16_t a, uint16_t b);
/**
 * Compares two 32 byte digests.
 * @behavior Returns true when all bytes are equal.
 * @invariant The time does not depend on where the bytes differ. A null argument gives false.
 */
[[nodiscard]] bool motech_net_digest_equal(const uint8_t a[MOTECH_NET_DIGEST_BYTES],
                                           const uint8_t b[MOTECH_NET_DIGEST_BYTES]);

#define MOTECH_NET_COOKIE_BYTES 16u
#define MOTECH_NET_COOKIE_SECRET_BYTES 16u
#define MOTECH_NET_COOKIE_EPOCH_NS 8000000000ull

/**
 * Makes the stateless cookie of an address.
 * @behavior Writes the 128 bit SipHash 2-4 of the address and of the epoch that `now_ns` falls in.
 * @invariant Equal inputs give equal cookies. The host keeps no memory of the address. No argument
 * may be null.
 */
void motech_net_cookie_make(const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES],
                            const MoTechNetAddress *address, uint64_t now_ns,
                            uint8_t cookie[MOTECH_NET_COOKIE_BYTES]);
/**
 * Verifies a returned cookie.
 * @behavior Returns true when the cookie matches the address in the current or the previous epoch.
 * @invariant The comparison time does not depend on the bytes.
 */
[[nodiscard]] bool motech_net_cookie_verify(const uint8_t secret[MOTECH_NET_COOKIE_SECRET_BYTES],
                                            const MoTechNetAddress *address, uint64_t now_ns,
                                            const uint8_t cookie[MOTECH_NET_COOKIE_BYTES]);

/**
 * The link faults of the loopback backend.
 * @behavior Sets the seed, the one way latency and jitter, and the odds of loss, duplication and
 * reordering per 10000 datagrams.
 * @invariant Equal configs and equal calls give equal deliveries. The odds are at most 10000. The
 * reliable channel resends through the same faults.
 */
typedef struct MoTechNetLoopbackConfig {
    MoTechTableHeader table;
    uint64_t seed;
    uint32_t latency_us;
    uint32_t jitter_us;
    uint32_t loss_per_10000;
    uint32_t duplicate_per_10000;
    uint32_t reorder_per_10000;
    uint32_t endpoint_count;
} MoTechNetLoopbackConfig;

/**
 * An in process network.
 * @behavior Connects its endpoints through a simulated link on a virtual clock.
 * @invariant It opens no socket and reads no system clock.
 */
typedef struct MoTechNetLoopback MoTechNetLoopback;

/**
 * Creates an in process network.
 * @behavior Writes a network at time 0 with every endpoint closed.
 * @invariant Returns MOTECH_ERR_INVALID on odds above 10000 and on an endpoint count outside 1 to
 * 256, MOTECH_ERR_NOMEM without memory, or the refusal of motech_table_check.
 */
[[nodiscard]] int motech_net_loopback_create(const MoTechNetLoopbackConfig *config,
                                             MoTechNetLoopback **out);
/**
 * Destroys an in process network.
 * @behavior Frees the network with all queued datagrams. A null network is ignored.
 * @invariant Every table taken from the network is invalid afterwards.
 */
void motech_net_loopback_destroy(MoTechNetLoopback *network);
/**
 * The transport table of one endpoint.
 * @behavior Writes a table with the capabilities `IN_PROCESS` and `DISCOVERY`.
 * @invariant An endpoint out of range or a null argument returns MOTECH_ERR_INVALID. The endpoint
 * refuses a passphrase, because it runs no password exchange.
 */
[[nodiscard]] int motech_net_loopback_api(MoTechNetLoopback *network, uint32_t endpoint,
                                          MoTechNetApi *out);
/**
 * Moves the virtual clock.
 * @behavior Adds `elapsed_ns` to the time that clock_ns reports and makes due datagrams ready.
 * @invariant The clock moves only through this call and stops at UINT64_MAX. A datagram due at
 * that last time still arrives.
 */
void motech_net_loopback_advance(MoTechNetLoopback *network, uint64_t elapsed_ns);

#endif
