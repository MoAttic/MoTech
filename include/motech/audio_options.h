#ifndef MOTECH_AUDIO_OPTIONS_H
#define MOTECH_AUDIO_OPTIONS_H

#include <stddef.h>
#include <stdint.h>

#include "motech/cvar.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The live audio options of a game: the engine controls and the game's own, in one
 * descriptor table. Every change applies at once, so a game MUST NOT ask for a restart.
 */

/* The engine options. Each id is also the archived cvar that holds its saved value. The four
 * volumes are the cvars of the Audio plugin, see motech/audio.h. */
#define MOTECH_CVAR_S_DEVICE "s_device"               /* key of the output device */
#define MOTECH_CVAR_S_SPEAKERS "s_speakers"           /* key of the speaker layout */
#define MOTECH_CVAR_S_SPATIAL "s_spatial"             /* 1 for spatial audio */
#define MOTECH_CVAR_S_MUTEUNFOCUSED "s_muteunfocused" /* 1 to mute without focus */
#define MOTECH_CVAR_S_LATENCY "s_latency"             /* key of the buffer mode */

/* The most options that one table holds, the engine's own included. */
constexpr size_t MOTECH_AUDIO_OPTIONS_MAX = 64;
/* The most bytes of a saved value or a device key, with its NUL. */
constexpr size_t MOTECH_AUDIO_OPTION_TEXT_MAX = 256;

/**
 * The speaker layout of the output device.
 * @behavior Names what the output backend renders for, or follows the layout that the system
 * reports with AUTO. Saved as "auto", "headphones", "stereo", "surround51" or "surround71".
 * @invariant The values are dense from 0 and each is one bit of a layout mask.
 */
typedef enum MoTechSpeakerLayout {
    MOTECH_SPEAKERS_AUTO = 0,
    MOTECH_SPEAKERS_HEADPHONES,
    MOTECH_SPEAKERS_STEREO,
    MOTECH_SPEAKERS_SURROUND51,
    MOTECH_SPEAKERS_SURROUND71,
    MOTECH_SPEAKERS_COUNT
} MoTechSpeakerLayout;

/**
 * The buffer mode of the output device.
 * @behavior Trades delay against safety from dropouts. Saved as "low", "balanced" or "safe".
 * @invariant The values are dense from 0, from the least buffered to the most.
 */
typedef enum MoTechAudioLatency {
    MOTECH_AUDIO_LATENCY_LOW = 0,
    MOTECH_AUDIO_LATENCY_BALANCED,
    MOTECH_AUDIO_LATENCY_SAFE,
    MOTECH_AUDIO_LATENCY_COUNT
} MoTechAudioLatency;

/**
 * How the output device is open.
 * @behavior Names the device key, the speaker layout, spatial audio and the buffer mode.
 * @invariant The device key is borrowed for the call that takes it.
 */
typedef struct MoTechAudioOutputConfig {
    const char *device;
    uint32_t speakers; /* MoTechSpeakerLayout */
    bool spatial;
    uint32_t latency; /* MoTechAudioLatency */
} MoTechAudioOutputConfig;

/**
 * The output backend of the platform. Every callback is mandatory.
 * @behavior Lists the devices, reopens the output while the game runs and mutes it.
 * @invariant A key names the same device across runs. It is not empty, holds no quote or line
 * break and is shorter than MOTECH_AUDIO_OPTION_TEXT_MAX. A failed apply leaves the previous
 * output playing.
 */
typedef struct MoTechAudioOutputApi {
    void *self;
    size_t (*device_count)(void *self);
    const char *(*device_key)(void *self, size_t index);
    const char *(*device_label)(void *self, size_t index);
    /* Bit 1u << layout for every MoTechSpeakerLayout that the backend renders. */
    uint32_t (*speaker_layouts)(void *self);
    /* MOTECH_ERR_UNSUPPORTED for a config that the current device cannot play. */
    int (*apply)(void *self, const MoTechAudioOutputConfig *config);
    int (*set_muted)(void *self, bool muted);
} MoTechAudioOutputApi;

