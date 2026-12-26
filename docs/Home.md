# MoTech

Spec index for the MoTech ISO C23 micro game engine framework.

## Specs
- Engine: [Architecture](Architecture), [PluginAbi](PluginAbi), [Netplay](Netplay), [UI](UI)
- Rules: [Tenets](Tenets), [Guardrails](Guardrails), [CleanCodeRules](CleanCodeRules), [C23SafetyAndTesting](C23SafetyAndTesting)
- Games: [GameModConformance](GameModConformance), [Meta](Meta)
- Parity: [ParityAndPhases](ParityAndPhases), [ParityCapture](ParityCapture)

<!-- motech:modules:begin -->
## Source Modules

- [PointerHazards](PointerHazards.md): every `@hazard` tag in public contracts.

### include

- motech
  - [gpu_draw](include/motech/gpu_draw.md): gpu, 0 functions, 12 types
  - [oled_care](include/motech/oled_care.md): gpu, 0 functions, 2 types
  - [safety](include/motech/safety.md): contracts, 0 functions, 0 types
  - [sim](include/motech/sim.md): sim, 4 functions, 10 types
  - [status](include/motech/status.md): contracts, 1 functions, 1 types
  - [vec3](include/motech/vec3.md): contracts, 16 functions, 3 types

### src

- animation
  - [animation](src/animation/animation.md): animation, 6 functions, 14 types
- audio
  - [audio](src/audio/audio.md): audio, 11 functions, 8 types
  - [audio_options](src/audio/audio_options.md): audio, 11 functions, 12 types
- character_blend
  - [character_blend](src/character_blend/character_blend.md): character_blend, 16 functions, 9 types
- core
  - [config](src/core/config.md): core, 18 functions, 1 types
  - [conformance](src/core/conformance.md): conformance, 31 functions, 6 types
  - [conformance_animation](src/core/conformance_animation.md): conformance, 0 functions, 0 types
  - [conformance_controllers](src/core/conformance_controllers.md): conformance, 0 functions, 0 types
  - [conformance_gpu](src/core/conformance_gpu.md): conformance, 0 functions, 0 types
  - [conformance_gpu_field](src/core/conformance_gpu_field.md): conformance, 0 functions, 0 types
  - [conformance_gpu_show](src/core/conformance_gpu_show.md): conformance, 0 functions, 0 types
  - [conformance_lighting](src/core/conformance_lighting.md): conformance, 0 functions, 0 types
  - [conformance_net](src/core/conformance_net.md): conformance, 0 functions, 0 types
  - [conformance_netplay](src/core/conformance_netplay.md): conformance, 0 functions, 0 types
  - [conformance_participant](src/core/conformance_participant.md): conformance, 0 functions, 0 types
  - [conformance_physics](src/core/conformance_physics.md): conformance, 0 functions, 0 types
  - [conformance_proof](src/core/conformance_proof.md): conformance, 3 functions, 3 types
  - [conformance_proof_game](src/core/conformance_proof_game.md): conformance, 0 functions, 0 types
  - [conformance_rng](src/core/conformance_rng.md): conformance, 0 functions, 0 types
  - [conformance_rollback](src/core/conformance_rollback.md): conformance, 0 functions, 0 types
  - [conformance_session](src/core/conformance_session.md): conformance, 0 functions, 0 types
  - [conformance_sim](src/core/conformance_sim.md): conformance, 0 functions, 0 types
  - [conformance_tick_rate](src/core/conformance_tick_rate.md): conformance, 0 functions, 0 types
  - [conformance_timing](src/core/conformance_timing.md): conformance, 0 functions, 0 types
  - [conformance_toy](src/core/conformance_toy.md): conformance, 0 functions, 0 types
  - [console](src/core/console.md): core, 29 functions, 1 types
  - [cvar](src/core/cvar.md): core, 15 functions, 6 types
  - [engine](src/core/engine.md): core, 24 functions, 5 types
  - [frame_ring](src/core/frame_ring.md): contracts, 6 functions, 3 types
  - [fs](src/core/fs.md): contracts, 4 functions, 2 types
  - [fs_posix](src/core/fs_posix.md): contracts, 0 functions, 0 types
  - [fs_win32](src/core/fs_win32.md): contracts, 0 functions, 0 types
  - [plugin](src/core/plugin.md): contracts, 14 functions, 5 types
  - [profiler](src/core/profiler.md): contracts, 10 functions, 5 types
  - [rng](src/core/rng.md): rng, 11 functions, 1 types
  - [shared_random](src/core/shared_random.md): rng, 7 functions, 1 types
  - [state](src/core/state.md): contracts, 11 functions, 3 types
  - [step](src/core/step.md): contracts, 6 functions, 1 types
  - [text](src/core/text.md): contracts, 2 functions, 0 types
  - [tick](src/core/tick.md): core, 7 functions, 4 types
