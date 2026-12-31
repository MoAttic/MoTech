<!-- motech:generated, do not edit by hand -->
[Prev](tick.md) | [Up](../../Home.md) | [Next](../cursor/cursor.md)

# utf8

The stored form of a logical string, such as a name or a label. Its bytes are UTF-8 and pass through unchanged. How a title draws or saves them is code of that title. motech_guard holds this boundary with its rule boundary.utf8-passthrough.

- Module: `contracts`
- Header: `include/motech/utf8.h`
- Source: `src/core/utf8.c`

## Types

- `MoTechUtf8`: Names utf8_size bytes of UTF-8 that belong to the caller. It needs no terminator.

## Functions

- `motech_utf8_valid`: Returns true for whole characters as RFC 3629 encodes them, and for no bytes at all.
- `motech_utf8_view`: Writes a view of the same bytes. Nothing is converted, trimmed or normalized.
- `motech_utf8_copy`: Writes every byte of the text and one NUL byte.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By: none
