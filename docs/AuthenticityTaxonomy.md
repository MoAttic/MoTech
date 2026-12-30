# Authenticity Taxonomy

Every bug or quirk found in a game on MoTech belongs to one of four classes. The class sets the default state, the toggle and what Reset to Platform Experience does.

## Summary

| Class | Definition | Default state | Toggle placement and label | Reset to Platform Experience |
| --- | --- | --- | --- | --- |
| 1. Port Bug | A defect that the port or mod layer introduced. The original hardware never showed it. | Fixed, always. | None. No toggle exists. | No effect. The fix stays. |
| 2. Hardware or Engine Artifact | A limit caused only by the budgets of the original hardware or by a driver bug, with no gameplay intent. | Erased. | No bug toggle. An authentic preset is optional. | Applies the authentic preset, where one exists. |
| 3. Original Cartridge Bug | An unintended defect in the original game code that breaks rules, progression, state machines or asset cues against the intent of the author. | Fixed. The bug toggle is off. | Opt in bug toggle under Platform Options, labeled as a bug. | Turns the bug toggle on, so the bug returns. |
| 4. Original Gameplay Quirk | Original game logic or tuning that the author wrote on purpose to shape the feel, with explicit constants or guards, even when aggressive or unusual. | Preserved. | A comfort toggle is optional. Its label names a behavior and never says bug. | Restores the original quirk. |

## Choosing a class

Ask in this order and take the first match.

1. The original hardware never showed it. It is a Port Bug.
2. Only a hardware budget or a driver caused it, with no gameplay intent. It is a Hardware or Engine Artifact.
3. The original game code contradicts what its author meant. It is an Original Cartridge Bug.
4. The author wrote it on purpose. It is an Original Gameplay Quirk.

Explicit constants or guards around a behavior are evidence that the author meant it. An unusual or harsh feel alone does not make a behavior a bug.

## Examples

### Port Bug

- The bot code of the port selects an item without the inventory check that the original code makes.
- The navigation of the port makes a bot shove against a wall.

### Hardware or Engine Artifact

- A fixed 30 Hz tick lock that only the frame budget forced.
- A 4:3 bezel that only the display target of the original hardware forced.

### Original Cartridge Bug

- A low detail model used in split screen drops the sound cues that the full model plays.
- A score counts in a case that the rules of the game exclude.

### Original Gameplay Quirk

- A stick deadzone curve with authored constants.
- A weapon charge rate that the original tuning sets.
- A randomized variety roll with explicit guards on its outcomes.
