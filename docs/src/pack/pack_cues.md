<!-- motech:generated, do not edit by hand -->
[Prev](pack_archive.md) | [Up](../../Home.md) | [Next](pack_envelope.md)

# pack_cues

The sounds of a pack, read from motech.cues/1. The game names the kinds of owner it knows and the cues of each, since those belong to its rules. The reader plays nothing.

- Module: `pack`
- Header: `include/motech/pack_cues.h`
- Source: `src/pack/pack_cues.c`

## Types

- `MoTechCueKind`: Lists the names of its cues. Those it must answer for stand first. The rest are lines that an owner may have, and its chance and cooldown say how often it speaks them.
- `MoTechCueOwner`: Names the owner and holds how often it speaks a line.
- `MoTechCueRow`: Holds the sound file and how it is played. An owner may have more rows for one cue.
- `MoTechCueTable`: Holds the owners and the rows, both in the order of the file.
- `MoTechCueSource`: Holds the document, the id of its pack and the kinds that the game knows.

## Functions

- `motech_pack_cues_read`: Fills the table from a motech.cues/1 document. A fault that belongs to one owner hides that owner alone.
- `motech_pack_cues_free`: Frees both lists and empties the struct.
- `motech_pack_cues_owner`: Returns the owner of the kind with the id.
- `motech_pack_cues_next`: Returns the first row at or after from that plays the cue for the owner.
- `motech_pack_cues_fault`: Returns the reason that the reader found first.

---

## Related

- Module: `pack`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vfs](vfs.md)
- Used By: none
