# Opening Extraction Screen

The contract is `include/motech/extract_screen.h`.

- The screen is pure black (#000000). It has no boxes, panels, check marks or input badges.
- Every color is white or a neutral grey. No game gives a color.
- Sizes are for a 1280 by 720 screen and scale evenly.
- The loading bar is 960 by 36 pixels, centered, with a #3A3A3A track and a #FFFFFF fill.
- The top right corner shows the chamfer `motech` wordmark of the README, 48 pixels from the right edge and 40 from the top. The stylized `m` is a darker grey than the other letters. No `powered by` text.
- ROM rows are centered above the bar with capitals 28 pixels high. Each ROM keeps its slot, so no row moves, is replaced or is removed. The active row is #FFFFFF and finished rows are #969696.
- The status line is centered under the bar with capitals 27 pixels high. It is #D7D7D7 during the work and #FFFFFF when complete. It says Reading, Unpacking, Writing, Checking, Building index or Complete, with the file and a count or a rate. No flavour text.
- `Press any button` is centered with capitals 38 pixels high.
- Every game starts in the built in font. The loader finds the game font early and shows no line about fonts. The screen waits 0.5 seconds, then swaps the font only.
- It is one continuous screen. No second loading screen exists. The font swap happens in place: the bar, the wordmark, the number of lines and the position, size, centering and color of every line are identical before and after it.
- A host settles the size of its window or surface before the first picture. It never opens, closes or resizes a window for the swap.
- A press removes the screen at once, with no fade, slide or tween, and calls the sound of the game, which plays to its end over the next screen.
- MoTech and git hold no game bytes. A game supplies its fonts and its sound from the player's own ROM.
