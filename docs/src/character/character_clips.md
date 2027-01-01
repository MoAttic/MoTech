<!-- motech:generated, do not edit by hand -->
[Prev](../audio/music_stack.md) | [Up](../../Home.md) | [Next](character_doll.md)

# character_clips

The bones and the moves of a pack character, read from motech.rig/1 and motech.clips/1. Places are in metres, right handed with y up, facing +z with the left hand at +x, as the files have them. A game that has another space turns them itself.

- Module: `character`
- Header: `include/motech/character_rig.h`
- Source: `src/character/character_clips.c`

## Types

- `MoTechRigJoint`: Holds the place and the turn of the joint in the space of its parent.
- `MoTechRigSocket`: Holds its place and its turn in the space of its joint.
- `MoTechRigNames`: Names the sockets and the joint masks that the rig must have and no other.
- `MoTechRig`: Holds the joints, parents first, and the sockets in the order of the asked names.
- `MoTechClip`: Says how long it is and where its keys are.
- `MoTechClips`: Holds every clip of the file, those with a number for a name too.
- `MoTechClipFiles`: Holds the document and the track file that it names.

## Functions

- `motech_rig_read`: Fills the rig from the bytes of a motech.rig/1 document with the sockets and the masks that the game names.
- `motech_rig_free`: Frees the joints and empties the rig.
- `motech_rig_joint`: Returns the index of the joint with the name.
- `motech_clips_tracks`: Writes the pack path that the member tracks names.
- `motech_clips_read`: Fills the clips from motech.clips/1 and its MTCL version 1 track file.
- `motech_clips_free`: Frees the clips and the keys and empties the struct.
- `motech_clips_find`: Returns the clip with the name.

---

## Related

- Module: `character`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
- Used By:
  - [character_doll](character_doll.md)
  - [character_rig](character_rig.md)
