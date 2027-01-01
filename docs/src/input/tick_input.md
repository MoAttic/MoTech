<!-- motech:generated, do not edit by hand -->
[Prev](input.md) | [Up](../../Home.md) | [Next](../installer/browse.md)

# tick_input

The tick input commit: the poll thread records button levels at its own rate and the simulation thread commits one snapshot per tick. A simulation MUST read its buttons from that snapshot alone. No call waits for a lock.

- Module: `input`
- Header: `include/motech/tick_input.h`
- Source: `src/input/tick_input.c`

## Types

- `MoTechTickInput`: A window runs from one commit to the next. pressed_in_window and released_in_window hold every button that went down or up in it, held_now every button that is down at the commit and active_in_window every button of held_now or pressed_in_window. So a click shorter than a tick is in pressed_in_window and active_in_window of one tick and in neither of the next.
- `MoTechTickAccumulator`: Carries them from one poll thread to one simulation thread.

## Functions

- `motech_tick_input_create`: Returns an accumulator with every button up and tick 0 next, or null without memory.
- `motech_tick_input_destroy`: Releases its memory. A null accumulator is ignored.
- `motech_tick_input_record`: A level other than the one recorded last is a press or a release of the running window. The same level again adds nothing, so a poll loop records every button on every poll and an event loop records every event as it arrives.
- `motech_tick_input_commit`: Writes the snapshot of every edge recorded before this call and not yet committed, then starts the next window with the held buttons kept. The rate gives fixed_dt, so a rate change applies from the commit that names it and tick counts on.

---

## Related

- Module: `input`
- Uses:
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
- Used By: none
