#ifndef MOTECH_PACK_ENVELOPE_H
#define MOTECH_PACK_ENVELOPE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/json.h"
#include "motech/pack.h"
#include "motech/pack_fault.h"
#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The envelope of a pack, motech.pack/1. Its content is an object of named lists. The
 * reader knows none of them: a title names its lists and reads them with motech/json.h.
 */

/* The bytes of the title of a pack, the NUL included. */
constexpr size_t MOTECH_PACK_TITLE_MAX = 72;

/* The most lists that one read names. */
constexpr size_t MOTECH_PACK_LISTS_MAX = 17;

/**
 * The lists that the content of a pack may have.
 * @behavior Names them for one read.
 * @invariant count is at most MOTECH_PACK_LISTS_MAX. No name is null or stands twice.
 */
typedef struct MoTechPackLists {
    const char *const *names MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechPackLists;

/**
 * An envelope that was read.
 * @behavior Holds the name of the pack, its open document and the node of its content.
 * @invariant rompack is true for a pack made from a game of the player, which nobody may send on.
 * json names the bytes that were read, so they outlive the envelope. content is an object whose
 * members are arrays under the names of the read. motech_pack_envelope_close releases held.
 */
typedef struct MoTechPackEnvelope {
    char id[MOTECH_PACK_ID_MAX];
    char title[MOTECH_PACK_TITLE_MAX];
    bool rompack;
    MoTechJson json;
    uint32_t content;
    MoTechJsonNode *held;
} MoTechPackEnvelope;

/**
 * Reads an envelope.
 * @behavior Fills the envelope from the bytes of a motech.pack/1 document. Every list of the
 * content may be left out, and the title says whether it needs one.
 * @invariant Returns MOTECH_ERR_FORMAT for an envelope that breaks a rule of the format. The fault
 * names a member of the envelope that is not known, a list that the read did not name and a list
 * that is no array. Returns MOTECH_ERR_VERSION for one of another schema, MOTECH_ERR_NOMEM without
 * memory and MOTECH_ERR_INVALID for a null argument or lists that break their rule. A refused call
 * leaves the envelope as it was. fault may be null.
 */
[[nodiscard]] int motech_pack_envelope_read(const void *bytes, size_t size,
                                            const MoTechPackLists *lists, MoTechPackEnvelope *out,
                                            MoTechPackFault *fault);

/**
 * Releases an envelope.
 * @behavior Frees the nodes of the document and empties the struct.
 * @invariant An empty struct is accepted.
 */
void motech_pack_envelope_close(MoTechPackEnvelope *envelope);

#endif
