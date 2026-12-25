[Up](Home)

# Netplay

One contract in three layers. Each layer is its own library and knows nothing about the one above it. The headers are the specification.

## Layers

- `motech_net` (`net.h`) moves bytes between addresses through the Network plugin table. The loopback backend is built in. The default socket backend is the `netudp` plugin in `plugins/netudp`, which builds on its own. A backend that leaves the process MUST encrypt every packet of a peer.
- `motech_session` (`session.h`) runs one match: handshake, participant map, steered clock, command bundles, one delta snapshot per peer and the world log.
- `motech_rollback` (`rollback.h`) is one preallocated tick ring that steps a title through its callbacks, and the pose ring for lag compensation.
- `motech_participant` (`participant.h`) and `motech_sim` (`sim.h`) define the move command, the controllers and what a title hands to netplay.

A peer is one connection, a seat is one local human on a peer and a participant is one actor that commands drive. A local human, a remote peer, a bot and a recorded demo fill the same command, so the simulation cannot tell them apart. See the Second Rule in [Architecture](Architecture).

## Tiers

A match runs one tier. A title supplies only the callbacks of the tiers it supports.

- `LOCKSTEP` waits for every command. Every machine steps the same world.
- `PREDICT` runs local participants ahead with `step_move` and corrects them from host snapshots. Only this tier takes late joins, snapshots and the world log.
- `ROLLBACK` guesses missing commands and resimulates when a guess was wrong.

`LOCKSTEP` and `ROLLBACK` take the state of the world from `MoTechSimOps.state`. It is the same kind of set that a GameMod gives the engine, so one list of parts serves both. A sound of a resimulated tick goes through `emit` with the tick of the step and is heard once.

A step of `LOCKSTEP` or `ROLLBACK` MUST give bit equal results on every platform. `motech_sim`, `motech_rollback` and the toy world build without fused multiply add.

## A title

1. Fill `MoTechSimOps`, and `MoTechReplicationOps` for `PREDICT`. Run `motech_conformance_sim` and `motech_conformance_controllers` on them in your CI.
2. Open a transport, create a session, join or host.
3. Create a tick ring with the same tier and rate.
4. Each frame pump the session. Each tick fill commands, store, advance and flush or publish.
5. A listen host binds its own seats through a loopback client that only submits commands and owns no second world.

A network client passes `motech_session_clock` as the engine clock.

## Proof

- `motech_conformance_run_all` checks the tick rate, participants, the tick ring, the session over loopback, one short soak and the controller rule on a built in toy world.
- `motech_conformance_netplay` plays a whole toy match and compares hashes, participant states, datagram sizes and bytes per peer.
- `motech_conformance_net_link` checks a Network backend on two endpoints.
- `build/tests/netplay_soak` plays every tier at loss 0, 2 and 10 percent and round trips of 20, 80 and 150 ms with four seats per peer. It prints one line with a state hash per run. Equal hashes on x86 and arm64 are the cross platform proof.
