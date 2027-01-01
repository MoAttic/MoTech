<!-- motech:generated, do not edit by hand -->
[Prev](support_splash.md) | [Up](../../Home.md) | [Next](ui.md)

# support_tap

Touch taps on the support screen, and on no other screen. A tap is a finger that goes down inside a row and comes up inside the same row. A host opts in by handing the fingers of its support screen to motech_support_tap_step while that screen is up, and MUST NOT hand them to any other menu. The module opens nothing itself: the host opens the address of a link row with its own opener and closes the screen on Continue. A caller MUST check the status of a call before it reads an output.

- Module: `ui`
- Header: `include/motech/support_tap.h`
- Source: `src/ui/support_tap.c`

## Types

- `MoTechSupportRow`: Names the support link, the link to the other work of the author and Continue.
- `MoTechSupportRows`: Holds one rectangle for each row, in the units of the touch points.
- `MoTechSupportTouchPhase`: Names the start, the end and the loss of a touch.
- `MoTechSupportTouch`: Holds the id of the finger, what it did and where.
- `MoTechSupportTap`: Holds the row a finger went down in and that finger.
- `MoTechSupportTapped`: Holds the row that was tapped and, for a link row, the address to open.

## Functions

- `motech_support_tap_step`: A finger that goes down in a row starts a tap there. One tap runs at a time, so other fingers do nothing until it ends. The tap presses its row when its finger comes up inside that row. A finger that comes up elsewhere and a cancel end the tap and press nothing. A link row the game has no button for takes no tap. A splash that never opened takes none at all.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
  - [support_splash](support_splash.md)
  - [ui](ui.md)
- Used By: none
