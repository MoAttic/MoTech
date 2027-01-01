#ifndef MOTECH_MUSIC_CATALOG_H
#define MOTECH_MUSIC_CATALOG_H

#include <stddef.h>
#include <stdint.h>

#include "motech/music.h"
#include "motech/music_meta.h"
#include "motech/music_stack.h"
#include "motech/pack.h"
#include "motech/pack_fault.h"
#include "motech/rng.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The music of a game as data: named cues, the songs of each and how a song is picked. The
 * names belong to the packs, and the engine knows none of them. Every layer of a vfs may hold a
 * MOTECH_MUSIC_FILE. A cue of a higher layer takes the place of the whole cue of the same name.
 *
 * A song needs no entry to be replaced. A file with the path of a listed song and the ending .ogg
 * or .wav, in a higher layer, plays in its place. So does music/<cue>.ogg or .wav for all songs of
 * a cue, when it lies in a layer above the cue and is no replacement of one listed song.
 */

/* The document of a layer and the schema that it names. */
#define MOTECH_MUSIC_FILE "data/music.json"
#define MOTECH_MUSIC_SCHEMA "motech.music/1"
/* The most cues of a catalog and the most songs of a cue. */
constexpr size_t MOTECH_MUSIC_CUES_MAX = 1024;
constexpr size_t MOTECH_MUSIC_TRACKS_MAX = 256;
/* The longest fade of a cue. */
constexpr uint32_t MOTECH_MUSIC_FADE_MAX_MS = 60000;

/**
 * How a cue picks a song.
 * @behavior FIRST always takes the first song. RANDOM draws any song. SHUFFLE plays every song once
 * before one comes again, and never one twice in a row. SEQUENCE goes through the list in order and
 * starts over.
 * @invariant The words of the document are the names in lowercase.
 */
typedef enum MoTechMusicPick {
    MOTECH_MUSIC_PICK_FIRST = 0,
    MOTECH_MUSIC_PICK_RANDOM,
    MOTECH_MUSIC_PICK_SHUFFLE,
    MOTECH_MUSIC_PICK_SEQUENCE
} MoTechMusicPick;

/**
 * How a cue takes the place of the song before it.
 * @behavior CROSSFADE fades in over the old song. AFTER_FADE_OUT waits until the old one is silent.
 * @invariant The words of the document are crossfade and after_fade_out.
 */
typedef enum MoTechMusicTransition {
    MOTECH_MUSIC_CROSSFADE = 0,
    MOTECH_MUSIC_AFTER_FADE_OUT
} MoTechMusicTransition;

/**
 * One cue of a catalog.
 * @behavior Holds what the highest layer with this cue says. loop is off for a stinger. range is
 * the loop that the document sets for its own songs, or none, and then the file of a song tells it.
 * @invariant gain is above 0 and at most 1. fallback is empty or a cue of the catalog, and no chain
 * of fallbacks is a circle. track_count counts the songs that are there. At 0 the fallback plays.
 */
typedef struct MoTechMusicCue {
    char name[MOTECH_MUSIC_CUE_MAX];
    char fallback[MOTECH_MUSIC_CUE_MAX];
    MoTechMusicPick pick;
    MoTechMusicTransition transition;
    bool loop;
    MoTechMusicLoop range;
    uint32_t fade_ms;
    float gain;
    size_t layer; /* of the vfs */
    size_t track_count;
} MoTechMusicCue;

/**
 * A song that was picked.
 * @behavior Names the cue that gives the song, which is a fallback when the asked cue has none, the
 * path for motech_vfs_read and the layer that holds the file. replaced tells that the file comes
 * from a layer above the cue, so the range of the cue is not meant for it.
 * @invariant The pointers belong to the catalog and live as long as it does.
 */
typedef struct MoTechMusicChoice {
    const MoTechMusicCue *cue;
    const char *path;
    size_t layer;
    bool replaced;
} MoTechMusicChoice;

/**
 * The cues of all layers.
 * @behavior Holds the cues, their songs and what each cue played last.
 * @invariant One thread at a time uses it. It keeps nothing of the vfs.
 */
typedef struct MoTechMusicCatalog MoTechMusicCatalog;

