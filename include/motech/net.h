#ifndef MOTECH_NET_H
#define MOTECH_NET_H

#include <stddef.h>
#include <stdint.h>

#include "motech/status.h"

/**
 * @module The Network plugin contract: sessions, peers, channels, packets and stats.
 */

typedef uint32_t MoTechNetPeerId; /* 0 is invalid */

#define MOTECH_NET_MAX_PACKET_BYTES 1400u

/**
 * Network session role.
 * @behavior Identifies whether a session hosts, joins or runs in deterministic loopback.
 * @invariant MOTECH_NET_NONE represents a closed session.
 */
typedef enum MoTechNetRole {
    MOTECH_NET_NONE = 0,
    MOTECH_NET_HOST,
    MOTECH_NET_CLIENT,
    MOTECH_NET_LOOPBACK
} MoTechNetRole;

/**
 * Delivery guarantee channel for a packet.
 * @behavior Selects unreliable datagrams, ordered reliable messages or state snapshots.
 * @invariant A plugin refuses unknown channel values with MOTECH_ERR_INVALID.
 */
typedef enum MoTechNetChannel {
    MOTECH_NET_UNRELIABLE = 0,
    MOTECH_NET_RELIABLE,
    MOTECH_NET_SNAPSHOT
} MoTechNetChannel;

/**
 * Network poll event kind.
 * @behavior Distinguishes peer connect, peer disconnect and received packet events.
 * @invariant Payload fields are populated only for MOTECH_NET_EVENT_PACKET.
 */
typedef enum MoTechNetEventKind {
    MOTECH_NET_EVENT_CONNECT = 1,
    MOTECH_NET_EVENT_DISCONNECT,
    MOTECH_NET_EVENT_PACKET
} MoTechNetEventKind;

/**
 * Session configuration passed to open.
 * @behavior Sets role, listen or target port, maximum peer slots and local label.
 * @invariant max_peers must be at least 1 for an open session.
 */
typedef struct MoTechNetConfig {
    MoTechNetRole role;
    uint16_t port;
    uint32_t max_peers;
    const char *address; /* host address for client mode, or nullptr */
} MoTechNetConfig;

/**
 * Received network event.
 * @behavior Carries event kind, peer id, channel, simulation tick and payload view.
 * @invariant data stays valid until the next poll or close call on the plugin.
 */
typedef struct MoTechNetEvent {
    MoTechNetEventKind kind;
    MoTechNetPeerId peer;
    MoTechNetChannel channel;
    uint64_t tick;
    const void *data;
    size_t size;
} MoTechNetEvent;

/**
 * Transport diagnostics snapshot.
 * @behavior Reports round trip latency, packet loss ratio, byte counters and active peers.
 * @invariant packet_loss stays within [0.0f, 1.0f].
 */
typedef struct MoTechNetStats {
    float rtt_ms;
    float packet_loss;
    uint64_t bytes_sent;
    uint64_t bytes_received;
    uint32_t peer_count;
} MoTechNetStats;

/**
 * Network plugin contract: transport agnostic session, peer messaging and polling.
 * @behavior Opens sessions, connects peers, sends typed packets and polls queued events.
 * @invariant Plugins never block the simulation tick inside send or poll.
 */
typedef struct MoTechNetApi {
    void *self;
    int (*open)(void *self, const MoTechNetConfig *cfg);
    void (*close)(void *self);
    MoTechNetPeerId (*connect)(void *self, const char *address, uint16_t port);
    int (*disconnect)(void *self, MoTechNetPeerId peer);
    int (*send)(void *self, MoTechNetPeerId peer, MoTechNetChannel channel, uint64_t tick,
                const void *data, size_t size);
    /* Returns 1 when an event was written to out, 0 when empty, or negative status. */
    int (*poll)(void *self, MoTechNetEvent *out);
    int (*stats)(void *self, MoTechNetStats *out);
    MoTechNetPeerId (*local_peer)(void *self);
} MoTechNetApi;

/**
 * Validates that a Network plugin table wires every required callback.
 * @behavior Returns true only when api and every function pointer are non null.
 * @invariant A valid table never dereferences a null function pointer on contract calls.
 */
bool motech_net_api_valid(const MoTechNetApi *api);

/**
 * Compares two 16 bit packet sequence numbers with wraparound safety.
 * @behavior Returns true when sequence a is strictly newer than b in modular 16 bit order.
 * @invariant Equal sequences always return false.
 */
bool motech_net_sequence_newer(uint16_t a, uint16_t b);

/**
 * Broadcasts one payload to a list of peers through a Network plugin.
 * @behavior Sends the payload to each valid peer and returns the first error encountered.
 * @invariant Oversized payloads or invalid channels are refused before any send call.
 */
int motech_net_broadcast(const MoTechNetApi *api, const MoTechNetPeerId *peers, size_t peer_count,
                         MoTechNetChannel channel, uint64_t tick, const void *data, size_t size);

/* Size in bytes of a pack manifest digest, the SHA-256 of motech_vfs_manifest. */
#define MOTECH_NET_MANIFEST_BYTES 32u

/**
 * Compares the manifest a peer announced with the local one.
 * @behavior Returns MOTECH_OK when the payload holds exactly the 32 bytes of `expected`,
 * MOTECH_ERR_FORMAT when the payload size is wrong and MOTECH_ERR_VERSION on different content.
 * @invariant The comparison time does not depend on where the bytes differ.
 */
int motech_net_manifest_verify(const uint8_t *expected, const void *data, size_t size);
/**
 * Announces the local manifest to peers on the reliable channel.
 * @behavior Sends the 32 byte digest to each peer through motech_net_broadcast.
 * @invariant Nothing is sent when the digest or the table is invalid.
 */
int motech_net_manifest_announce(const MoTechNetApi *api, const MoTechNetPeerId *peers,
                                 size_t peer_count, uint64_t tick, const uint8_t *manifest);
/**
 * Verifies the manifest of one peer and drops the peer on a mismatch.
 * @behavior Runs motech_net_manifest_verify and disconnects the peer when it fails.
 * @invariant A peer with different content never stays connected through this call.
 */
int motech_net_manifest_accept(const MoTechNetApi *api, MoTechNetPeerId peer,
                               const uint8_t *expected, const void *data, size_t size);

#endif
