<!-- motech:generated, do not edit by hand -->
[Prev](glb.md) | [Up](../../Home.md) | [Next](json_place.md)

# json

The strict reader of the JSON documents of a pack. It takes nodes from the caller and allocates nothing. A document with a repeated member, an escape in a member name, a number that is not finite or bytes after its value is refused. The text MUST outlive the document.

- Module: `pack`
- Header: `include/motech/json.h`
- Source: `src/pack/json.c`

## Types

- `MoTechJsonKind`: Names the seven kinds of the format, true and false being one.
- `MoTechJsonNode`: Names the bytes of the value and where its next sibling stands. In an object each value follows the string node of its name.
- `MoTechJson`: Ties the nodes to the text they name.
- `MoTechJsonRoom`: Says where the nodes go and how many fit.
- `MoTechJsonMembers`: Lists those it must have first and then those it may have.

## Functions

- `motech_json_read`: Fills the nodes in the order of the text and writes the document.
- `motech_json_member`: Returns the node of the value with that name.
- `motech_json_item`: Returns the node of the item at the index.
- `motech_json_is`: Returns whether the node is there and has the kind.
- `motech_json_count`: Returns the number of items or members.
- `motech_json_number`: Writes the value of a number node.
- `motech_json_bool`: Writes true or false.
- `motech_json_text`: Writes the string in UTF-8, its escapes read, and one NUL byte.
- `motech_json_has_only`: Returns true for an object with every required member and no unknown one.

---

## Related

- Module: `pack`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [pack_envelope](pack_envelope.md)
