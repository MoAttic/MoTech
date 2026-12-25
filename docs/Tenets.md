[Up](Home)

# Tenets

Rules that shape the public UI calls. [Guardrails](Guardrails) lists what CI enforces.

- No assumed screen. Layout follows the surface size it is given, in landscape and portrait, with no built in resolution or aspect.
- Symmetry. Extra room goes evenly to both sides of a centered layout.
- Nothing is cut off. Content that does not fit shrinks.
- No frame counts. Motion advances by elapsed time, so it reads the same at any refresh rate.
- Bad input is refused. A call reports a status and leaves its output unchanged.
- Plain values. Layout calls hold no state and allocate nothing.
- Mods are additive. A mod adds rosters, arenas, modes and assets beside the base ones, in load order. A taken id is refused. Replacing an entry takes a capability of the game and a mark on the mod entry.
