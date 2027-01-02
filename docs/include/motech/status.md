<!-- motech:generated, do not edit by hand -->
[Prev](sim.md) | [Up](../../Home.md) | [Next](sweep.md)

# status

Status codes shared by every fallible MoTech call, which a caller MUST check before it reads an output.

- Module: `contracts`
- Header: `include/motech/status.h`

## Types

- `MoTechStatus`: Names the failure of a call: zero is success and each negative value is one cause.

## Functions

- `motech_status_name`: Returns the printable name of a status code.

---

## Related

- Module: `contracts`
- Uses: none
- Used By:
  - [achievement_observer](achievement_observer.md)
  - [file_view](file_view.md)
  - [sim](sim.md)
  - [animation](../../src/animation/animation.md)
  - [audio](../../src/audio/audio.md)
  - [audio_options](../../src/audio/audio_options.md)
  - [audio_spatial](../../src/audio/audio_spatial.md)
  - [echo](../../src/audio/echo.md)
  - [gamepad_speaker](../../src/audio/gamepad_speaker.md)
  - [music_catalog](../../src/audio/music_catalog.md)
  - [music_meta](../../src/audio/music_meta.md)
  - [music_stack](../../src/audio/music_stack.md)
  - [character_clips](../../src/character/character_clips.md)
  - [character_doll](../../src/character/character_doll.md)
  - [character_pack](../../src/character/character_pack.md)
  - [character_rig](../../src/character/character_rig.md)
  - [ragdoll](../../src/character/ragdoll.md)
  - [select_exit](../../src/character/select_exit.md)
  - [character_blend](../../src/character_blend/character_blend.md)
  - [death_handoff](../../src/character_blend/death_handoff.md)
  - [config](../../src/core/config.md)
  - [conformance](../../src/core/conformance.md)
  - [console](../../src/core/console.md)
  - [cvar](../../src/core/cvar.md)
  - [engine](../../src/core/engine.md)
  - [frame_ring](../../src/core/frame_ring.md)
  - [fs](../../src/core/fs.md)
  - [gamemode](../../src/core/gamemode.md)
  - [gamemode_state](../../src/core/gamemode_state.md)
  - [orientation](../../src/core/orientation.md)
  - [plugin](../../src/core/plugin.md)
  - [profiler](../../src/core/profiler.md)
  - [rng](../../src/core/rng.md)
  - [shared_random](../../src/core/shared_random.md)
  - [state](../../src/core/state.md)
  - [step](../../src/core/step.md)
  - [text](../../src/core/text.md)
  - [text_run](../../src/core/text_run.md)
  - [tick](../../src/core/tick.md)
  - [tri_tree](../../src/core/tri_tree.md)
  - [utf8](../../src/core/utf8.md)
  - [cursor](../../src/cursor/cursor.md)
  - [decal](../../src/decal/decal.md)
  - [frame_budget](../../src/frame_budget/frame_budget.md)
  - [frame_limit](../../src/frame_limit/frame_limit.md)
  - [glyph_cache](../../src/glyph_cache/glyph_cache.md)
  - [gpu](../../src/gpu/gpu.md)
  - [gyro](../../src/gyro/gyro.md)
  - [hold](../../src/hold/hold.md)
  - [input](../../src/input/input.md)
  - [tick_input](../../src/input/tick_input.md)
  - [installer](../../src/installer/installer.md)
  - [interp](../../src/interp/interp.md)
  - [look](../../src/look/look.md)
  - [mailbox](../../src/mailbox/mailbox.md)
  - [mouse_to_stick](../../src/mouse_to_stick/mouse_to_stick.md)
  - [nav](../../src/nav/nav.md)
  - [net](../../src/net/net.md)
  - [achievement](../../src/pack/achievement.md)
  - [catalog](../../src/pack/catalog.md)
  - [json](../../src/pack/json.md)
  - [mesh_reader](../../src/pack/mesh_reader.md)
  - [pack_archive](../../src/pack/pack_archive.md)
  - [pack_audit](../../src/pack/pack_audit.md)
  - [pack_cues](../../src/pack/pack_cues.md)
  - [pack_envelope](../../src/pack/pack_envelope.md)
  - [pack_install](../../src/pack/pack_install.md)
  - [pack_switch](../../src/pack/pack_switch.md)
  - [vfs](../../src/pack/vfs.md)
  - [participant](../../src/participant/participant.md)
  - [pause](../../src/pause/pause.md)
  - [debris](../../src/physics/debris.md)
  - [physics](../../src/physics/physics.md)
  - [physics_parts](../../src/physics/physics_parts.md)
  - [physics_state](../../src/physics/physics_state.md)
  - [pointer](../../src/pointer/pointer.md)
  - [controller_types](../../src/prompt/controller_types.md)
  - [prompt](../../src/prompt/prompt.md)
  - [combiner](../../src/render/combiner.md)
  - [light_lists](../../src/render/light_lists.md)
  - [render](../../src/render/render.md)
  - [scene](../../src/render/scene.md)
  - [shader_set](../../src/render/shader_set.md)
  - [world](../../src/render/world.md)
  - [rollback](../../src/rollback/rollback.md)
  - [seat](../../src/seat/seat.md)
  - [session](../../src/session/session.md)
  - [touch](../../src/touch/touch.md)
  - [extract_packs](../../src/ui/extract_packs.md)
  - [extract_screen](../../src/ui/extract_screen.md)
  - [font](../../src/ui/font.md)
  - [inset_screen](../../src/ui/inset_screen.md)
  - [support_splash](../../src/ui/support_splash.md)
  - [support_tap](../../src/ui/support_tap.md)
  - [ui](../../src/ui/ui.md)
  - [ui_region](../../src/ui/ui_region.md)
  - [ui_screen](../../src/ui/ui_screen.md)
  - [viewport](../../src/viewport/viewport.md)
