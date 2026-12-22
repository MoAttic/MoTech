<!-- motech:generated, do not edit by hand -->
[Prev](../interp/interp.md) | [Up](../../Home.md) | [Next](../pack/manifest.md)

# net

The Network plugin contract: sessions, peers, channels, packets and stats.

- Module: `net`
- Header: `include/motech/net.h`
- Source: `src/net/net.c`

## Types

- `MoTechNetRole`: Identifies whether a session hosts, joins or runs in deterministic loopback.
- `MoTechNetChannel`: Selects unreliable datagrams, ordered reliable messages or state snapshots.
- `MoTechNetEventKind`: Distinguishes peer connect, peer disconnect and received packet events.
- `MoTechNetConfig`: Sets role, listen or target port, maximum peer slots and local label.
- `MoTechNetEvent`: Carries event kind, peer id, channel, simulation tick and payload view.
- `MoTechNetStats`: Reports round trip latency, packet loss ratio, byte counters and active peers.
- `MoTechNetApi`: Opens sessions, connects peers, sends typed packets and polls queued events.

## Functions

- `motech_net_api_valid`: Returns true only when api and every function pointer are non null.
- `motech_net_sequence_newer`: Returns true when sequence a is strictly newer than b in modular 16 bit order.
- `motech_net_broadcast`: Sends the payload to each valid peer and returns the first error encountered.
- `motech_net_manifest_verify`: Returns MOTECH_OK when the payload holds exactly the 32 bytes of `expected`, MOTECH_ERR_FORMAT when the payload size is wrong and MOTECH_ERR_VERSION on different content.
- `motech_net_manifest_announce`: Sends the 32 byte digest to each peer through motech_net_broadcast.
- `motech_net_manifest_accept`: Runs motech_net_manifest_verify and disconnects the peer when it fails.

---

## Related

- Module: `net`
- Uses: [status](../../include/motech/status.md)
- Used By: [conformance](../core/conformance.md)
