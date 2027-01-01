#ifndef MOTECH_AUDIO_SPATIAL_H
#define MOTECH_AUDIO_SPATIAL_H

#include <stddef.h>
#include <stdint.h>

#include "motech/audio_options.h"
#include "motech/plugin.h"
#include "motech/safety.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module The spatial sound contract in three parts: where a sound sits for its listener, the
 * render of one voice into the bus of a speaker layout and the output stage that shapes a finished
 * stereo bus. Every time constant is in seconds or hertz, so any sample rate above 0 works. A
 * device that changes its rate MUST get a new output stage.
 *
 * Nothing here clamps to full scale. The order of a mix is: positioned voices into a bus of their
 * own, music and menus into another one, the output stage on a stereo bus that needs it, then
 * motech_audio_limit over all of them and 16 bit last. On headphones the positioned bus alone gets
 * the crossfeed. On surround speakers the positioned voices go to the speakers around them and need
 * no output stage, which then only spreads the music.
 */

/**
 * The ears of one player. The conventions are those of motech/scene.h: a right handed world whose
 * right side is forward cross up.
 * @behavior Holds the place of the head, where it looks and which way is up.
 * @invariant forward and up are finite, not zero and not parallel. They need no unit length and
 * need not be perpendicular. A game that pans by heading alone passes a level forward.
 */
typedef struct MoTechSpatialListener {
    MoTechVec3 position;
    MoTechVec3 forward;
    MoTechVec3 up;
} MoTechSpatialListener;

/**
 * The listeners of the seats that play now.
 * @behavior Holds them without gaps in the order of their seats, ready for a MoTechSpatialScene.
 * Its capacity is the one the game asked for, so no number of players is built in.
 * @invariant Only the seat calls change it.
 */
typedef struct MoTechSpatialSeats MoTechSpatialSeats;

/**
 * Creates a set for the seats 0 to capacity - 1.
 * @behavior Allocates room for a listener of each of them. The set has no listener yet.
 * @invariant Returns MOTECH_ERR_INVALID for a missing out, a capacity of 0 or one whose size in
 * bytes does not fit a size_t, and MOTECH_ERR_NOMEM without memory. out is nullptr after a
 * failure.
 */
[[nodiscard]] int motech_spatial_seats_create(size_t capacity, MoTechSpatialSeats **out);
/**
 * Destroys a set of seats.
 * @behavior Frees the set and its listeners.
 * @invariant A null set is ignored.
 */
void motech_spatial_seats_destroy(MoTechSpatialSeats *seats);
/**
 * Moves the listener of a seat.
 * @behavior Adds the seat when it has no listener yet, else replaces its listener.
 * @invariant Returns MOTECH_ERR_INVALID and changes nothing on a null argument, a seat at or above
 * the capacity or a listener that breaks the rule of MoTechSpatialListener. It allocates nothing.
 */
[[nodiscard]] int motech_spatial_seat_set(MoTechSpatialSeats *seats, uint32_t seat,
                                          const MoTechSpatialListener *listener);
/**
 * Forgets every listener.
 * @behavior Leaves no seat, so a match with fewer seats has none of the one before. Call it when a
 * match resets, before the seats of the next one are set.
 * @invariant A null argument is ignored. A scene without a listener is refused by
 * motech_spatial_place, so a game plays no positioned sound while the count is 0.
 */
void motech_spatial_seats_clear(MoTechSpatialSeats *seats);
/**
 * Counts the seats that have a listener.
 * @behavior Returns the length of motech_spatial_seats_listeners and motech_spatial_seats_indices.
 * @invariant A null set has 0.
 */
size_t motech_spatial_seats_count(const MoTechSpatialSeats *seats);
/**
 * The listeners, for MoTechSpatialScene.listeners.
 * @behavior Returns them in the order of their seats.
 * @invariant A null set has nullptr. The address holds until the set is destroyed.
 */
const MoTechSpatialListener *motech_spatial_seats_listeners(const MoTechSpatialSeats *seats);
/**
 * The seat of each listener.
 * @behavior Entry i is the seat of listener i, so MoTechSpatialPlacement.listener finds its seat.
 * @invariant A null set has nullptr. The address holds until the set is destroyed.
 */
const uint32_t *motech_spatial_seats_indices(const MoTechSpatialSeats *seats);

/**
 * How a sound fades with distance d.
 * @behavior NONE keeps the gain at 1. RANGE is (1 - (d / distance)^2)^power and silent from
 * `distance` on. INVERSE is 1 up to `distance` and then distance / (distance + power * (d -
 * distance)), so power 1 halves the gain with each doubling. LINEAR is a straight line from 1 at
 * the source to `floor` at `distance` and stays there, so with a floor above 0 it is never silent.
 * @invariant The values are dense from 0.
 */
