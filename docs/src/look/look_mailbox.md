<!-- motech:generated, do not edit by hand -->
[Prev](look.md) | [Up](../../Home.md) | [Next](../mailbox/mailbox.md)

# look_mailbox

Lock free sharing of a look between the threads of a game. Exactly one input thread owns the live look, exactly one simulation thread resets it and any thread reads it. No call waits for a lock, so a slow game tick never holds back a picture.

- Module: `look`
- Header: `include/motech/look_mailbox.h`
- Source: `src/look/look_mailbox.c`

## Types

- `MoTechLookMailbox`: Holds the latest published snapshot of the look and the latest reset.

## Functions

- `motech_look_mailbox_create`: Returns a mailbox that holds the zeroed look, or null without memory.
- `motech_look_mailbox_destroy`: Releases the memory of the mailbox. A null mailbox is ignored.
- `motech_look_mailbox_accept`: Writes a waiting reset into the look and sets reset to true. The input thread then drops the mouse counts and stick time it gathered before this call, which belong to the old view.
- `motech_look_mailbox_publish`: Publishes a copy of the look.
- `motech_look_mailbox_reset`: Posts the angles, with the pitch inside the limits of the tune, as a new generation. Every read from now on answers with that view until the input thread has published it.
- `motech_look_mailbox_read`: Writes the latest published look, or the reset that the input thread has not published yet. A tick passes the result to motech_look_consume.

---

## Related

- Module: `look`
- Uses:
  - [look](look.md)
  - [mailbox](../mailbox/mailbox.md)
- Used By: none
