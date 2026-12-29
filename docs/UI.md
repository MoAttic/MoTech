[Up](Home)

# UI Regions

`motech/ui_region.h` lays a whole screen out as nine regions. It draws nothing. All sizes are surface units, so a caller derives them from the surface (`motech/viewport.h`) and no screen shape is assumed.

Call reference: [ui_region](src/ui/ui_region.md). Related: [rom_screen](src/ui/rom_screen.md), [extract_screen](src/ui/extract_screen.md), [Tenets](Tenets).

## Regions

`motech_ui_region_layout` takes the surface size and four borders and writes nine rectangles, row by row from the top left. Corners take the border sizes. Edges and the center take the rest, so a wider surface widens the middle column and a taller one the middle row. Borders that do not fit shrink together.

## Policies

`motech_ui_region_place` puts content of a natural size into one region.

- `FIXED`: the natural size. It shrinks evenly only when it does not fit.
- `REPEAT`: as many whole copies as fit, as one centered block. One copy shrinks to fit.
- `FILL`: the largest size of the same shape that fits.
- `STRETCH`: the whole region. The shape may change, so it is only for content with no shape, such as a flat color.

A single `FIXED` or `FILL` copy hugs the screen edge of its region: the top left region puts it top left, the top region puts it top center and the center region centers it.

## No Stretching

Stretching UI to fit an aspect ratio is a forbidden anti-pattern. A wider or taller screen never changes the shape of art, text or icons. This holds in every game and on every wide or tall surface.

- Frames, panels and buttons are cut with `motech_ui_nine_slice` or `motech_ui_region_layout`. Corners keep their shape. An edge or the center grows only when its art is flat along that axis. Patterned art repeats.
- Side art sits in rails that keep its aspect. Place it with `FIXED`, `FILL` or `REPEAT`, never `STRETCH`.
- Extra room goes to the middle column or row, evenly on both sides.

## Transitions

`motech/ui.h` moves a page by elapsed seconds, so it reads the same at any refresh rate. It knows nothing of any menu.

- `MoTechUiPage` runs `CLOSED`, `ENTER`, `OPEN` and `EXIT`. Call open, close and advance. A turn around keeps the progress, so nothing jumps.
- `MoTechUiStack` holds nested subpages. Push and pop move the child. The parent slides or fades by `motech_ui_stack_cover`.
- Draw from `motech_ui_page_value`. It is the crossfade alpha. `motech_ui_slide_rect`, `motech_ui_door_rects` and `motech_ui_expand_rect` turn it into motion without scaling art. `motech_ui_stage` runs motions one after another.

## Screen Types

`motech/ui_screen.h` states each kind of screen as constant data, a `MoTechUiScreenType`. Every screen type MUST declare:

- How it cuts into nine: the framing (surface, safe zone or center column) and its borders.
- Its content slots. Each has an id, a region, a padding, a natural size and `FIXED`, `FILL` or `REPEAT`. `STRETCH` is refused.
- Its enter and exit durations and sound cue ids. A cue id of 0 is silent.

Borders, paddings and sizes are fractions of the frame's shorter side, so no screen shape stretches them. Open and close pages with `motech_ui_screen_open` and `motech_ui_screen_close` and play the cue they return. For a stack, ask `motech_ui_screen_cue` with the phases before and after. A silent type, such as a boot screen, returns no cue on any change.

## Options Pages

A player always finds the same full options, from the main menu and from the pause menu in a match. [Tenets](Tenets) holds the rule.

- Build the pages once and open them from both menus. No menu has a copy or a shorter list of its own.
- Every page, control, name and order is the same in both places.
- A change applies at once and is heard or seen behind the menu. No page asks for a restart or for the end of the match.
- An option that has no effect now stays in its place and says why.

## Widening Grid

`motech_ui_region_grid` centers a grid of equal slots in any rectangle. It starts at `min_columns` by `min_rows` and adds one column on each side at once, so the grid stays symmetric and its column parity never changes. Rows grow the same way. When the fewest slots do not fit, slots and gaps shrink evenly.

`motech_ui_region_slot` reads one rectangle of a grid or of a placement.

## Screen Input And Text

- [pointer](src/pointer/pointer.md): every box of a list has its own id, focusable or not. A repeated id is `MOTECH_ERR_INVALID`.
- [viewport](src/viewport/viewport.md): `motech_viewport_inset` refuses insets that leave no area, also when float rounding removes it on a tiny surface.
- [font](src/ui/font.md): a pixel size is finite and at least `FLT_MIN`.
- [interp](src/interp/interp.md): `motech_interp_cadence_due` refuses a rate that is not finite and above 0, a tick count above 2 to the 53rd power, a total that reaches it and a `last_frame` ahead of the frames due.

## 3D Previews

A turning model in a menu, a showcase and a pickup in the world share one path.

- `motech_viewport_embed_fit` puts the model into its bay.
- `motech_interp_spin` gives its turn from elapsed seconds alone. A menu passes the seconds since it opened. A thing of the world passes those of `motech_interp_tick_seconds`, which lie between two ticks. No speed is a count of frames.
- Draw the model and the shadow it casts with the one rotation of the pose, so both turn together.
- `motech_preview_light` aims one light from above, left and in front, so a ledge casts its shadow on the face below it. A preview shades itself by default. A title that draws with the shadow atlas of `motech/shadow.h` names the model as a caster. Give it the directions of the screen. A title that mirrors an axis gives the mirrored direction, and the light keeps its place on the screen. The light does not turn with the model.
- `motech_preview_light_scene` makes a `MoTechLight` and a `MoTechLevelLight` of it. A title with its own lighting reads the sRGB bytes, ambient 64, 70, 82 and diffuse 182, 174, 162, and `to_light`, which points from the model to the light.
- A bump on the model is the `normal_map` of its `MoTechMaterial`.

## Refusals

Every `motech/ui_region.h` call returns a status and leaves its output unchanged on failure. A size that is not finite or not usable is `MOTECH_ERR_INVALID`. More than `MOTECH_UI_REGION_MAX_SLOTS` slots on one axis is `MOTECH_ERR_FULL`. An empty region is not a failure: it gives a run of 0 columns and 0 rows.
