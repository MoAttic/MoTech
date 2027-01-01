<!-- motech:generated, do not edit by hand -->
[Prev](picture_clock.md) | [Up](../../Home.md) | [Next](profiler.md)

# plugin

The versioned plugin ABI, the size prefix of every growable table, the exact tick rate and the registry that holds one plugin per kind. A reader MUST check the prefix of a table before any other member.

- Module: `contracts`
- Header: `include/motech/plugin.h`
- Source: `src/core/plugin.c`

## Types

- `MoTechTableHeader`: Tells a reader how many bytes the builder of the table knew and for which ABI.
- `MoTechTickRate`: Holds a rate such as 60000 ticks in 1001 seconds with no rounding.
- `MoTechPluginKind`: Names the slot a plugin fills in the registry.
- `MoTechPluginInfo`: Carries the kind, the ABI version it was built for, a stable name and its table.
- `MoTechPluginRegistry`: Holds the registered plugins by kind.

## Functions

- `motech_table_check`: Returns MOTECH_OK when the table was built for a compatible ABI and holds at least `required` bytes. The required size is the size of the table in ABI 1.0.
- `motech_tick_rate_valid`: Returns true when both integers and the rate they give are in range.
- `motech_tick_rate_equal`: Returns true when both rates are valid and give the same number of ticks per second. So 60 in 1 second equals 120 in 2 seconds.
- `motech_tick_rate_time_ns`: Returns the nanoseconds from tick 0 to the start of `tick`, rounded up.
- `motech_tick_rate_tick_at`: Returns the last tick whose start time is at or before `time_ns`.
- `motech_tick_rate_hz`: Returns the ticks per second.
- `motech_abi_compatible`: Returns true when a plugin built for `plugin` can run on a host built for `host`.
- `motech_plugin_kind_name`: Returns the display name of the kind.
- `motech_plugin_registry_create`: Returns a registry with no plugin, or nullptr on failure.
- `motech_plugin_registry_destroy`: Frees the registry. The plugins and their tables stay with their owners.
- `motech_plugin_register`: Stores the plugin under its kind. Returns the refusals of motech_table_check for the info, MOTECH_ERR_INVALID on an api_size of 0 and MOTECH_ERR_EXISTS when the kind is taken.
- `motech_plugin_unregister`: Frees the slot of the kind.
- `motech_plugin_find`: Returns the registered info, or nullptr when the kind has no plugin.
- `motech_plugin_count`: Returns the number of registered plugins.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [achievement_observer](../../include/motech/achievement_observer.md)
  - [crt](../../include/motech/crt.md)
  - [oled_care](../../include/motech/oled_care.md)
  - [sim](../../include/motech/sim.md)
  - [workers](../../include/motech/workers.md)
  - [animation](../animation/animation.md)
  - [audio_spatial](../audio/audio_spatial.md)
  - [music](../audio/music.md)
  - [engine](engine.md)
  - [gamemode](gamemode.md)
  - [picture_clock](picture_clock.md)
  - [profiler](profiler.md)
  - [step](step.md)
  - [frame_budget](../frame_budget/frame_budget.md)
  - [gpu](../gpu/gpu.md)
  - [input](../input/input.md)
  - [tick_input](../input/tick_input.md)
  - [mouse_to_stick](../mouse_to_stick/mouse_to_stick.md)
  - [net](../net/net.md)
  - [achievement](../pack/achievement.md)
  - [participant](../participant/participant.md)
  - [physics](../physics/physics.md)
  - [controller_types](../prompt/controller_types.md)
  - [world](../render/world.md)
  - [rollback](../rollback/rollback.md)
  - [session](../session/session.md)