/**
 * Loads the cues of a vfs.
 * @behavior Reads MOTECH_MUSIC_FILE of each layer from the lowest up, then finds the file of each
 * song. A song without a file is left out. A game loads again after its layers changed, and a
 * refused load leaves its old catalog alone.
 * @invariant Writes the catalog only on success, and the caller frees it with
 * motech_music_catalog_destroy. Returns MOTECH_ERR_INVALID for a null vfs or out,
 * MOTECH_ERR_NOT_FOUND when no layer has the document, MOTECH_ERR_FORMAT or MOTECH_ERR_VERSION for
 * a document that breaks the schema, MOTECH_ERR_FULL for too many cues and MOTECH_ERR_NOMEM without
 * memory. Also refused with MOTECH_ERR_FORMAT are a fallback that no layer has, a circle of
 * fallbacks and a cue with neither a listed song nor a fallback. fault may be null and tells why.
 */
[[nodiscard]] int motech_music_catalog_load(const MoTechVfs *vfs, MoTechMusicCatalog **out,
                                            MoTechPackFault *fault);
/**
 * Frees a catalog.
 * @behavior Releases the catalog with every cue and path in it. Null is ignored.
 * @invariant No choice of the catalog is used afterwards.
 */
void motech_music_catalog_destroy(MoTechMusicCatalog *catalog);
/**
 * Counts the cues.
 * @behavior Returns the number of cues of all layers, each name once.
 * @invariant Null gives 0.
 */
[[nodiscard]] size_t motech_music_catalog_count(const MoTechMusicCatalog *catalog);
/**
 * Reads a cue by its place.
 * @behavior Returns the cue at the index, in the order in which the names first came.
 * @invariant Returns nullptr past the last cue.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechMusicCue *)
    motech_music_catalog_at(const MoTechMusicCatalog *catalog MOTECH_BORROWED, size_t index);
/**
 * Finds a cue by its name.
 * @behavior Returns the cue, also one that has no song and only falls back.
 * @invariant Returns nullptr for a name that no layer has.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechMusicCue *)
    motech_music_catalog_find(const MoTechMusicCatalog *catalog MOTECH_BORROWED, const char *name);
/**
 * Picks the next song of a cue.
 * @behavior Goes along the fallbacks to the first cue with a song and picks by the rule of that
 * cue. Each call moves the shuffle or the sequence on, so a game calls it once when a cue starts.
 * @invariant A cue with one song, FIRST and SEQUENCE draw nothing and take a null rng. rng is one
 * of the game for sound alone and never the one of the simulation. Returns MOTECH_ERR_INVALID for
 * another null argument and MOTECH_ERR_NOT_FOUND for an unknown cue or a chain without a song, and
 * then writes nothing.
 */
[[nodiscard]] int motech_music_catalog_pick(MoTechMusicCatalog *catalog, const char *name,
                                            MoTechRng *rng, MoTechMusicChoice *out);
/**
 * Finds the song that was picked before.
 * @behavior Gives the choice of a cue with this path again and moves nothing on, for a cue that
 * comes back from a MoTechMusicStack.
 * @invariant Returns MOTECH_ERR_NOT_FOUND when the cue has no such song any more, such as after a
 * change of the mods. The game then picks a new one and starts it at 0.
 */
[[nodiscard]] int motech_music_catalog_recall(const MoTechMusicCatalog *catalog, const char *name,
                                              const char *path, MoTechMusicChoice *out);
/**
 * Chooses the loop of a picked song.
 * @behavior Takes the range of the cue for a song of its own layer, else the loop that the file is
 * tagged with, else the whole song. A stinger plays once. meta may be null for a file without tags.
 * @invariant As motech_music_loop_settle, with frames from the decoder.
 */
[[nodiscard]] int motech_music_choice_loop(const MoTechMusicChoice *choice,
                                           const MoTechMusicMeta *meta, size_t frames,
                                           MoTechMusicLoop *out);
/**
 * Plays a picked song.
 * @behavior Gives the track to motech_music_play or motech_music_play_after with the transition and
 * the fade of the cue, and moves it to the gain of the cue. The track holds decoded samples or a
 * live source. A call for the song that plays changes nothing.
 * @invariant Returns MOTECH_ERR_INVALID for a null argument and otherwise the status of the play.
 */
[[nodiscard]] int motech_music_choice_play(const MoTechMusicChoice *choice, MoTechMusic *music,
                                           const MoTechMusicTrack *track);

#endif
