<!-- motech:generated, do not edit by hand -->
[Prev](powered_by.md) | [Up](../../Home.md) | [Next](support_tap.md)

# support_splash

The one time support screen: it opens on the third boot of a game and on no other. It holds the trigger and the plain copy. It draws nothing, reads and writes no file, makes no network call and has no timer: a host draws the rows in the menu of its game and closes them on a press. A game gives its name and the link and label of each of its two optional buttons, the support button and the button to the other work of its author. A caller MUST check the status of a call before it reads an output.

- Module: `ui`
- Header: `include/motech/support_splash.h`
- Source: `src/ui/support_splash.c`

## Types

- `MoTechSupportSplashConfig`: Holds the name of the port, for the support button the address of the link, the label of the button and the image a host shows on it, and for the other work button its label and address.
- `MoTechSupportSplashRun`: Tells whether the run has no window and whether TestBench drives it.
- `MoTechSupportSplash`: Holds the texts from the top of the screen to its bottom.

## Functions

- `motech_support_splash_open`: Opens when boot_count is MOTECH_SUPPORT_SPLASH_BOOT, unless the run is headless or a TestBench run. It then fills out and sets opened. Otherwise opened is false and out is empty. boot_count is 1 on the first boot. A host MUST add this boot to it and have it on disk before the call, so that a crash on the screen counts and the next boot is past it.

---

## Related

- Module: `ui`
- Uses:
  - [status](../../include/motech/status.md)
  - [text](../core/text.md)
- Used By:
  - [support_tap](support_tap.md)