/**
 * The control that an option shows.
 * @behavior Picks which member of a descriptor holds its callbacks.
 * @invariant A value is 0 to 1 for a toggle and an index for a choice.
 */
typedef enum MoTechAudioOptionKind {
    MOTECH_AUDIO_OPTION_SLIDER = 0,
    MOTECH_AUDIO_OPTION_TOGGLE,
    MOTECH_AUDIO_OPTION_CHOICE
} MoTechAudioOptionKind;

/**
 * The range and live value of a slider.
 * @behavior Reads and writes a number between min and max.
 * @invariant min is below max, step is above 0 and every field is finite or set.
 */
typedef struct MoTechAudioSlider {
    float min;
    float max;
    float step; /* one press of a menu */
    float (*get)(void *user);
    int (*set)(void *user, float value);
} MoTechAudioSlider;

/**
 * The live value of a toggle.
 * @behavior Reads and writes on or off.
 * @invariant Both callbacks are set.
 */
typedef struct MoTechAudioToggle {
    bool (*get)(void *user);
    int (*set)(void *user, bool on);
} MoTechAudioToggle;

/**
 * The entries and live value of a choice. The entries may change while the game runs.
 * @behavior Lists the entries and reads and writes the index of the picked one.
 * @invariant key is the saved form and follows the rules of a device key, label is shown. get
 * returns count or more while no entry is picked.
 */
typedef struct MoTechAudioChoice {
    size_t (*count)(void *user);
    const char *(*key)(void *user, size_t index);
    const char *(*label)(void *user, size_t index);
    size_t (*get)(void *user);
    int (*set)(void *user, size_t index);
} MoTechAudioChoice;

/**
 * One option of the table. A game describes each of its own options with one.
 * @behavior Names the option, its control, its live callbacks and the cvar that saves it.
 * @invariant The strings and user are borrowed and outlive the table. A setter returns MOTECH_OK
 * once the value is live, or a negative status and keeps the old value.
 */
typedef struct MoTechAudioOptionDesc {
    const char *id;                     /* unique in the table */
    const char *label;                  /* shown in a menu */
    MOTECH_NULLABLE(const char *) cvar; /* nullptr for an option that is not saved */
    uint32_t kind;                      /* MoTechAudioOptionKind */
    void *user;                         /* passed to every callback */
    union {
        MoTechAudioSlider slider;
        MoTechAudioToggle toggle;
        MoTechAudioChoice choice;
    };
} MoTechAudioOptionDesc;

/**
 * Hears of a saved or typed value that could not go live.
 * @behavior Gets the option id, the refused text and the status of the refusal.
 * @invariant The strings are valid during the call only.
 */
typedef void (*MoTechAudioRefusedFn)(void *user, const char *id, const char *text, int status);

/**
 * What the table is built over. Every field is stated by the host.
 * @behavior Names the cvars, the output backend, how it is open now and the focus state.
 * @invariant output is copied. The cvar registry and the backend outlive the table.
 */
typedef struct MoTechAudioOptionsDesc {
    MoTechCvarRegistry *cvars; /* holds the four volume cvars of the Audio plugin */
    const MoTechAudioOutputApi *output;
    MoTechAudioOutputConfig opened; /* how the host opened the output */
    bool focused;
    bool mute_unfocused; /* the game's own value for s_muteunfocused */
    MoTechAudioRefusedFn refused;
    void *refused_user;
} MoTechAudioOptionsDesc;

/**
 * The audio options table.
 * @behavior Holds the engine options and the registered game options and applies changes live.
 * @invariant A saved option and its cvar agree after every successful change.
 */
typedef struct MoTechAudioOptions MoTechAudioOptions;

/**
 * Creates the table with the engine options.
 * @behavior Registers master, sfx, music and voice volume, output device, speaker layout, spatial
 * audio, mute on focus loss and buffer mode in that order, and mutes or unmutes the output.
 * @invariant Returns MOTECH_ERR_INVALID for a missing field, an incomplete backend or an opened
 * config that names an unlisted device or layout, MOTECH_ERR_NOT_FOUND when a volume cvar is not
 * registered and MOTECH_ERR_NOMEM without memory. out is nullptr after a failure.
 */
