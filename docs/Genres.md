[Up](Home)

# Genres

MoTech names no genre. A title brings the rules of its genre and passes plain values to the contracts. This page says which modules every title can use, which ones assume a body with limbs, and how a vehicle fits.

## Where code belongs

| Place | Holds | Test |
| --- | --- | --- |
| Engine contract | Values that a racer, a tank game, a puzzle and a shooter read in the same way | The names and the limits still fit when the title has no person, no weapon and no first person view |
| Optional module | Rules of one kind of body or match, linked by the titles that want them | A title that leaves it out links, runs and passes its conformance checks |
| Title | Tuning numbers, damage, ammunition, power ups, orders, radar art and camera feel | It only makes sense with the rules of that title |

- A public name of an engine contract MUST NOT need a weapon, a hand, a head or a player on foot.
- A file format of the engine MUST NOT require a list or a place that some genre does not have.
- An optional module is never a dependency of an engine contract.

## Modules that assume a body with limbs

A title without such bodies leaves these out. It links neither `motech_character` nor `motech_character_blend`, and its Physics plugin leaves `MOTECH_PHYSICS_CAP_RAGDOLL` out.

| Header | Assumes |
| --- | --- |
| `character_blend.h`, `death_handoff.h` | A skeleton that dies into a ragdoll, with feet and hands |
| `character_pack.h`, `character_doll.h`, `select_exit.h` | A roster of characters |
| `ragdoll.h`, `ragdoll_anatomy.h`, `ragdoll_profile.h` | Ragdolls of human joints |

`motech.rig/1` requires no socket, joint mask or body half. A title names those it needs to `motech_rig_read`.

`motech.pack/1` requires no list of a genre. Its `content` object holds named lists. A title names its lists to `motech_pack_envelope_read` of `motech_pack`, which refuses any other by name. A title with characters calls `motech_character_pack_read`, which adds the list `characters` to them.

## Values of a title

- Places and traits of a mode: the upper 16 bits of `traits` and `markers` belong to the title. A mode that needs a checkpoint or a depot sets a marker there. See [Game Modes](GameModes).
- Touch controls: `MoTechTouchLayout` is a list of up to 16 zones, each a stick, a drag or a button with a code of the title. `motech_touch_layout` writes a ready made list with one stick, one drag and four buttons.

## A vehicle with a turret

The hull and the turret turn apart, so they are two facts.

- Command: `yaw` and `pitch` of `MoTechMoveCmd` are where the participant aims, which is the wish for the turret. Two of the `axes` drive and turn the hull. `impulse` and `title` have room for an order to a squad.
- State: the pose of the hull and the angles of the turret are state of the title. A command never holds the heading of the hull.
- Limits: a turret that turns slower than the aim is a rule of the title. `MoTechLook` keeps the aim of the picture and `motech_look_reset` sets it.
- Picture: blend the hull with `motech_interp_pose`, since a hull also pitches and rolls on a slope. `MoTechInterpTransform` holds a yaw alone. Blend the turret with `motech_interp_angle`.
- Drive: a `MOVED` body with `overlap` gives an arcade drive. A `FREE` one with a wheel on each `SLIDER`, driven to a place as a spring, gives a sprung one. The title writes the handling.
- Body: a `COMPOUND` of boxes and hulls is the hull, and each part names its surface, such as its armour. A turret is a second body on a `HINGE` that a drive turns to the aim. The two never touch each other.
- Ramming and crushing: `contacts` lists every pair that touched in a step, always in the same order. `speed` tells how hard they met and `impulse` how much weight pushes. The title turns both into damage.
- Breaking the level: give each part that can break a mesh of its own in `MoTechSceneGeometry` and hide it with `set_mesh_shown`. The rest keeps its baked light, which was baked with the part in place. Pieces that fly are instances, up to `limits.instances` of the renderer.
- Netplay: `MoTechEntityClass` sends a turret angle as `MOTECH_FIELD_TURN`. A broken building is one entry of the world log, which a late peer gets in the baseline.
- Navigation: bake one mesh for each agent size. Give `MoTechNavQuery` the size, the area costs and the polygons that a broken building closes. Save the closed set as a state part.
