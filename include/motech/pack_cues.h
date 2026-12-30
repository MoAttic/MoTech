#ifndef MOTECH_PACK_CUES_H
#define MOTECH_PACK_CUES_H

#include <stddef.h>
#include <stdint.h>

#include "motech/pack_fault.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The sounds of a pack, read from motech.cues/1. The game names the kinds of owner it
 * knows and the cues of each, since those belong to its rules. The reader plays nothing.
 */

/* The bytes of an owner id and of a path, the NUL included, and the most cues of one kind. */
constexpr size_t MOTECH_CUE_ID_MAX = 96;
constexpr size_t MOTECH_CUE_PATH_MAX = 160;
constexpr size_t MOTECH_CUE_NAMES_MAX = 64;

/**
 * One kind of owner, such as a character.
 * @behavior Lists the names of its cues. Those it must answer for stand first. The rest are lines
 * that an owner may have, and its chance and cooldown say how often it speaks them.
 * @invariant cue_count is at most MOTECH_CUE_NAMES_MAX and required at most cue_count.
 */
typedef struct MoTechCueKind {
    const char *name;
    const char *const *cues MOTECH_COUNTED_BY(cue_count);
    size_t cue_count;
    size_t required;
} MoTechCueKind;

/**
 * One owner of sounds.
 * @behavior Names the owner and holds how often it speaks a line.
 * @invariant kind is an index into the kinds of the game. chance is 0 for an owner without lines
 * and else at most 1. cooldown is in seconds. hidden is true when a cue is neither played nor
 * named as missing, or when anything the table says about the owner is wrong. fault then says why.
 */
typedef struct MoTechCueOwner {
    uint32_t kind;
    char id[MOTECH_CUE_ID_MAX];
    float chance, cooldown;
    uint64_t missing, played; /* one bit for each cue of the kind */
    bool hidden;
    MoTechPackFault fault;
} MoTechCueOwner;

/**
 * One way to play a cue.
 * @behavior Holds the sound file and how it is played. An owner may have more rows for one cue.
 * @invariant owner is an index into the owners and cue one into the cues of its kind. gain is from
 * 0 to 4 and falloff from 0, the steepest, to 4, never heard at a place. in_turn is equal in every
 * row of one cue. tag is empty for a sound that belongs to no place on the body. loop_start is
 * below loop_end in a row that loops.
 */
typedef struct MoTechCueRow {
    uint32_t owner, cue;
    char path[MOTECH_CUE_PATH_MAX];
    char tag[MOTECH_CUE_ID_MAX];
    float gain;
    uint32_t falloff;
    bool in_turn; /* the rows play one after the other, else at random */
    bool loop;
    uint32_t loop_start, loop_end; /* samples */
    int32_t cents, swing_base, swing_reach;
} MoTechCueRow;

/**
 * The sounds of one pack.
 * @behavior Holds the owners and the rows, both in the order of the file.
 * @invariant motech_pack_cues_free releases both lists.
 */
typedef struct MoTechCueTable {
    MoTechCueOwner *owners MOTECH_COUNTED_BY(owner_count);
    size_t owner_count;
    MoTechCueRow *rows MOTECH_COUNTED_BY(row_count);
    size_t row_count;
} MoTechCueTable;

/**
 * What a table is read from.
 * @behavior Holds the document, the id of its pack and the kinds that the game knows.
 * @invariant All of it belongs to the caller, who may free it after the read.
 */
typedef struct MoTechCueSource {
    const void *bytes MOTECH_SIZED_BY(size);
    size_t size;
    const char *pack;
    const MoTechCueKind *kinds MOTECH_COUNTED_BY(kind_count);
    size_t kind_count;
} MoTechCueSource;

/**
 * Reads the sounds of a pack.
 * @behavior Fills the table from a motech.cues/1 document. A fault that belongs to one owner hides
 * that owner alone.
 * @invariant Returns MOTECH_ERR_FORMAT for a table of another pack, one that breaks a rule as a
 * whole and one that names an unknown kind of owner, MOTECH_ERR_VERSION for another schema,
 * MOTECH_ERR_NOMEM without memory and MOTECH_ERR_INVALID for a null argument or a kind that breaks
 * its invariant. A refused call leaves the table as it was. fault may be null.
 */
[[nodiscard]] int motech_pack_cues_read(const MoTechCueSource *source, MoTechCueTable *out,
                                        MoTechPackFault *fault);

/**
 * Releases a table.
 * @behavior Frees both lists and empties the struct.
 * @invariant An empty table is accepted.
 */
void motech_pack_cues_free(MoTechCueTable *table);

/**
 * Finds an owner.
 * @behavior Returns the owner of the kind with the id.
 * @invariant Returns nullptr for one that the table lacks or hides, so a game leaves it out.
 */
MOTECH_NULLABLE(const MoTechCueOwner *)
motech_pack_cues_owner(const MoTechCueTable *table, uint32_t kind, const char *id);

/**
 * Finds the next row of a cue.
 * @behavior Returns the first row at or after from that plays the cue for the owner.
 * @invariant Returns row_count when there is none, so a walk over the rows ends there.
 */
size_t motech_pack_cues_next(const MoTechCueTable *table, const MoTechCueOwner *owner, uint32_t cue,
                             size_t from);

/**
 * Tells why an owner is hidden.
 * @behavior Returns the reason that the reader found first.
 * @invariant Returns nullptr for an owner that is not hidden and for one that the table does not
 * name.
 */
MOTECH_NULLABLE(const char *)
motech_pack_cues_fault(const MoTechCueTable *table, uint32_t kind, const char *id);

#endif