[[nodiscard]] int motech_audio_options_create(const MoTechAudioOptionsDesc *desc,
                                              MoTechAudioOptions **out);
/**
 * Destroys the table.
 * @behavior Stops watching the cvars and frees the table.
 * @invariant The cvars keep their values and the output stays as it is.
 */
void motech_audio_options_destroy(MoTechAudioOptions *options);
/**
 * Adds a game option.
 * @behavior Appends the option. With a cvar it creates the archived cvar from the live value, or
 * adopts an existing one, and from then on a change of the cvar goes live at once.
 * @invariant Nothing is added on failure: MOTECH_ERR_INVALID for a broken descriptor, a read only
 * or simulation cvar or a choice with no picked entry, MOTECH_ERR_EXISTS for a used id or cvar,
 * MOTECH_ERR_FULL past MOTECH_AUDIO_OPTIONS_MAX.
 */
[[nodiscard]] int motech_audio_options_register(MoTechAudioOptions *options,
                                                const MoTechAudioOptionDesc *desc);
/**
 * Puts the saved values live. Call it once after the config ran and every option is registered.
 * @behavior Applies every cvar in table order and reports each refusal to the refused callback.
 * @invariant Returns the count of refusals, or MOTECH_ERR_INVALID for a null table. A refused
 * cvar keeps its text, so an absent device is picked again once it is back.
 */
[[nodiscard]] int motech_audio_options_load(MoTechAudioOptions *options);
/**
 * Counts the options.
 * @behavior Returns the number of options in the table.
 * @invariant A null table counts 0.
 */
size_t motech_audio_options_count(const MoTechAudioOptions *options);
/**
 * Reads an option by position, for a menu.
 * @behavior Returns the descriptor at the index, or nullptr past the end.
 * @invariant The pointer lives as long as the table. Change values through the table only.
 */
MOTECH_NULLABLE(const MoTechAudioOptionDesc *)
motech_audio_options_at(const MoTechAudioOptions *options MOTECH_BORROWED, size_t index);
/**
 * Finds an option by id.
 * @behavior Returns the descriptor of the id, or nullptr when it is unknown.
 * @invariant The table is not changed.
 */
MOTECH_NULLABLE(const MoTechAudioOptionDesc *)
motech_audio_options_find(const MoTechAudioOptions *options MOTECH_BORROWED, const char *id);
/**
 * Reads the live value of an option.
 * @behavior Writes the slider value, 0 or 1 for a toggle, or the index of a choice.
 * @invariant Returns MOTECH_ERR_NOT_FOUND for an unknown id or a choice with no picked entry, and
 * then leaves out unchanged.
 */
[[nodiscard]] int motech_audio_options_value(const MoTechAudioOptions *options, const char *id,
                                             float *out);
/**
 * Changes an option while the game runs.
 * @behavior Calls the setter and saves the new live value in the cvar of the option.
 * @invariant Returns MOTECH_ERR_INVALID for a value outside the control, MOTECH_ERR_NOT_FOUND for
 * an unknown id, or the status of the setter. A failed call saves nothing.
 */
[[nodiscard]] int motech_audio_options_set(MoTechAudioOptions *options, const char *id,
                                           float value);
/**
 * Moves an option one press of a menu.
 * @behavior Steps a slider within its range, flips a toggle or cycles a choice.
 * @invariant direction is -1 or 1. The statuses are those of motech_audio_options_set.
 */
[[nodiscard]] int motech_audio_options_nudge(MoTechAudioOptions *options, const char *id,
                                             int direction);
/**
 * Tells the table that the window gained or lost focus.
 * @behavior Mutes the output without focus while mute on focus loss is on.
 * @invariant Voices keep playing while muted. Returns the status of the backend.
 */
[[nodiscard]] int motech_audio_options_set_focus(MoTechAudioOptions *options, bool focused);

#endif
