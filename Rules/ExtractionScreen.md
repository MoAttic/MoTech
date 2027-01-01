# Opening Extraction Screen

The contract is `include/motech/extract_screen.h`. The design is MoTech/OpeningExtractionScreen.

- The screen is pure black (#000000). It has no boxes, panels or input badges.
- Every color is white or a neutral grey. No game gives a color.
- Sizes are for a 1280 by 720 screen and scale evenly. A screen taller than wide takes them from 720 by 1280, so a turned phone keeps its sizes. A line too wide for the screen is smaller.
- The loading bar is a flat #3A3A3A track with a #FFFFFF fill, 14 pixels high. It spans the whole width near the bottom edge, 40 pixels from each side and with its top 84 above the bottom.
- The status line is small and centered under the bar, size 18 with its baseline 38 pixels above the bottom. It is #D7D7D7 during the work and #FFFFFF when complete. It changes with each live step and says Reading, Unpacking, Writing, Checking, Building index or Complete, with the file and a count or a rate. No flavour text.
- The top right corner shows the chamfer `motech` wordmark of the README, 40 pixels from the right edge and from the top. The stylized `m` is a darker grey than the other letters. A small grey `POWERED BY`, size 15, stands left of it on the same baseline. It is right aligned and ends 10 pixels before the letters of the wordmark, so a narrower font never widens the gap.
- The top left corner shows the release version of the game, opposite `POWERED BY`: the same grey, size and baseline, left aligned 40 pixels from the edge. Every host gives its real release string, and a screen with none is refused. The installer panel shows it the same way in its own top left corner.
- The installer panel has no filler copy. No sentence reassures about the ROM files. Its buttons are plain text with no box or outline: the focused one is white with a thin line under it and the others are grey.
- ROM rows are centered above the middle with capitals 28 pixels high. Each ROM keeps its slot, so no row moves, is replaced or is removed. The active row is #FFFFFF and reads `Extracting <name>...`. A row that succeeded is #969696 and shows a check mark in place of the three dots, from the moment the next ROM starts or the work is complete.
- A failed or refused row is #FFFFFF, reads `Failed <name>` or `Failed <name>: <reason>` and never has a check mark or the three dots. A host marks it with `motech_extract_screen_fail_rom` while it is the active row, and it stays failed. A reason is shown only when the host gives one. The row is printable ASCII, so no game font needs another glyph.
- The check mark comes from the atlas of the built in font in every font, so no game font needs a glyph for it. A host measures the text of a line and draws what `motech_extract_line_place` gives.
- When the work is done, `Press any button` stands in the middle of the screen at size 48.
- Nothing has a timer: the finished screen waits for the press.
- A start with every installed pack whole has no prompt, with or without a ROM. The line under the bar is #FFFFFF and reads `All files found. No ROM needed`.
- Every game starts in the built in font. The loader finds the game font early and shows no line about fonts. The screen waits 0.5 seconds, then swaps the font only.
- It is one continuous screen. No second loading screen exists. The font swap happens in place: the bar, the wordmark, the number of lines and the position, size, alignment and color of every line are identical before and after it.
- A host settles the size of its window or surface before the first picture. It never opens, closes or resizes a window for the swap.
- A press removes the screen at once, with no fade, slide or tween, and calls the sound of the game, which plays to its end over the next screen.
- MoTech and git hold no game bytes. A game supplies its fonts and its sound from the player's own ROM.

## Packs

The design is MoTech/PackIntegrityStates. The rows are `include/motech/extract_packs.h` and the audit is `include/motech/pack_audit.h`.

- Every text of a pack is a row of the same list, and a host counts these rows in the slots it asks for. A failure that finds no slot takes one more, and the rows then stand closer.
- `Checked <pack>` is #969696 with a check mark. A healthy override mod reads `Checked override mod: <n> files replaced`, since a replaced file is no fault.
- `Failed <pack>: <fault>` is #FFFFFF with no check mark. The fault is `pack missing`, `pack corrupt`, `<n> files missing` or `<n> files corrupt`.
- The paths follow in #D7D7D7, at most 3 rows for a pack. When more files failed, the last one reads `and <n> more`. A path over 48 characters keeps its end after three dots.
- One last #D7D7D7 row reads `No ROM found: <roms>` and names every ROM that was looked for.
- A pack that is extracted again shows `<pack>: <fault>` in #969696 with no check mark, then the row of its ROM, `Checked <pack>` and `Kept <rom>`.
- After an essential pack failed, the line under the bar reads `Stopped. <pack> is required to play`, the bar stays short of its end and the prompt is `Press any button to exit`. The press ends the game and plays no sound.
- After only optional packs failed, the line reads `Starts without <packs>`, the bar is full and the prompt is `Press any button to continue`.
- An essential failure wins over an optional one.
- When the font of the game is in the pack that is gone, the built in font stays.
- A player who never had the essential pack sees none of this. The game asks for the ROM.

## Third boot support screen

The contract is `include/motech/support_splash.h`.

- It opens when `boot_count` is 3 and on no other boot. No seen flag exists.
- The host adds this boot to `boot_count` and has it on disk before it asks, so a crash on the screen never repeats it.
- Headless runs and TestBench runs skip it.
- It has no timer and MoTech makes no network call for it.
- The heading is `I hope you're enjoying {game_name}!`, with the name of the port.
- Two buttons are optional and each stands alone: first the support button, then the button to the other work of the author. The host opens the link of a button on a press.
- `Continue` closes the screen at once.
- The small last line is `This screen will not show again.`
- A game gives `game_name`, for the support button `link_label`, `support_url` and an optional `badge_asset`, and for the other button `more_work_label` and `more_work_url`. MoTech names no payment vendor and has no default link or label. A missing name or half a button is refused on every boot.
