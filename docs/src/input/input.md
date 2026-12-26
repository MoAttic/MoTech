<!-- motech:generated, do not edit by hand -->
[Prev](../gpu/gpu_soft.md) | [Up](../../Home.md) | [Next](../interp/interp.md)

# input

Native input: the Input plugin contract and the action and axis map. A backend MUST report motion as raw device deltas.

- Module: `input`
- Header: `include/motech/input.h`
- Source: `src/input/input.c`

## Types

- `MoTechInputDevice`: Names the device that raised an event.
- `MoTechInputEventType`: Names whether an event is a button, an axis or a motion.
- `MoTechInputEvent`: Carries the type, the device, the code and the value or the deltas.
- `MoTechInputApi`: Hands out the pending events one at a time through poll.
- `MoTechInputSource`: Names a control by device, event type and code.
- `MoTechInputMap`: Turns events from sources into the state of named actions and axes.

## Functions

- `motech_input_create`: Returns an empty input map, or nullptr on failure.
- `motech_input_destroy`: Frees the map.
- `motech_input_define_action`: Adds a named digital action.
- `motech_input_define_axis`: Adds a named analog axis, limited to -1..1 when clamp_unit is nonzero.
- `motech_input_find_action`: Returns the id of the action, or MOTECH_ERR_NOT_FOUND, also for a null argument.
- `motech_input_find_axis`: Returns the id of the axis, or MOTECH_ERR_NOT_FOUND, also for a null argument.
- `motech_input_bind_action`: Adds the source to the bindings of the action.
- `motech_input_rebind_action`: Replaces the bindings of the action with one source. A held action goes up with a release edge.
- `motech_input_clear_action`: Drops every binding of the action. A held action goes up with a release edge.
- `motech_input_bind_axis`: Adds a source to an axis with a scale and a dead zone.
- `motech_input_rebind_axis`: Drops all bindings of the axis, then binds the single source.
- `motech_input_clear_axis`: Drops every binding of the axis.
- `motech_input_begin_frame`: Resets the pressed and released edges and the motion sums.
- `motech_input_handle_event`: Updates the actions and axes bound to the source of the event.
- `motech_input_action_down`: Returns true while the action is held: a bound source has a value of at least 0.5 in magnitude. An unknown action gives false.
- `motech_input_action_pressed`: Returns true when the action went down this frame.
- `motech_input_action_released`: Returns true when the action went up this frame.
- `motech_input_axis_value`: Returns the sum of the contributions of the bound sources.
- `motech_input_state_part`: Fills a part that saves, restores and hashes every value and every binding.

---

## Related

- Module: `input`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [state](../core/state.md)
- Used By:
  - [config](../core/config.md)
  - [console](../core/console.md)
  - [engine](../core/engine.md)
  - [tick](../core/tick.md)
  - [touch](../touch/touch.md)
