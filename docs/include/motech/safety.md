<!-- motech:generated, do not edit by hand -->
[Prev](pack_fault.md) | [Up](../../Home.md) | [Next](sim.md)

# safety

The safety marks: counted arrays, null, borrowed pointers and locks. A mark states a fact that the checks of the lint profile hold code to. The profile sets MOTECH_SAFETY for the compilers it was tested with, and MOTECH_SAFETY_LATE where a mark in C can name another field of its struct. Everywhere else a mark is empty, so no mark changes an ABI. This is the one file that MAY hold compiler attributes.

- Module: `contracts`
- Header: `include/motech/safety.h`

---

## Related

- Module: `contracts`
- Uses: none
- Used By:
  - [achievement_observer](achievement_observer.md)
  - [gpu_overlay](gpu_overlay.md)
  - [sim](sim.md)
  - [animation](../../src/animation/animation.md)
  - [audio](../../src/audio/audio.md)
  - [audio_options](../../src/audio/audio_options.md)
  - [audio_spatial](../../src/audio/audio_spatial.md)
  - [character_clips](../../src/character/character_clips.md)
  - [character_pack](../../src/character/character_pack.md)
  - [character_rig](../../src/character/character_rig.md)
  - [ragdoll](../../src/character/ragdoll.md)
  - [ragdoll_profile](../../src/character/ragdoll_profile.md)
  - [select_exit](../../src/character/select_exit.md)
  - [character_blend](../../src/character_blend/character_blend.md)
  - [death_handoff](../../src/character_blend/death_handoff.md)
  - [config](../../src/core/config.md)
  - [console](../../src/core/console.md)
  - [cvar](../../src/core/cvar.md)
  - [engine](../../src/core/engine.md)
  - [frame_ring](../../src/core/frame_ring.md)
  - [fs](../../src/core/fs.md)
  - [gamemode](../../src/core/gamemode.md)
  - [picture_clock](../../src/core/picture_clock.md)
  - [plugin](../../src/core/plugin.md)
  - [rng](../../src/core/rng.md)
  - [shared_random](../../src/core/shared_random.md)
  - [state](../../src/core/state.md)
  - [step](../../src/core/step.md)
  - [text](../../src/core/text.md)
  - [utf8](../../src/core/utf8.md)
  - [decal](../../src/decal/decal.md)
  - [frame_limit](../../src/frame_limit/frame_limit.md)
  - [gpu](../../src/gpu/gpu.md)
  - [gpu_backend](../../src/gpu/gpu_backend.md)
  - [input](../../src/input/input.md)
  - [installer](../../src/installer/installer.md)
  - [mailbox](../../src/mailbox/mailbox.md)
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
  - [controller_types](../../src/prompt/controller_types.md)
  - [prompt](../../src/prompt/prompt.md)
  - [light_style](../../src/render/light_style.md)
  - [material](../../src/render/material.md)
  - [render](../../src/render/render.md)
  - [scene](../../src/render/scene.md)
  - [shadow](../../src/render/shadow.md)
  - [seat](../../src/seat/seat.md)
  - [session](../../src/session/session.md)
  - [touch](../../src/touch/touch.md)
  - [inset_screen](../../src/ui/inset_screen.md)
  - [ui_screen](../../src/ui/ui_screen.md)
