[Up](Home)

# Tenets

Rules that shape the public UI calls and game files. [Guardrails](Guardrails) lists what CI enforces.

- The engine takes no shape from one game. MoTech offers thin, generic contracts: scene geometry, shadows that all geometry casts and takes, physics, IK, decals, input and audio. The heuristics, the tuning numbers and the features of a game stay in that game and reach the engine as plain values. A module that only makes sense in one game lives there.
- Three layers, one way. Original code comes first, the port of a game adapts it, and the engine stands below both. Each layer names only the ones below it. The engine names no game, no console and no part of a port.
- A new ability lands in the engine first, as a contract that no game shapes. Then each port adapts onto it with its own code. No commit renames or wraps code of one layer to pass it off as code of another.
- No assumed screen. Layout follows the surface size it is given, in landscape and portrait, with no built in resolution or aspect.
- Symmetry. Extra room goes evenly to both sides of a centered layout.
- Nothing is cut off. Content that does not fit shrinks.
- No stretching. Fitting art, text or icons to a screen shape by scaling width and height apart is a forbidden anti-pattern. Frames and containers use `motech_ui_nine_slice` and side rails keep their aspect. See [UI](UI).
- Declared screens. Each screen type states its nine part frame, content slots, durations and sound cues as data. A silent screen emits no cue. See [UI](UI).
- One set of options. The options of the main menu and those of the pause menu in a match are the same pages, in the same order, with the same names and controls. No page is missing in either place, and each change applies at once, without a restart. See [UI](UI).
- No frame counts. Motion advances by elapsed time, so it reads the same at any refresh rate.
- Light comes from the level. Lights derive from the light data of the original level. The general ambient is dark and the lights with a source are strong. Characters and projectiles add dynamic light. No lamp body is invented and no grate is painted to explain a light.
- Bad input is refused. A call reports a status and leaves its output unchanged.
- Plain values. Layout calls hold no state and allocate nothing.
- Mods are additive. A mod adds rosters, arenas, modes and assets beside the base ones, in load order. A taken id is refused. Replacing an entry takes a capability of the game and a mark on the mod entry.
- Cfg and json stay apart in every game. A `.cfg` file holds only imperative console scripts and user settings: `config.cfg`, `autoexec.cfg`, exec scripts, key binds and archived cvars. User toggles live in `config.cfg`, and no `settings.json` repeats them.
- Json is declarative data. A `.json` file holds only pack data and clean room overlays in the pack data and levels folders, such as `pack.json`, `lights.json`, `atmosphere.json`, `spawns.json`, `rig.json`, `cues.json` and `extract-manifest.json`. Each states a strict schema version, fails fast when invalid and never runs a console command.
