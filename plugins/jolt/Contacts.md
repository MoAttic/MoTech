# Jolt plugin: contacts and steps

## The list of a step

A world with `max_contacts` above 0 lists each pair of bodies that touched in the tick, sorted by their ids, with the same bits for every thread count. The pushes of all collision steps add up in `impulse`, so a body at rest shows its weight times the tick. A body with `fast` 1 that a sweep stops shows the push that this one hit needs. A `MOVED` body also tells of `FIXED` and `MOVED` ones, with an impulse of 0. A pair that is only near is not listed. The list is part of a saved state, and a world with a lower `max_contacts` refuses a state with more.

## Resting, joints and ragdolls

A resting contact may stay 3 mm deep, so a thin limb does not sink into a floor and a game pads no collider. A tick splits into the `collision_steps` of the config, which the game derives from its tick rate. The plugin has no bound of its own. Long steps let bones pass a floor: test ragdolls at 30 ticks per second with 2. A body with `fast` 1 is swept, ragdoll bones included. Set it on every bone that can be thrown. A loose body falls asleep only after no point of it moved faster than `rest_speed` for `rest_seconds`, so a box that rocks on its edge falls flat first.

Each joint keeps the range of its anatomy from `motech/ragdoll_anatomy.h`. The cone of a ball leans to the middle of its range, so a hip reaches far to the front and little to the back. The engine alone lets a hard hit push a joint far past its range. After each step the plugin stops a bone that is more than 3 degrees outside and turns it back, together with all that hangs on it. What it went out in that step is taken back at once. A bone that starts outside eases in within a few steps. The rest of the ragdoll takes the push back, so its momentum and its angular momentum stay as they were, and a stop never adds energy. No turn presses a bone deeper into the level or takes one through it. Where the level leaves the body no room to give way, the limb turns alone, the body turns around it, or the level moves the whole ragdoll away by up to 3 cm without giving it speed. A limb that starts more than 20 degrees outside turns alone, so the body does not jerk.

The bones of a new ragdoll pass through each other. `ragdoll_contacts` names the pairs that stop at each other, and never a bone and its parent, which meet at their joint. Name no pair that is in each other at that moment, or the step drives it apart. The pairs are part of a saved state and of its hash.
