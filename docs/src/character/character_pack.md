<!-- motech:generated, do not edit by hand -->
[Prev](character_doll.md) | [Up](../../Home.md) | [Next](character_rig.md)

# character_pack

The envelope of a pack, motech.pack/1, and the characters it lists. The other lists of the envelope hold rules of one game. The game names those it knows and reads them with motech/json.h itself.

- Module: `character`
- Header: `include/motech/character_pack.h`
- Source: `src/character/character_pack.c`

## Types

- `MoTechPackLists`: Names the members that a pack may have beside those of the engine.
- `MoTechPackPreview`: Turns, scales and moves the view of the head and the chest.
- `MoTechPackCharacter`: Holds its entry in the envelope. A character without a portrait has an empty path.
- `MoTechCharacterPack`: Holds the name of the pack and its characters in the order of the file.

## Functions

- `motech_character_pack_read`: Fills the pack from the bytes of a motech.pack/1 document. A character that breaks a rule is hidden alone. A list that the game names may be left out, and the game says whether it needs it.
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
  - [vfs](../pack/vfs.md)
- Used By: none
