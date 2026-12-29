# Opening Extraction Screen

The design page is `MoTech/OpeningExtractionScreen`. The contract is `include/motech/extract_screen.h`.

- The screen is pure black with one slim loading bar. It has no boxes, panels or input badges.
- The bottom right corner shows the chamfer `motech` wordmark of the README. The stylized `m` is grey and the other letters are translucent white. No `powered by` text.
- Every game starts in the built in font with a white bar and the step `Finding font assets...`.
- When the fonts are extracted the screen waits 0.5 seconds, then swaps the font and the bar color together. No `Font assets found` line.
- The line under the bar says Reading, Unpacking, Writing, Checking, Building index or Complete, with the file and a count or a rate. No flavour text.
- ROM rows are appended. No row is replaced or removed.
- The finished screen shows `Press any button`. A press plays the dismiss whoosh and calls the sound of the game.
- MoTech and git hold no game bytes. A game supplies its fonts and its sound from the player's own ROM.
