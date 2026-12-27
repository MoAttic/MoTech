<!-- motech:generated, do not edit by hand -->
[Prev](../look/look_mailbox.md) | [Up](../../Home.md) | [Next](../mouse_to_stick/mouse_to_stick.md)

# mailbox

Lock free sharing of one small value between the threads of a game. Exactly one thread publishes and any thread reads. No call waits for a lock, so a slow reader never holds back the writer.

- Module: `mailbox`
- Header: `include/motech/mailbox.h`
- Source: `src/mailbox/mailbox.c`

## Types

- `MoTechMailbox`: Holds whole copies of the value for readers on any thread.

## Functions

- `motech_mailbox_create`: Returns a mailbox of values of the size that holds a copy of the initial one.
- `motech_mailbox_destroy`: Releases the memory of the mailbox. A null mailbox is ignored.
- `motech_mailbox_publish`: Publishes a copy of the value.
- `motech_mailbox_read`: Writes a copy of the latest published value.

---

## Related

- Module: `mailbox`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [look_mailbox](../look/look_mailbox.md)
