<!-- motech:generated, do not edit by hand -->
[Prev](step.md) | [Up](../../Home.md) | [Next](text_run.md)

# text

Bounded text formatting that never loses a cut in silence. A value goes through the checked call. A line that a person reads goes through the message call, which marks its cut. A string of a caller is measured without a read past its end.

- Module: `contracts`
- Header: `include/motech/text.h`
- Source: `src/core/text.c`

## Functions

- `motech_text_format`: Formats as printf does into cap bytes and returns MOTECH_OK, MOTECH_ERR_FULL when the text does not fit, MOTECH_ERR_FORMAT when it cannot be formatted, or MOTECH_ERR_INVALID without a buffer.
- `motech_text_message`: Formats as printf does into cap bytes. A line that does not fit ends in three dots and a line that cannot be formatted becomes a question mark.
- `motech_text_ends`: Returns true when a NUL byte stands in the first cap bytes, and false without a string.

---

## Related

- Module: `contracts`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
- Used By:
  - [audio_options](../audio/audio_options.md)
  - [character_pack](../character/character_pack.md)
  - [character_rig](../character/character_rig.md)
  - [config](config.md)
  - [conformance_controllers](conformance_controllers.md)
  - [conformance_proof](conformance_proof.md)
  - [conformance_proof_game](conformance_proof_game.md)
  - [conformance_sim](conformance_sim.md)
  - [conformance_tick_rate](conformance_tick_rate.md)
  - [conformance_toy](conformance_toy.md)
  - [console](console.md)
  - [engine](engine.md)
  - [tick](tick.md)
  - [frame_budget](../frame_budget/frame_budget.md)
  - [frame_limit](../frame_limit/frame_limit.md)
  - [browse](../installer/browse.md)
  - [check](../installer/check.md)
  - [installer](../installer/installer.md)
  - [run](../installer/run.md)
  - [codec](../light_scene/codec.md)
  - [achievement_profile](../pack/achievement_profile.md)
  - [catalog_boot](../pack/catalog_boot.md)
  - [pack_audit](../pack/pack_audit.md)
  - [pack_install](../pack/pack_install.md)
  - [session](../session/session.md)
  - [extract_packs](../ui/extract_packs.md)
  - [extract_screen](../ui/extract_screen.md)
  - [powered_by](../ui/powered_by.md)
  - [support_splash](../ui/support_splash.md)
