<!-- motech:generated, do not edit by hand -->
[Prev](console.md) | [Up](../../Home.md) | [Next](engine.md)

# cvar

Console variables: named values with defaults, flags and change tracking. A validator MUST NOT change the registry.

- Module: `core`
- Header: `include/motech/cvar.h`
- Source: `src/core/cvar.c`

## Types

- `MoTechCvarFlags`: Selects whether the host saves a cvar, whether an ordinary set is refused and whether the simulation reads the value.
- `MoTechCvar`: Exposes the name, the string, the default, the integer and float values and the flags.
- `MoTechCvarRegistry`: Owns every cvar and finds them by name.
- `MoTechCvarValidateFn`: Returns true to accept the value and false to refuse it.
- `MoTechCvarDeferFn`: Returns 1 to apply the change now, MOTECH_OK when it kept the change for the next tick and a negative status to refuse it.
- `MoTechCvarObserverFn`: Is called after the value changed, with the new cvar view and the previous string.

## Functions

- `motech_cvar_registry_create`: Returns a registry with no cvar, or nullptr on failure.
- `motech_cvar_registry_destroy`: Frees the registry and every cvar it owns.
- `motech_cvar_name_valid`: Returns true when the name is made of letters, digits, '_' and '.'.
- `motech_cvar_register`: Creates the cvar with the default as its value, or updates an existing one.
- `motech_cvar_find`: Returns the cvar of the name, ignoring case, or nullptr when it is unknown.
- `motech_cvar_set`: Stores the value and marks the cvar modified. A read only cvar is refused with MOTECH_ERR_READONLY and a value the validator refuses gives MOTECH_ERR_INVALID.
- `motech_cvar_set_validator`: Makes every later set and forced set ask the validator first.
- `motech_cvar_set_force`: Stores the value and marks the cvar modified. The validator still applies.
- `motech_cvar_reset`: Restores the default value of the cvar. The validator still applies.
- `motech_cvar_clear_modified`: Sets the modified field of the cvar to 0.
- `motech_cvar_set_deferral`: Makes every set, forced set and reset of such a cvar ask the callback first.
- `motech_cvar_count`: Returns the number of registered cvars.
- `motech_cvar_each`: Calls the visitor once per cvar in registration order.
- `motech_cvar_observe`: Makes every later change of the named cvar call the observer, so a subsystem reacts live without a restart. Set, forced set and reset all notify.
- `motech_cvar_unobserve`: Stops the calls of the observer added with the same name, function and user.

---

## Related

- Module: `core`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [audio](../audio/audio.md)
  - [audio_options](../audio/audio_options.md)
  - [config](config.md)
  - [console](console.md)
  - [engine](engine.md)
  - [frame_limit](../frame_limit/frame_limit.md)
  - [pack_switch](../pack/pack_switch.md)
