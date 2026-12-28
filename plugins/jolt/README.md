# Jolt Physics plugin

The default Physics plugin of MoTech. It runs [Jolt Physics](https://github.com/jrouwe/JoltPhysics) 5.7.0 behind `motech/physics.h` and offers every capability of the contract.

## Use

```c
MoTechJolt *jolt = nullptr;
int rc = motech_jolt_create(&jolt);
const MoTechPhysicsApi *api = motech_jolt_api(jolt);
```

Register the table under `MOTECH_PLUGIN_PHYSICS`. A game never includes this header anywhere else.

## Debris and ragdolls

Both go through the contract, so a game needs no Jolt call. `motech/debris.h` throws pieces and culls what left the level or fell asleep. The `ragdoll_*` slots of `motech/physics.h` create, pose, drive and destroy an articulated body. A game with no physics plugin has no table, and every debris call refuses it.

## Build

```sh
cmake -S plugins/jolt -B build-jolt -DMOTECH_SOURCE_DIR=/path/to/motech
cmake --build build-jolt
ctest --test-dir build-jolt --output-on-failure
```

It needs a C23 and a C++20 compiler. The build fetches Jolt at a pinned commit. Built alone with `SHARED_SOURCES` in the environment, it takes the source from that folder, where it lies once for every build. To build offline, set `FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS` to a local copy.

## Contacts and steps

A resting contact may stay 3 mm deep, so a thin limb does not sink into a floor and a game pads no collider. A tick splits into the `collision_steps` of the config, which the game derives from its tick rate. The plugin has no bound of its own. Long steps let bones pass a floor: test ragdolls at 30 ticks per second with 2. A body with `fast` 1 is swept, ragdoll bones included. Set it on every bone that can be thrown. A loose body falls asleep only after no point of it moved faster than `rest_speed` for `rest_seconds`, so a box that rocks on its edge falls flat first.

Each joint keeps the range of its anatomy from `motech/ragdoll_anatomy.h`. The cone of a ball leans to the middle of its range, so a hip reaches far to the front and little to the back. The engine alone lets a hard hit push a joint far past its range. After each step the plugin stops a bone that is more than 3 degrees outside and turns it back, together with all that hangs on it. What it went out in that step is taken back at once. A bone that starts outside eases in within a few steps. The rest of the ragdoll takes the push back, so its momentum and its angular momentum stay as they were, and a stop never adds energy. No turn presses a bone deeper into the level or takes one through it. Where the level leaves the body no room to give way, the limb turns alone, the body turns around it, or the level moves the whole ragdoll away by up to 3 cm without giving it speed. A limb that starts more than 20 degrees outside turns alone, so the body does not jerk.

The bones of a new ragdoll pass through each other. `ragdoll_contacts` names the pairs that stop at each other, and never a bone and its parent, which meet at their joint. Name no pair that is in each other at that moment, or the step drives it apart. The pairs are part of a saved state and of its hash.

## Scratch memory

A step works in one block that the world takes at its creation: 16 MiB, or more when `max_bodies` can ask for more, so a step within the limits never goes to the heap. `motech_jolt_scratch` reads the block size, the peak use and the count of heap fallbacks.

## Rollback

The engine leaves the friction, bounce, damping, mass, collision mask and motor strength out of its own saved state, so the plugin saves and restores them itself. A saved state holds the engine state and the description of every body and joint. A restore removes what did not exist at that tick and builds again what did, under the same ids and in the same order. A game may go back to a tick before a death, and another machine may take the state into an empty match with the same level meshes.

A restore is all or nothing. A state carries a digest of its bytes, and every record and every field of the engine section is checked before the world changes, so a cut, damaged or altered state is refused and the world keeps its bits. The digest catches damage and is no proof of who made a state.

Meshes are content and are not saved. `mesh_destroy` refuses a mesh that a live body uses. A state that needs a missing mesh is refused before the world changes.

## Limits

- Friction of two bodies is the root of their product, and bounce is the larger of both.
- The engine evens out the masses of a ragdoll, so a push on a bone may differ slightly from impulse over mass.
- `threads` of the config sets how many threads share a step with 64 or more awake bodies. The caller steps fewer alone. The result has the same bits for every count. Create and destroy plugins on one thread.
- Equal bits need the same build of this plugin on every machine of a match.
- `body_set_state` cancels a `body_move` that still waits for its step, so the body stays where it was set.

The plugin refuses inputs that would overflow or hang the float math:

- A body position, move target, mesh vertex or ray origin beyond 1e7 on any axis, and a ray longer than 1e7.
- A mass outside 1e-6 to 1e12, a shape extent outside 1e-4 to 1e6, or a friction above 1e6.
- A gravity component, `max_speed`, `max_spin` or `max_kick` above 1e6.
- A joint anchor more than 1e6 from the center of its body.
- A motor frequency outside 0.001 Hz to 1e6 Hz, or a damping ratio above 1e6.
- An impulse point more than 1e6 from the center of mass.
