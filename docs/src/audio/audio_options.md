<!-- motech:generated, do not edit by hand -->
[Prev](audio.md) | [Up](../../Home.md) | [Next](audio_spatial.md)

# audio_options

The live audio options of a game: the engine controls and the game's own, in one descriptor table. Every change applies at once, so a game MUST NOT ask for a restart.

- Module: `audio`
- Header: `include/motech/audio_options.h`
- Source: `src/audio/audio_options.c`

## Types

- `MoTechSpeakerLayout`: Names what the output backend renders for, or follows the layout that the system reports with AUTO. Saved as "auto", "headphones", "stereo", "surround51" or "surround71".
- `MoTechAudioLatency`: Trades delay against safety from dropouts. Saved as "low", "balanced" or "safe".
- `MoTechAudioOutputConfig`: Names the device key, the speaker layout, spatial audio and the buffer mode.
- `MoTechAudioOutputApi`: Lists the devices, reopens the output while the game runs and mutes it.
- `MoTechAudioOptionKind`: Picks which member of a descriptor holds its callbacks.
- `MoTechAudioSlider`: Reads and writes a number between min and max.
- `MoTechAudioToggle`: Reads and writes on or off.
- `MoTechAudioChoice`: Lists the entries and reads and writes the index of the picked one.
- `MoTechAudioOptionDesc`: Names the option, its control, its live callbacks and the cvar that saves it.
- `MoTechAudioRefusedFn`: Gets the option id, the refused text and the status of the refusal.
- `MoTechAudioOptionsDesc`: Names the cvars, the output backend, how it is open now and the focus state.
- `MoTechAudioOptions`: Holds the engine options and the registered game options and applies changes live.

## Functions

- `motech_audio_options_create`: Registers master, sfx, music and voice volume, output device, speaker layout, spatial audio, mute on focus loss and buffer mode in that order, and mutes or unmutes the output.
- `motech_audio_options_destroy`: Stops watching the cvars and frees the table.
- `motech_audio_options_register`: Appends the option. With a cvar it creates the archived cvar from the live value, or adopts an existing one, and from then on a change of the cvar goes live at once.
- `motech_audio_options_load`: Applies every cvar in table order and reports each refusal to the refused callback.
- `motech_audio_options_count`: Returns the number of options in the table.
- `motech_audio_options_at`: Returns the descriptor at the index, or nullptr past the end.
- `motech_audio_options_find`: Returns the descriptor of the id, or nullptr when it is unknown.
- `motech_audio_options_value`: Writes the slider value, 0 or 1 for a toggle, or the index of a choice.
- `motech_audio_options_set`: Calls the setter and saves the new live value in the cvar of the option.
- `motech_audio_options_nudge`: Steps a slider within its range, flips a toggle or cycles a choice.
- `motech_audio_options_set_focus`: Mutes the output without focus while mute on focus loss is on.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [audio](audio.md)
  - [cvar](../core/cvar.md)
  - [text](../core/text.md)
- Used By:
  - [audio_spatial](audio_spatial.md)
