#ifndef MOTECH_JSON_PLACE_H
#define MOTECH_JSON_PLACE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/json.h"
#include "motech/pack_fault.h"
#include "motech/safety.h"
#include "motech/vec3.h"

/* What the readers of the pack documents share: a document with its nodes, and numbers, places and
 * turns inside their bounds. */

/** The bounds of one number, both of them allowed. */
typedef struct MoTechJsonRange {
    double low, high;
} MoTechJsonRange;

/** One open document and the nodes it owns. */
typedef struct MoTechJsonFile {
    MoTechJson json;
    MoTechJsonNode *nodes;
} MoTechJsonFile;

/** Writes a reason unless there is one already or nobody asks. Answers false, so that a check can
 * return it. */
[[gnu::format(MOTECH_PRINTF_RULES, 2, 3)]] bool motech_pack_refuse(MoTechPackFault *fault,
                                                                   const char *format, ...);
/** Opens a document as motech_json_open does and tells why it cannot be read. */
[[nodiscard]] int motech_json_open_told(const void *bytes, size_t size, const char *schema,
                                        MoTechPackFault *fault, MoTechJsonFile *out);
/** Reads a document and checks the text of its member schema, which nullptr leaves out. A refusal
 * leaves nothing to close. */
[[nodiscard]] int motech_json_open(const void *bytes, size_t size, const char *schema,
                                   MoTechJsonFile *out);
/** Frees the nodes of a document. */
void motech_json_close(MoTechJsonFile *file);

/** Reads a number of a range as a float. */
[[nodiscard]] bool motech_json_number_in(const MoTechJson *json, uint32_t node,
                                         MoTechJsonRange range, float *out);
/** Reads a whole number of a range. */
[[nodiscard]] bool motech_json_whole_in(const MoTechJson *json, uint32_t node,
                                        MoTechJsonRange range, int64_t *out);
/** Reads an array of exactly count numbers, each at most this far from 0. */
[[nodiscard]] bool motech_json_numbers(const MoTechJson *json, uint32_t list, double most,
                                       float *out, uint32_t count);
/** Reads the member position of an object, each number at most this far from 0. */
[[nodiscard]] bool motech_json_position(const MoTechJson *json, uint32_t object, double most,
                                        MoTechVec3 *out);
/** Reads the member rotation of an object, a quaternion of unit length. */
[[nodiscard]] bool motech_json_rotation(const MoTechJson *json, uint32_t object, MoTechQuat *out);
/** Tells whether a quaternion has unit length. */
bool motech_json_unit(MoTechQuat turn);

#endif