typedef enum MoTechSpatialCurve {
    MOTECH_SPATIAL_CURVE_NONE = 0,
    MOTECH_SPATIAL_CURVE_RANGE,
    MOTECH_SPATIAL_CURVE_INVERSE,
    MOTECH_SPATIAL_CURVE_LINEAR,
    MOTECH_SPATIAL_CURVE_COUNT
} MoTechSpatialCurve;

/**
 * One sound in the world.
 * @behavior Names its place, its size, its gain at the source and its fade. Within `radius` of the
 * axis through the head of the listener the sound narrows to the middle, so a sound on top of its
 * listener does not jump between the sides.
 * @invariant radius and gain are finite and not negative, and radius 0 is a point. distance and
 * power are finite and above 0 and are not read under MOTECH_SPATIAL_CURVE_NONE. LINEAR reads
 * floor, from 0 to 1, in the place of power. No other curve reads floor.
 */
typedef struct MoTechSpatialEmitter {
    MoTechVec3 position;
    float radius; /* in units of the world */
    float gain;
    uint32_t curve; /* MoTechSpatialCurve */
    float distance; /* in units of the world */
    float power;
    float floor; /* the share of the gain that distance leaves */
} MoTechSpatialEmitter;

/**
 * What stands between a listener and a sound.
 * @behavior Scales the sound and names the cutoff of its low pass.
 * @invariant gain is 0 to 1. cutoff_hz is above 0, and INFINITY for an open path.
 */
typedef struct MoTechSpatialOcclusion {
    float gain;
    float cutoff_hz;
} MoTechSpatialOcclusion;

/**
 * Where one sound sits for the listener that hears it.
 * @behavior Holds the direction for an HRTF, the split between two channels and the same split as
 * the gain and the pan of MoTechPlayDesc. Angles are radians in the frame of the head.
 * @invariant left^2 + right^2 is 1, so a sound keeps its power as it moves. gain is attenuation
 * times the louder of left and right.
 */
typedef struct MoTechSpatialPlacement {
    size_t listener;   /* index of the nearest listener */
    float distance;    /* never above FLT_MAX */
    float azimuth;     /* 0 ahead, positive to the right, pi behind */
    float elevation;   /* positive above */
    float focus;       /* 1 for a clear direction, down to 0 on the axis of the head */
    float attenuation; /* source gain times fade times occlusion */
    float cutoff_hz;   /* INFINITY for an open path */
    float left;
    float right;
    float gain; /* for MoTechPlayDesc.gain and MoTechAudioApi.set_gain */
    float pan;  /* for MoTechPlayDesc.pan */
} MoTechSpatialPlacement;

/* The most channels of a speaker layout. */
constexpr size_t MOTECH_SPATIAL_MAX_CHANNELS = 8;

/**
 * The render state of one voice.
 * @behavior Holds the gliding gains and the low pass, so moves and blocks join without a click.
 * @invariant A value that is zero but for `user` is a fresh voice, which starts at its placement
 * with no glide. Only motech_spatial_voice_render changes the other members.
 */
typedef struct MoTechSpatialVoice {
    void *user; /* the game's, such as the filter state of the HRTF of this voice */
    float level;
    float gains[MOTECH_SPATIAL_MAX_CHANNELS];
    float low;
    bool started;
} MoTechSpatialVoice;

/**
 * One run of samples of a voice. 1.0 is full scale.
 * @behavior Names the mono source, the interleaved bus that it is added to, the rate and the
 * speakers that the bus is for.
 * @invariant mono holds `frames` samples, bus holds as many for each channel of the layout and they
 * do not overlap. layout is one that motech_spatial_output_create takes.
 */
typedef struct MoTechSpatialBlock {
    const float *mono;
    float *bus;
    size_t frames;
    uint32_t sample_rate; /* any rate above 0, which may change from block to block */
    uint32_t layout;      /* MoTechSpeakerLayout, never MOTECH_SPEAKERS_AUTO */
} MoTechSpatialBlock;

/* The most frames that one call of the hrtf hook gets. */
constexpr size_t MOTECH_SPATIAL_HOOK_FRAMES = 256;

/**
 * The seams of a game or a plugin. Each callback may be nullptr.
 * @behavior occlude answers what stands between two points, such as with a ray cast. It is asked
 * once for each placement that can be heard. hrtf replaces the split of a layout with two channels:
 * it adds the block to the bus for the direction of the placement. Distance, occlusion and the
 * glide are applied to the block already. Surround speakers never ask it.
 * @invariant occlude writes both members of `out`. Both return MOTECH_OK or a negative status,
 * which ends the call. hrtf runs on the thread that mixes, so it must not block.
 */
