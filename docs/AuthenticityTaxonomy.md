# Authenticity Taxonomy

Every bug or quirk found in a game on MoTech belongs to one of five classes. The class sets the default state, the toggle and what Reset to Platform Experience does.

## Summary

| Class | Definition | Default state | Toggle placement and label | Reset to Platform Experience |
| --- | --- | --- | --- | --- |
| 1. Port Bug | A defect that the port or mod layer introduced. The original hardware never showed it. | Fixed, always. | None. No toggle exists. | No effect. The fix stays. |
| 2. Hardware or Engine Artifact | A limit caused only by the budgets of the original hardware or by a driver bug, with no gameplay intent. | Erased. | No bug toggle. An authentic preset is optional. | Applies the authentic preset, where one exists. |
| 3. Original Cartridge Bug | An unintended defect in the original game code that breaks rules, progression, state machines or asset cues against the intent of the author. | Fixed. The bug toggle is off. | Opt in bug toggle under Platform Options, labeled as a bug. | Turns the bug toggle on, so the bug returns. |
| 4. Original Gameplay Quirk | Original game logic or tuning that the author wrote on purpose to shape the feel, with explicit constants or guards, even when aggressive or unusual. | Preserved. | A comfort toggle is optional. Its label names a behavior and never says bug. | Restores the original quirk. |
| 5. Original Timing Assumption | Original code that assumes a constant console tick, ring or VI cadence. It breaks, speeds up or feels frantic on a variable frame rate engine that decouples or interpolates it. | Fixed. Time is scaled to real elapsed time. | No bug toggle. | Matches the original cadence, where applicable. |

## Choosing a class

Ask in this order and take the first match.

1. Original code assumes the console cadence and fails once that cadence changes. It is an Original Timing Assumption.
2. The original hardware never showed it. It is a Port Bug.
3. Only a hardware budget or a driver caused it, with no gameplay intent. It is a Hardware or Engine Artifact.
4. The original game code contradicts what its author meant. It is an Original Cartridge Bug.
5. The author wrote it on purpose. It is an Original Gameplay Quirk.

A cadence assumption that the port wrote itself is a Port Bug. Explicit constants or guards around a behavior are evidence that the author meant it. An unusual or harsh feel alone does not make a behavior a bug.

## Examples

| Class | Examples |
| --- | --- |
| Port Bug | The bot code of the port selects an item without the inventory check that the original code makes. The navigation of the port makes a bot shove against a wall. |
| Hardware or Engine Artifact | A fixed 30 Hz tick lock that only the frame budget forced. A 4:3 bezel that only the original display target forced. |
| Original Cartridge Bug | A low detail model used in split screen drops the sound cues of the full model. A score counts in a case that the rules of the game exclude. |
| Original Gameplay Quirk | A stick deadzone curve with authored constants. A weapon charge rate set by the original tuning. A randomized variety roll with explicit guards on its outcomes. |
| Original Timing Assumption | A behavior ring that advances one slot on each 30 Hz tick. A cooldown counted in frames. |

## Ownership

Three layers own separate parts. The ROM analysis toolchain owns no part of the runtime taxonomy.

| Layer | Owns | Classes it records |
| --- | --- | --- |
| MoTech | The five class taxonomy contract and the shared ledger schema. | None of its own. |
| Game port | A running ledger with CI checks. | All five. |
| Decomp | An annotation beside each decompiled function concerned. | Original Cartridge Bug, Original Gameplay Quirk and Original Timing Assumption. |

Port Bugs and Hardware or Engine Artifacts are recorded only in port repositories.

## The MoDoc tag

A docblock marks a function with its class and a reason: `@authenticity <kind>: <plain reason>`.

| Kind | Class |
| --- | --- |
| `port_bug` | 1. Port Bug |
| `hardware_artifact` | 2. Hardware or Engine Artifact |
| `original_bug` | 3. Original Cartridge Bug |
| `original_quirk` | 4. Original Gameplay Quirk |
| `original_timing` | 5. Original Timing Assumption |

The reason is a plain explanation of what the player sees, hears or feels. It is never a dump of registers or addresses. "The warning light blinks faster on a fast display" is a reason. "The counter at a fixed address steps in the retrace handler" is not.

The reason runs until a blank line or the next tag. [Guardrails](Guardrails) enforces the tag as `docs.authenticity-tag`. It reads every code file of `header_dirs`, `source_dirs` and `clean_dirs`, and refuses an unknown kind or an empty reason. Review holds the plain language rule.

## Ledger schema

Each entry of a port ledger holds these fields.

| Field | Holds |
| --- | --- |
| ID | A stable identifier of the entry. |
| Class | One of the five classes. |
| Original Cadence | The tick or frame cadence that the original code ran at. |
| File and Symbol | The place in code that the entry concerns. |
| Default | The state that ships. |
| Toggle and Reset Policy | The toggle, its label and what Reset to Platform Experience does. |
| Proof Test | The test that proves the default and the reset behavior. |
