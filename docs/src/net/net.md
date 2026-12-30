<!-- motech:generated, do not edit by hand -->
[Prev](loopback.md) | [Up](../../Home.md) | [Next](../pack/achievement.md)

# net

Layer 1 of netplay: the Network plugin contract. It moves bytes between addresses and knows nothing about ticks, seats or games. Backends plug in behind one table. The loopback backend below serves tests and the seats of a listen host, and external backends serve sockets. A backend that leaves the process MUST encrypt every packet of a peer.

- Module: `net`
- Header: `include/motech/net.h`
- Source: `src/net/net.c`

## Types

- `MoTechNetRole`: Tells a backend whether to listen for peers or to connect to one host.
- `MoTechNetChannel`: `UNRELIABLE` delivers a datagram at most once in any order. `SEQUENCED` delivers a datagram at most once and drops one that is older than the newest delivered. `RELIABLE` delivers every message once and in order.
- `MoTechNetFamily`: Names IPv4, IPv6, the loopback backend, or every host on the local links.
- `MoTechNetAddress`: Holds the family, the port in host order, the IPv6 scope and the address bytes in network order. IPv4 uses the first 4 bytes and `LOOPBACK` uses the first byte as an endpoint index.
- `MoTechNetOptions`: `IPV4` and `IPV6` open one socket each. `OPEN_MATCH` lets anyone join without a passphrase.
- `MoTechNetConfig`: Sets the role, the options, the local port, the peer limit and the passphrase. A socket backend runs the CPace password exchange with the passphrase and derives one key pair per peer from it. With `OPEN_MATCH` it runs the same exchange with an empty passphrase.
- `MoTechNetEventKind`: `CONNECT` names a peer that proved the passphrase and `DISCONNECT` ends a peer. `PACKET` carries a payload of a peer. `UNCONNECTED` carries a datagram of an address without a peer.
- `MoTechNetReason`: `REMOTE` means the other side disconnected and gave the code of the event. `PASSPHRASE` means the password exchange failed. `LIMITED` means the host refuses more attempts for now.
- `MoTechNetEvent`: Carries the kind, the peer, the channel and the end reason with the code of the remote side. It also carries the arrival time on the clock of the transport, the source address and a payload view.
- `MoTechNetStats`: Reports bytes and datagrams in both directions, refused datagrams and live peers.
- `MoTechNetPeerStats`: Reports the smoothed round trip time, the arrival jitter, the loss ratio, the bytes in both directions and the arrival time of the last datagram.
- `MoTechNetCaps`: `ENCRYPTED` seals every packet of a peer, `DISCOVERY` accepts the LAN target, `IN_PROCESS` never leaves the process.
- `MoTechNetApi`: open and close bound every other call. connect starts a join and writes the new peer id, and `CONNECT` or `DISCONNECT` then reports its outcome. disconnect hands `code` to the remote side. send queues one payload. send_unconnected sends one plain datagram, which carries discovery only. poll writes one event and returns 1, or returns 0 when none waits. clock_ns is the monotonic clock of every receive time. local_address reports the bound address of a family.
- `MoTechNetLoopbackConfig`: Sets the seed, the one way latency and jitter, and the odds of loss, duplication and reordering per 10000 datagrams.
- `MoTechNetLoopback`: Connects its endpoints through a simulated link on a virtual clock.

## Functions

- `motech_net_address_parse`: Accepts IPv4 or IPv6 text with an optional port, such as "192.0.2.1:27960" or "[2001:db8::1]:27960". A numeric scope follows a percent sign. Without a port it uses `default_port`.
- `motech_net_address_format`: Writes a terminated text that motech_net_address_parse reads back to the same record.
- `motech_net_address_equal`: Returns true when every byte of both records is equal.
- `motech_net_api_check`: Returns MOTECH_OK when the size prefix, every callback and the capabilities are right.
- `motech_net_stats_write`: Writes the counters and the number of peers and keeps the table header of the caller.
- `motech_net_sequence_newer`: Returns true when `a` is newer than `b`.
- `motech_net_digest_equal`: Returns true when all bytes are equal.
- `motech_net_cookie_make`: Writes the 128 bit SipHash 2-4 of the address and of the epoch that `now_ns` falls in.
- `motech_net_cookie_verify`: Returns true when the cookie matches the address in the current or the previous epoch.
- `motech_net_loopback_create`: Writes a network at time 0 with every endpoint closed.
- `motech_net_loopback_destroy`: Frees the network with all queued datagrams. A null network is ignored.
- `motech_net_loopback_api`: Writes a table with the capabilities `IN_PROCESS` and `DISCOVERY`.
- `motech_net_loopback_advance`: Adds `elapsed_ns` to the time that clock_ns reports and makes due datagrams ready.

---

## Related

- Module: `net`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
- Used By:
  - [conformance](../core/conformance.md)
  - [loopback](loopback.md)
  - [session](../session/session.md)
