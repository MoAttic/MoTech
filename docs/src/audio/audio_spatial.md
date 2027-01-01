<!-- motech:generated, do not edit by hand -->
[Prev](audio_options.md) | [Up](../../Home.md) | [Next](music.md)

# audio_spatial

The spatial sound contract in three parts: where a sound sits for its listener, the render of one voice into the bus of a speaker layout and the output stage that shapes a finished stereo bus. Every time constant is in seconds or hertz, so any sample rate above 0 works. A device that changes its rate MUST get a new output stage. Nothing here clamps to full scale. The order of a mix is: positioned voices into a bus of their own, music and menus into another one, the output stage on a stereo bus that needs it, then motech_audio_limit over all of them and 16 bit last. On headphones the positioned bus alone gets the crossfeed. On surround speakers the positioned voices go to the speakers around them and need no output stage, which then only spreads the music.

- Module: `audio`
- Header: `include/motech/audio_spatial.h`
- Source: `src/audio/audio_spatial.c`

## Types

- `MoTechSpatialListener`: Holds the place of the head, where it looks and which way is up.
- `MoTechSpatialSeats`: Holds them without gaps in the order of their seats, ready for a MoTechSpatialScene. Its capacity is the one the game asked for, so no number of players is built in.
- `MoTechSpatialCurve`: NONE keeps the gain at 1. RANGE is (1 - (d / distance)^2)^power and silent from `distance` on. INVERSE is 1 up to `distance` and then distance / (distance + power * (d - distance)), so power 1 halves the gain with each doubling. LINEAR is a straight line from 1 at the source to `floor` at `distance` and stays there, so with a floor above 0 it is never silent.
- `MoTechSpatialEmitter`: Names its place, its size, its gain at the source and its fade. Within `radius` of the axis through the head of the listener the sound narrows to the middle, so a sound on top of its listener does not jump between the sides.
- `MoTechSpatialOcclusion`: Scales the sound and names the cutoff of its low pass.
- `MoTechSpatialPlacement`: Holds the direction for an HRTF, the split between two channels and the same split as the gain and the pan of MoTechPlayDesc. Angles are radians in the frame of the head.
- `MoTechSpatialVoice`: Holds the gliding gains and the low pass, so moves and blocks join without a click.
- `MoTechSpatialBlock`: Names the mono source, the interleaved bus that it is added to, the rate and the speakers that the bus is for.
- `MoTechSpatialHooks`: occlude answers what stands between two points, such as with a ray cast. It is asked once for each placement that can be heard. hrtf replaces the split of a layout with two channels: it adds the block to the bus for the direction of the placement. Distance, occlusion and the glide are applied to the block already. Surround speakers never ask it.
- `MoTechSpatialScene`: Names every listener of this output, such as each seat of a split screen.
- `MoTechSpatialOutput`: Turns a finished stereo bus into the channels of a speaker layout.

## Functions

- `motech_spatial_seats_create`: Allocates room for a listener of each of them. The set has no listener yet.
- `motech_spatial_seats_destroy`: Frees the set and its listeners.
- `motech_spatial_seat_set`: Adds the seat when it has no listener yet, else replaces its listener.
- `motech_spatial_seats_clear`: Leaves no seat, so a match with fewer seats has none of the one before. Call it when a match resets, before the seats of the next one are set.
- `motech_spatial_seats_count`: Returns the length of motech_spatial_seats_listeners and motech_spatial_seats_indices.
- `motech_spatial_seats_listeners`: Returns them in the order of their seats.
- `motech_spatial_seats_indices`: Entry i is the seat of listener i, so MoTechSpatialPlacement.listener finds its seat.
- `motech_spatial_place`: Writes the distance, the direction, the fade and the split of the sound.
- `motech_spatial_voice_render`: Filters the block at the cutoff, glides to the gains of the placement and adds the result. Two channels get it through hrtf when the hooks have it, else through left and right. Surround speakers get it from the two of them that stand around its azimuth, so a sound behind the listener comes from behind, and from all of them alike as its focus goes to 0. The bass channel is silent. Returns the frame count.
- `motech_spatial_output_create`: HEADPHONES feeds each ear the far channel too, later and duller, as the head does. STEREO passes the bus on. SURROUND51 and SURROUND71 spread it over the speakers in the order front left, front right, centre, bass, rear left, rear right, side left, side right. The bass channel is silent.
- `motech_spatial_output_destroy`: Frees the stage and its delay.
- `motech_spatial_output_channels`: Returns 2, 6 or 8.
- `motech_spatial_output_apply`: Writes `frames` frames of motech_spatial_output_channels samples and returns the frame count. The two paths of the crossfeed add up to 1.08, so a sample can pass full scale. It stays whole for motech_audio_limit, which comes after this stage.

---

## Related

- Module: `audio`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [vec3](../../include/motech/vec3.md)
  - [audio_options](audio_options.md)
  - [plugin](../core/plugin.md)
- Used By: none
