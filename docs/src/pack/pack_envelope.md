<!-- motech:generated, do not edit by hand -->
[Prev](pack_cues.md) | [Up](../../Home.md) | [Next](pack_install.md)

# pack_envelope

The envelope of a pack, motech.pack/1. Its content is an object of named lists. The reader knows none of them: a title names its lists and reads them with motech/json.h.

- Module: `pack`
- Header: `include/motech/pack_envelope.h`
- Source: `src/pack/pack_envelope.c`

## Types

- `MoTechPackLists`: Names them for one read.
- `MoTechPackEnvelope`: Holds the name of the pack, its open document and the node of its content.

## Functions

- `motech_pack_envelope_read`: Fills the envelope from the bytes of a motech.pack/1 document. Every list of the content may be left out, and the title says whether it needs one.
- `motech_pack_envelope_close`: Frees the nodes of the document and empties the struct.

---

## Related

- Module: `pack`
- Uses:
  - [pack_fault](../../include/motech/pack_fault.md)
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [json](json.md)
  - [vfs](vfs.md)
- Used By:
  - [character_pack](../character/character_pack.md)
