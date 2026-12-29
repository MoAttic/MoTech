<!-- motech:generated, do not edit by hand -->
[Prev](cvar.md) | [Up](../../Home.md) | [Next](frame_ring.md)

# engine

The engine core: host services for plugins, GameMod contract, boot and the fixed loop. The loop runs at an exact rate of two integers. A GameMod MUST set every mandatory callback and MUST change its tick state only inside a tick.

- Module: `core`
- Header: `include/motech/engine.h`
- Source: `src/core/engine.c`

## Types

- `MoTechLogLevel`: Orders log messages from debug to error.
- `MoTechHost`: Offers log, cvar, command, clock, pack, plugin query, tick rate and tick event services to a plugin.
- `MoTechGameModApi`: Lets a game run inside the engine through eight callbacks and three optional hooks.
- `MoTechEngineConfig`: Sets the simulation rate, the step cap, the clock, the log sink and the config folder.
- `MoTechEngine`: Owns the plugin registry, the cvars, the console, the config and the fixed loop.

## Functions

- `motech_engine_create`: Returns a new engine. Returns nullptr on failure, on a bad size prefix and on a rate that is neither {0, 0} nor valid.
- `motech_engine_destroy`: Frees the engine and everything it owns.
- `motech_engine_host`: Returns the services lent to plugins.
- `motech_engine_plugins`: Returns the registry that holds the plugins.
- `motech_engine_cvars`: Returns the registry that holds the cvars.
- `motech_engine_console`: Returns the console that runs commands.
- `motech_engine_config`: Returns the config that saves and loads archived cvars and binds.
- `motech_engine_fs`: Returns the table used for every disk access of the engine.
- `motech_engine_register_plugin`: Stores the plugin in the registry of the engine.
- `motech_engine_boot`: Boots the engine and the GameMod, logs the seed of the run and reseeds the GameMod from it. A refusal gives a status and a message.
- `motech_engine_contract_error`: Returns the message of the last refusal, or "" when none happened.
- `motech_engine_shutdown`: Runs shutdown of the GameMod once.
- `motech_engine_advance`: Runs the fixed ticks and one render for the elapsed time. While paused it only renders.
- `motech_engine_set_frame_ring`: Records the dt, the tick count and the alpha of every later frame that renders, so the spike hook of the ring runs after the picture.
- `motech_engine_set_picture_period`: Every later motech_engine_frame advances by whole periods of it. 0, the value of a new engine, means that the pictures come at no fixed rate, such as on a variable refresh display.
- `motech_engine_frame`: Advances by the whole picture periods that passed (motech/picture_clock.h), so an early or late wake up moves nothing on the screen. Without a period it advances by what the last even wake ups show, and as measured where they are not even. A picture that a start or a dropped stall left on the edge of a tick moves off it once.
- `motech_engine_pump_input`: Polls every pending input event and routes it to the console. The rest goes to on_view_input at once and to on_input at the top of the next tick.
- `motech_engine_set_tick_rate`: Accepts a valid rate, keeps the interpolation alpha, mirrors the rate into the cvar engine.tick_rate and runs the optional reconfigure hook of the GameMod. Setting the cvar engine.tick_rate has the same effect. On a booted engine the change applies in the next tick.
- `motech_engine_tick_rate`: Returns the current exact rate.
- `motech_engine_reload`: Runs the optional reload hook of the GameMod with the host table.
- `motech_engine_reset_rng`: Runs the reseed hook of the GameMod with the seed of the run, at once inside a tick and else at the top of the next one.
- `motech_engine_rng_seed`: Returns the value of the cvar g_rngSeed, or the boot entropy seed while it is 0. Boot logs the value, so setting g_rngSeed to it replays the run.
- `motech_engine_fixed_dt`: Returns the length of one fixed tick in seconds.
- `motech_engine_alpha`: Returns the fraction of a tick left over after the last advance.
- `motech_engine_tick_count`: Returns the number of fixed ticks run since boot.

---

## Related

- Module: `core`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [config](config.md)
  - [console](console.md)
  - [cvar](cvar.md)
  - [frame_ring](frame_ring.md)
  - [fs](fs.md)
  - [plugin](plugin.md)
  - [profiler](profiler.md)
  - [rng](rng.md)
  - [state](state.md)
  - [text](text.md)
  - [tick](tick.md)
  - [input](../input/input.md)
  - [vfs](../pack/vfs.md)
- Used By:
  - [conformance](conformance.md)
  - [conformance_proof](conformance_proof.md)
