[Up](Home)

# Tenets

Rules that shape the public UI calls and game files. [Guardrails](Guardrails) lists what CI enforces.

- No assumed screen. Layout follows the surface size it is given, in landscape and portrait, with no built in resolution or aspect.
- Symmetry. Extra room goes evenly to both sides of a centered layout.
- Nothing is cut off. Content that does not fit shrinks.
- No stretching. Fitting art, text or icons to a screen shape by scaling width and height apart is a forbidden anti-pattern. Frames and containers use `motech_ui_nine_slice` and side rails keep their aspect. See [UI](UI).
- Declared screens. Each screen type states its nine part frame, content slots, durations and sound cues as data. A silent screen emits no cue. See [UI](UI).
- No frame counts. Motion advances by elapsed time, so it reads the same at any refresh rate.
- Bad input is refused. A call reports a status and leaves its output unchanged.
- Plain values. Layout calls hold no state and allocate nothing.
- Mods are additive. A mod adds rosters, arenas, modes and assets beside the base ones, in load order. A taken id is refused. Replacing an entry takes a capability of the game and a mark on the mod entry.
- Cfg and json stay apart in every game. A `.cfg` file holds only imperative console scripts and user settings: `config.cfg`, `autoexec.cfg`, exec scripts, key binds and archived cvars. User toggles live in `config.cfg`, and no `settings.json` repeats them.
- Json is declarative data. A `.json` file holds only pack data and clean room overlays in the pack data and levels folders, such as `pack.json`, `lights.json`, `atmosphere.json`, `spawns.json`, `rig.json`, `cues.json` and `extract-manifest.json`. Each states a strict schema version, fails fast when invalid and never runs a console command.
