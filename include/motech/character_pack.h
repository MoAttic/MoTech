#ifndef MOTECH_CHARACTER_PACK_H
#define MOTECH_CHARACTER_PACK_H

#include <stddef.h>
#include <stdint.h>

#include "motech/pack.h"
#include "motech/pack_envelope.h"
#include "motech/pack_fault.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The characters of a pack. motech/pack_envelope.h reads the envelope, and this reader adds
 * the list characters to the lists of the game, which reads its own.
 */

/* The bytes of the title of an entry and of a path, the NUL included. */
constexpr size_t MOTECH_PACK_ENTRY_TITLE_MAX = 40;
constexpr size_t MOTECH_PACK_PATH_MAX = 160;

/**
 * How character select shows a character.
 * @behavior Turns, scales and moves the view of the head and the chest.
 * @invariant yaw is in degrees, from -180 to 180. zoom is from 0.5 to 3, and 1 is the crop of the
 * game. right and up are shares of the view, from -0.5 to 0.5.
 */
typedef struct MoTechPackPreview {
    float yaw, zoom, right, up;
} MoTechPackPreview;

/**
 * One character of a pack.
 * @behavior Holds its entry in the envelope. A path that the entry leaves out is empty.
 * preview_model is a second model on the same rig, which the menus show in place of model, and
 * preview_clips is a motech.clips/1 document for it. Without them the menus show model and its own
 * clips.
 * @invariant hidden is true for an entry that breaks a rule or repeats an id or an order. Only its
 * id can then be read, and it may be empty, and fault says why. boss keeps a sound character out
 * of every menu. preview_clips never stands without preview_model.
 */
typedef struct MoTechPackCharacter {
    char id[MOTECH_PACK_ID_MAX];
    char title[MOTECH_PACK_ENTRY_TITLE_MAX];
    char model[MOTECH_PACK_PATH_MAX];
    char portrait[MOTECH_PACK_PATH_MAX];
    char preview_model[MOTECH_PACK_PATH_MAX];
    char preview_clips[MOTECH_PACK_PATH_MAX];
    MoTechPackPreview preview;
    uint16_t order;
    bool boss;
    bool hidden;
    MoTechPackFault fault;
} MoTechPackCharacter;

/**
 * The characters of a pack.
 * @behavior Holds the name of the pack and its characters in the order of the file.
 * @invariant rompack is true for a pack made from a game of the player, which nobody may send on.
 * motech_character_pack_free releases the characters.
 */
typedef struct MoTechCharacterPack {
    char id[MOTECH_PACK_ID_MAX];
    char title[MOTECH_PACK_TITLE_MAX];
    bool rompack;
    MoTechPackCharacter *characters MOTECH_COUNTED_BY(character_count);
    size_t character_count;
} MoTechCharacterPack;

/**
 * Reads the characters of a pack.
 * @behavior Fills the pack from the bytes of a motech.pack/1 document. lists names those of the
 * game beside characters. A character that breaks a rule is hidden alone.
 * @invariant Refuses an envelope as motech_pack_envelope_read does. Returns MOTECH_ERR_INVALID for
 * lists of MOTECH_PACK_LISTS_MAX names or more, or with characters among them. A refused call
 * leaves the pack as it was. fault may be null.
 */
[[nodiscard]] int motech_character_pack_read(const void *bytes, size_t size,
                                             const MoTechPackLists *lists, MoTechCharacterPack *out,
                                             MoTechPackFault *fault);

/**
 * Releases a pack.
 * @behavior Frees the characters and empties the struct.
 * @invariant An empty struct is accepted.
 */
void motech_character_pack_free(MoTechCharacterPack *pack);

/**
 * Names a file of a character.
 * @behavior Writes data/<pack>/<character>/<file>, where rig.json, clips.json and the optional
 * select_exit.json stand.
 * @invariant Returns MOTECH_ERR_FULL, and leaves an empty path, when the cap is too small.
 */
[[nodiscard]] int motech_character_pack_file(const MoTechCharacterPack *pack, size_t character,
                                             const char *file, char *path, size_t cap);

#endif