- cursor
  - [cursor](src/cursor/cursor.md): cursor, 6 functions, 5 types
- gpu
  - [gl_api](src/gpu/gl_api.md): gpu, 0 functions, 0 types
  - [gl_shader](src/gpu/gl_shader.md): gpu, 0 functions, 0 types
  - [gpu](src/gpu/gpu.md): gpu, 8 functions, 18 types
  - [gpu_gl](src/gpu/gpu_gl.md): gpu, 0 functions, 0 types
  - [gpu_raster](src/gpu/gpu_raster.md): gpu, 0 functions, 0 types
  - [gpu_soft](src/gpu/gpu_soft.md): gpu, 0 functions, 0 types
- input
  - [input](src/input/input.md): input, 19 functions, 6 types
- interp
  - [interp](src/interp/interp.md): interp, 13 functions, 3 types
- look
  - [look](src/look/look.md): look, 5 functions, 5 types
- nav
  - [nav](src/nav/nav.md): nav, 6 functions, 11 types
  - [nav_path](src/nav/nav_path.md): nav, 0 functions, 0 types
- net
  - [cookie](src/net/cookie.md): net, 0 functions, 0 types
  - [loopback](src/net/loopback.md): net, 0 functions, 0 types
  - [net](src/net/net.md): net, 12 functions, 15 types
- pack
  - [catalog](src/pack/catalog.md): pack, 16 functions, 18 types
  - [catalog_boot](src/pack/catalog_boot.md): pack, 0 functions, 0 types
  - [manifest](src/pack/manifest.md): pack, 0 functions, 0 types
  - [validate](src/pack/validate.md): pack, 0 functions, 0 types
  - [vfs](src/pack/vfs.md): pack, 30 functions, 5 types
- participant
  - [move_cmd](src/participant/move_cmd.md): participant, 0 functions, 0 types
  - [participant](src/participant/participant.md): participant, 14 functions, 8 types
  - [replay](src/participant/replay.md): participant, 0 functions, 0 types
- physics
  - [gib](src/physics/gib.md): physics, 2 functions, 2 types
  - [physics](src/physics/physics.md): physics, 8 functions, 18 types
  - [physics_state](src/physics/physics_state.md): physics, 1 functions, 1 types
- pointer
  - [pointer](src/pointer/pointer.md): pointer, 4 functions, 10 types
- prompt
  - [controller_types](src/prompt/controller_types.md): prompt, 4 functions, 6 types
  - [prompt](src/prompt/prompt.md): prompt, 6 functions, 3 types
- render
  - [light](src/render/light.md): render, 0 functions, 0 types
  - [lighting](src/render/lighting.md): render, 0 functions, 0 types
  - [material](src/render/material.md): render, 2 functions, 6 types
  - [render](src/render/render.md): render, 6 functions, 10 types
  - [scene](src/render/scene.md): render, 16 functions, 16 types
- rollback
  - [lag](src/rollback/lag.md): rollback, 0 functions, 0 types
  - [rollback](src/rollback/rollback.md): rollback, 15 functions, 4 types
- seat
  - [seat](src/seat/seat.md): seat, 8 functions, 8 types
- session
  - [clock](src/session/clock.md): session, 0 functions, 0 types
  - [commands](src/session/commands.md): session, 0 functions, 0 types
  - [handshake](src/session/handshake.md): session, 0 functions, 0 types
  - [session](src/session/session.md): session, 24 functions, 8 types
  - [session_play](src/session/session_play.md): session, 0 functions, 0 types
  - [snapshot](src/session/snapshot.md): session, 0 functions, 0 types
  - [snapshot_receive](src/session/snapshot_receive.md): session, 0 functions, 0 types
  - [world_log](src/session/world_log.md): session, 0 functions, 0 types
- sim
  - [replication](src/sim/replication.md): sim, 0 functions, 0 types
  - [sim_ops](src/sim/sim_ops.md): sim, 0 functions, 0 types
- touch
  - [touch](src/touch/touch.md): touch, 3 functions, 7 types
- ui
  - [font](src/ui/font.md): ui, 9 functions, 3 types
  - [font_data](src/ui/font_data.md): ui, 0 functions, 0 types
  - [rom_screen](src/ui/rom_screen.md): ui, 6 functions, 6 types
  - [ui](src/ui/ui.md): ui, 24 functions, 12 types
  - [ui_region](src/ui/ui_region.md): ui, 4 functions, 5 types
  - [ui_screen](src/ui/ui_screen.md): ui, 6 functions, 4 types
- viewport
  - [viewport](src/viewport/viewport.md): viewport, 11 functions, 6 types
<!-- motech:modules:end -->
