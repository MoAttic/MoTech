# Opening Extraction Screen

The contract is `include/motech/extract_screen.h`.

- The screen is pure black with one 960 by 36 loading bar and large text on the 1280 by 720 surface. It has no boxes, panels or input badges.
- Every color is white or grey. No game gives a color.
- The top right corner shows the chamfer `motech` wordmark of the README. The stylized `m` is grey and the other letters are translucent white. No `powered by` text.
- Every game starts in the built in font with the step `Finding font assets...`.
- When the fonts are extracted the screen waits 0.5 seconds, then swaps the font. No `Font assets found` line.
- The line under the bar says Reading, Unpacking, Writing, Checking, Building index or Complete, with the file and a count or a rate. No flavour text.
- ROM rows are appended. No row is replaced or removed.
- The finished screen shows `Press any button`. A press removes the screen at once, with no animation, and calls the sound of the game.
- MoTech and git hold no game bytes. A game supplies its fonts and its sound from the player's own ROM.
