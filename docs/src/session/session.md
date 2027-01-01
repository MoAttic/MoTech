<!-- motech:generated, do not edit by hand -->
[Prev](handshake.md) | [Up](../../Home.md) | [Next](session_play.md)

# session

Layer 2 of netplay: one match over a set of peers. It owns the handshake, the participant map, the steered clock, the command bundles, one delta snapshot per peer and the world log. A listen host joins its own seats through the loopback transport, so it runs no special path. The transports MUST outlive the session.

- Module: `session`
- Header: `include/motech/session.h`
- Source: `src/session/session.c`

## Types

- `MoTechMatchRules`: Holds the tier, the exact rate, the pack manifest digest and the digest of the title rules, such as edition and custom arena.
- `MoTechSessionConfig`: Sets the role, the rules, the transports, the callbacks and the limits. match_seed seeds the shared random record of every machine. snapshot_ticks is the number of ticks from one snapshot to the next. seat_mask names the local seats that join.
- `MoTechSessionReason`: Gives the menu one cause to show. `TRANSPORT` points to the MoTechNetReason in the detail of the event. `STARTED` refuses a late join in `LOCKSTEP` and `ROLLBACK`, whose worlds no peer can send. Such a match starts with the first flush of the host.
- `MoTechSessionEventKind`: `HOST_FOUND` answers a LAN query with a MoTechHostInfo. `JOINED` starts the match on a client and `REFUSED` ends its join. `PEER_JOINED` and `PEER_LEFT` name a peer. `PARTICIPANT` reports a changed record at a tick. `HASH` carries the state hash of a peer for a tick.
- `MoTechHostInfo`: Holds the address to join, the name, the player counts and whether the match digest and the pack digest equal the local ones.
- `MoTechSessionEvent`: Carries the kind, the peer slot, the reason with its detail, the tick and the value that the kind names.
- `MoTechMatchInfo`: Holds the exact rate, the seed, the tier, the own peer slot, the own participants, the live participants and the first tick to step.
- `MoTechEntityView`: Gives its identity, the states before and after the time and the blend from 0 to 1.

## Functions

- `motech_session_create`: Checks the config and every table and writes a session that is idle on a client and open for joins on a host.
- `motech_session_destroy`: Tells every peer `CLOSED` or `QUIT` and frees the session. A null session is ignored.
- `motech_session_query_lan`: Sends one LAN query on every transport with `DISCOVERY`. Answers arrive as `HOST_FOUND`.
- `motech_session_join`: Connects through one transport and runs the handshake. `JOINED` or `REFUSED` reports the end.
- `motech_session_drop`: Sends the reason and drops the peer. A client passes peer 0, the slot of the host.
- `motech_session_pump`: Polls every transport until it is empty, decodes each packet and moves the clock. The caller runs it once per rendered frame, before the engine advances.
- `motech_session_poll`: Writes one event and returns 1, or returns 0 when none waits.
- `motech_session_match`: Writes the current facts.
- `motech_session_assign`: Announces the record to every peer and makes it valid from `tick` on.
- `motech_session_release`: Announces the removal to every peer from `tick` on.
- `motech_session_clock`: Returns seconds that run up to 2 percent faster or slower than the base clock. The commands of a client then reach the host one to two ticks early. On a host it is the base clock.
- `motech_session_submit`: Takes the command of the tick it names and a view time. The seat saw remote participants at that time, at the end of the sampling interval of the tick.
- `motech_session_flush`: A `PREDICT` client sends one datagram with the last 2 to 8 commands of every seat, the more the higher the loss. In `LOCKSTEP` and `ROLLBACK` a client sends its commands of the tick and the host sends those of all participants. Both use the reliable channel, so none stays lost.
- `motech_session_command`: Writes the command of a participant for a tick.
- `motech_session_provide`: Stores the command for the broadcast of its tick.
- `motech_session_action_view`: Applies motech_action_view_time to a received timed command and the view time of its bundle.
- `motech_session_controller`: Writes a controller whose fill reads motech_session_command.
- `motech_session_send_hash`: Sends the hash to every peer, which receives it as a `HASH` event.
- `motech_session_publish`: Reads the live entities once and sends each due peer one snapshot as a delta against the last one that it acknowledged. The snapshot also carries the full state of the participants of that peer. An entity that does not fit gains priority until it does.
- `motech_session_owner_state`: Writes the newest state with its tick, for motech_rollback_reconcile.
- `motech_session_view_time`: Writes a time one to four snapshot intervals in the past, by the measured jitter. `alpha` is the part of a step since the last tick.
- `motech_session_entities`: Writes up to `capacity` views in rising id order and returns their count.
- `motech_session_log_append`: Sends the entry to every peer in order, and a late joiner gets it inside the baseline.
- `motech_session_peer_stats`: Writes the transport statistics of the peer.

---

## Related

- Module: `session`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [sim](../../include/motech/sim.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
  - [text](../core/text.md)
  - [net](../net/net.md)
  - [participant](../participant/participant.md)
- Used By:
  - [conformance](../core/conformance.md)
