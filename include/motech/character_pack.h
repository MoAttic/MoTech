#ifndef MOTECH_CHARACTER_PACK_H
#define MOTECH_CHARACTER_PACK_H

#include <stddef.h>
#include <stdint.h>

#include "motech/pack.h"
#include "motech/pack_fault.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The envelope of a pack, motech.pack/1, and the characters it lists. Its content is an
 * object of named lists. This reader knows the list characters. The other lists hold rules of one
 * game, which names those it knows and reads them with motech/json.h itself.
 */

/* The bytes of the title of an entry and of a pack and of a path, the NUL included. */
constexpr size_t MOTECH_PACK_ENTRY_TITLE_MAX = 40;
constexpr size_t MOTECH_PACK_TITLE_MAX = 72;
constexpr size_t MOTECH_PACK_PATH_MAX = 160;

/* The most lists of its own that a game names. */
constexpr size_t MOTECH_PACK_LISTS_MAX = 16;

/**
 * The lists of the content that belong to the rules of a game.
 * @behavior Names the lists that the content of a pack may have beside characters.
 * @invariant count is at most MOTECH_PACK_LISTS_MAX. No name is null, stands twice or is
 * characters. A game without lists of its own has a count of 0.
 */
typedef struct MoTechPackLists {
    const char *const *names MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechPackLists;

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
 * @behavior Holds its entry in the envelope. A character without a portrait has an empty path.
 * @invariant hidden is true for an entry that breaks a rule or repeats an id or an order. Only its
 * id can then be read, and it may be empty, and fault says why. boss keeps a sound character out
 * of every menu.
 */
typedef struct MoTechPackCharacter {
    char id[MOTECH_PACK_ID_MAX];
    char title[MOTECH_PACK_ENTRY_TITLE_MAX];
    char model[MOTECH_PACK_PATH_MAX];
    char portrait[MOTECH_PACK_PATH_MAX];
    MoTechPackPreview preview;
    uint16_t order;
    bool boss;
    bool hidden;
    MoTechPackFault fault;
} MoTechPackCharacter;

/**
 * The envelope of a pack.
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
 * Reads an envelope.
 * @behavior Fills the pack from the bytes of a motech.pack/1 document. A character that breaks a
 * rule is hidden alone. Every list of the content may be left out, and the game says whether it
 * needs one.
 * @invariant Returns MOTECH_ERR_FORMAT for an envelope that breaks a rule of the format. The fault
 * names a member of the envelope that is not known, a list that the game did not name and a list
 * that is no array. Returns MOTECH_ERR_VERSION for one of another schema, MOTECH_ERR_NOMEM without
 * memory and MOTECH_ERR_INVALID for a null argument or lists that break their rule. A refused call
 * leaves the pack as it was. fault may be null.
 */
[[nodiscard]] int motech_character_pack_read(const void *bytes, size_t size,
                                             const MoTechPackLists *lists, MoTechCharacterPack *out,
                                             MoTechPackFault *fault);

/**
 * Releases an envelope.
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