typedef struct MoTechSpatialHooks {
    MoTechTableHeader table;
    void *self;
    int (*occlude)(void *self, MoTechVec3 ear, MoTechVec3 source, MoTechSpatialOcclusion *out);
    int (*hrtf)(void *self, MoTechSpatialVoice *voice, const MoTechSpatialPlacement *placement,
                const MoTechSpatialBlock *block);
} MoTechSpatialHooks;

/**
 * Who listens to an output.
 * @behavior Names every listener of this output, such as each seat of a split screen.
 * @invariant count is above 0. A sound for one seat names that listener alone.
 */
typedef struct MoTechSpatialScene {
    const MoTechSpatialListener *listeners;
    size_t count;
    MOTECH_NULLABLE(const MoTechSpatialHooks *) hooks;
} MoTechSpatialScene;

/**
 * Places a sound for the nearest listener. Call it when the sound starts and each time that it or
 * a listener moves.
 * @behavior Writes the distance, the direction, the fade and the split of the sound.
 * @invariant out is unchanged after a failure: MOTECH_ERR_INVALID for a missing argument, no
 * listener or a member out of range, MOTECH_ERR_CONTRACT for an occlusion out of range, the status
 * of motech_table_check for the hooks or the status of occlude.
 */
[[nodiscard]] int motech_spatial_place(const MoTechSpatialScene *scene,
                                       const MoTechSpatialEmitter *emitter,
                                       MoTechSpatialPlacement *out);

/**
 * Adds one voice to the bus of a speaker layout.
 * @behavior Filters the block at the cutoff, glides to the gains of the placement and adds the
 * result. Two channels get it through hrtf when the hooks have it, else through left and right.
 * Surround speakers get it from the two of them that stand around its azimuth, so a sound behind
 * the listener comes from behind, and from all of them alike as its focus goes to 0. The bass
 * channel is silent. Returns the frame count.
 * @invariant The squares of the gains add up to 1 on every layout. The sound does not depend on how
 * it is cut into blocks. It allocates nothing. Returns MOTECH_ERR_INVALID and changes nothing for a
 * missing argument, a rate of 0, a layout without channels, frames above INT_MAX, a sample that is
 * not finite or a placement out of range, and the status of motech_table_check for the hooks. A
 * failed hrtf ends the call with its status and leaves the bus partly mixed.
 */
[[nodiscard]] int motech_spatial_voice_render(MoTechSpatialVoice *voice,
                                              const MoTechSpatialPlacement *placement,
                                              const MoTechSpatialBlock *block,
                                              MOTECH_NULLABLE(const MoTechSpatialHooks *) hooks);

/**
 * The stage that shapes a stereo bus for the speakers.
 * @behavior Turns a finished stereo bus into the channels of a speaker layout.
 * @invariant It holds the state of one stream at one rate.
 */
typedef struct MoTechSpatialOutput MoTechSpatialOutput;

/**
 * Creates an output stage for a MoTechSpeakerLayout.
 * @behavior HEADPHONES feeds each ear the far channel too, later and duller, as the head does.
 * STEREO passes the bus on. SURROUND51 and SURROUND71 spread it over the speakers in the order
 * front left, front right, centre, bass, rear left, rear right, side left, side right. The bass
 * channel is silent.
 * @invariant Returns MOTECH_ERR_INVALID for a missing out, a rate of 0 or a layout that is none of
 * those four, so the host resolves MOTECH_SPEAKERS_AUTO first, and MOTECH_ERR_NOMEM without
 * memory. out is nullptr after a failure.
 */
[[nodiscard]] int motech_spatial_output_create(uint32_t layout, uint32_t sample_rate,
                                               MoTechSpatialOutput **out);
/**
 * Destroys an output stage.
 * @behavior Frees the stage and its delay.
 * @invariant A null stage is ignored.
 */
void motech_spatial_output_destroy(MoTechSpatialOutput *output);
/**
 * Counts the channels of an output stage.
 * @behavior Returns 2, 6 or 8.
 * @invariant A null stage has 0.
 */
size_t motech_spatial_output_channels(const MoTechSpatialOutput *output);
/**
 * Shapes one block of a stereo bus.
 * @behavior Writes `frames` frames of motech_spatial_output_channels samples and returns the frame
 * count. The two paths of the crossfeed add up to 1.08, so a sample can pass full scale. It stays
 * whole for motech_audio_limit, which comes after this stage.
 * @invariant Finite samples of any size give a finite output. out may be the mix itself for two
 * channels and must not overlap it for more. It allocates nothing. Returns MOTECH_ERR_INVALID and
 * changes nothing for a missing argument, frames above INT_MAX or a sample that is not finite.
 */
[[nodiscard]] int motech_spatial_output_apply(MoTechSpatialOutput *output, const float *mix,
                                              float *out, size_t frames);

#endif
