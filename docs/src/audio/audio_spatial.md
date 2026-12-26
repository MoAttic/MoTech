<!-- motech:generated, do not edit by hand -->
[Prev](audio_options.md) | [Up](../../Home.md) | [Next](../character_blend/character_blend.md)

# audio_spatial

The spatial sound contract in three parts: where a sound sits for its listener, the render of one voice into a stereo bus and the output stage for headphones or surround speakers. Every time constant is in seconds or hertz, so any sample rate above 0 works. A device that changes its rate MUST get a new output stage.

- Module: `audio`
- Header: `include/motech/audio_spatial.h`
- Source: `src/audio/audio_spatial.c`

## Types

- `MoTechSpatialListener`: Holds the place of the head, where it looks and which way is up.
- `MoTechSpatialCurve`: NONE keeps the gain at 1. RANGE is (1 - (d / distance)^2)^power and silent from `distance` on. INVERSE is 1 up to `distance` and then distance / (distance + power * (d - distance)), so power 1 halves the gain with each doubling.
- `MoTechSpatialEmitter`: Names its place, its size, its gain at the source and its fade. Within `radius` of the axis through the head of the listener the sound narrows to the middle, so a sound on top of its listener does not jump between the sides.
- `MoTechSpatialOcclusion`: Scales the sound and names the cutoff of its low pass.
- `MoTechSpatialPlacement`: Holds the direction for an HRTF, the split between two channels and the same split as the gain and the pan of MoTechPlayDesc. Angles are radians in the frame of the head.
- `MoTechSpatialVoice`: Holds the gliding gains and the low pass, so moves and blocks join without a click.
- `MoTechSpatialBlock`: Names the mono source, the interleaved stereo bus that it is added to and the rate.
- `MoTechSpatialHooks`: occlude answers what stands between two points, such as with a ray cast. It is asked once for each placement that can be heard. hrtf replaces the stereo split: it adds the block to the bus for the direction of the placement. Distance, occlusion and the glide are applied to the block already.
- `MoTechSpatialScene`: Names every listener of this output, such as each seat of a split screen.
- `MoTechSpatialOutput`: Turns the finished stereo mix into the channels of a speaker layout.

## Functions

- `motech_spatial_place`: Writes the distance, the direction, the fade and the split of the sound.
- `motech_spatial_voice_render`: Filters the block at the cutoff, glides to the gains of the placement and adds the result through hrtf when the hooks have it, else through left and right. Returns the frame count.
- `motech_spatial_output_create`: HEADPHONES feeds each ear the far channel too, later and duller, as the head does. STEREO passes the mix on. SURROUND51 and SURROUND71 spread it over the speakers in the order front left, front right, centre, bass, rear left, rear right, side left, side right. The bass channel is silent.
- `motech_spatial_output_destroy`: Frees the stage and its delay.
- `motech_spatial_output_channels`: Returns 2, 6 or 8.
- `motech_spatial_output_apply`: Writes `frames` frames of motech_spatial_output_channels samples and returns the frame count.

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
