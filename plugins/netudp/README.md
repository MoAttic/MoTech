# UDP Network plugin

The default Network plugin of MoTech. It runs real UDP sockets behind `motech/net.h` and offers the capabilities ENCRYPTED and DISCOVERY.

## Use

```c
MoTechNetUdp *transport = nullptr;
MoTechNetApi api;
int rc = motech_netudp_create(&transport);
rc = rc == MOTECH_OK ? motech_netudp_api(transport, &api) : rc;
```

Register the table under `MOTECH_PLUGIN_NET`. A game never includes this header anywhere else.

Open the table with `MOTECH_NET_OPTION_IPV4`, `MOTECH_NET_OPTION_IPV6` or both. Each family gets its own socket, and the IPv6 socket never takes IPv4 traffic. A family that the machine cannot open makes the open fail.

## Build

```sh
cmake -S plugins/netudp -B build-netudp -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-netudp
ctest --test-dir build-netudp --output-on-failure
```

It needs a C23 compiler and fetches nothing. On Android it needs API 26. The tests run on a network and a clock in memory (`tests/fake_net.c`) and open no socket. A change to a socket file is checked by hand, see `docs/HandProofs.md`.

## Join

1. The client sends a packet padded to 1200 bytes. The host answers with a 40 byte cookie packet and stores nothing.
2. The client returns the cookie with its CPace share. The host answers with its own share.
3. The client proves the key, then the host proves it. Both sides report the connection only after the proof of the other side.

The exchange is CPACE-X25519-SHA512 from draft-irtf-cfrg-cpace-21. The associated data of each side holds both roles, the wire version, the ABI version and the connection id. An open match runs the same exchange with an empty passphrase.

An address gets 5 failed exchanges per minute and all addresses together get 30. The host then answers LIMITED. An exchange that the client abandons counts as failed. One IPv6 network of 64 bits counts as one address.

## Packets

Every packet of a peer is sealed with ChaCha20-Poly1305 from RFC 8439. Each direction has its own key. The nonce is a 64 bit counter that never repeats, and a window of 960 packets refuses replays. The header, the frame and the seal take 40 bytes.

## Vendored library

`vendor/monocypher` is Monocypher 4.0.2, unchanged, under BSD-2-Clause or CC0-1.0. Its curve map reads 254 bits of a field element while CPace uses 255. `src/cpace.c` replaces an element with bit 254 set by its negative, which maps to the same point. The tests check this against the draft vectors.

## Limits

- A close sends the goodbye of each disconnected peer 5 more times and does not wait. A peer that loses every copy ends by its timeout. A close without a disconnect sends no goodbye.
- A poll loop gets a 0 after 1024 datagrams even when more wait, so a flood cannot hold the caller.
- Addresses are numeric. There is no name lookup, relay or hole punching.
- The passphrase guards the join. It does not hide the address or the size of packets.
- A host with several addresses in one network must be joined at the address that its system uses for replies.
