<!-- motech:generated, do not edit by hand -->
[Prev](character_doll.md) | [Up](../../Home.md) | [Next](character_rig.md)

# character_pack

The characters of a pack. motech/pack_envelope.h reads the envelope, and this reader adds the list characters to the lists of the game, which reads its own.

- Module: `character`
- Header: `include/motech/character_pack.h`
- Source: `src/character/character_pack.c`

## Types

- `MoTechPackPreview`: Turns, scales and moves the view of the head and the chest.
- `MoTechPackCharacter`: Holds its entry in the envelope. A path that the entry leaves out is empty. preview_model is a second model on the same rig, which the menus show in place of model, and preview_clips is a motech.clips/1 document for it. Without them the menus show model and its own clips.
- `MoTechCharacterPack`: Holds the name of the pack and its characters in the order of the file.

## Functions

- `motech_character_pack_read`: Fills the pack from the bytes of a motech.pack/1 document. lists names those of the game beside characters. A character that breaks a rule is hidden alone.
- `motech_character_pack_free`: Frees the characters and empties the struct.
- `motech_character_pack_file`: Writes data/<pack>/<character>/<file>, where rig.json, clips.json and the optional select_exit.json stand.

---

## Related

- Module: `character`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
  - [pack_envelope](../pack/pack_envelope.md)
  - [vfs](../pack/vfs.md)
- Used By: none
