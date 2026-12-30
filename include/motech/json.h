#ifndef MOTECH_JSON_H
#define MOTECH_JSON_H

#include <stddef.h>
#include <stdint.h>

#include "motech/safety.h"
#include "motech/status.h"

/**
 * @module The strict reader of the JSON documents of a pack. It takes nodes from the caller and
 * allocates nothing. A document with a repeated member, an escape in a member name, a number that
 * is not finite or bytes after its value is refused. The text MUST outlive the document.
 */

/* Containers inside one another. A deeper document is refused. */
constexpr uint32_t MOTECH_JSON_DEPTH_MAX = 32;

/* What a lookup gives when there is nothing. No node has this number, so every call takes it and
 * finds nothing in it. Node 0 is the whole document. */
constexpr uint32_t MOTECH_JSON_NONE = UINT32_MAX;

/**
 * The kind of a JSON value.
 * @behavior Names the seven kinds of the format, true and false being one.
 * @invariant 0 is no kind, so a node that was never written is none.
 */
typedef enum MoTechJsonKind {
    MOTECH_JSON_NULL = 1,
    MOTECH_JSON_BOOL,
    MOTECH_JSON_NUMBER,
    MOTECH_JSON_STRING,
    MOTECH_JSON_ARRAY,
    MOTECH_JSON_OBJECT
} MoTechJsonKind;

/**
 * One value of a document.
 * @behavior Names the bytes of the value and where its next sibling stands. In an object each
 * value follows the string node of its name.
 * @invariant at and size lie inside the text. A string leaves out its quotes. count is the number
 * of items or members of a container, and next is above the number of the node itself.
 */
typedef struct MoTechJsonNode {
    MoTechJsonKind kind;
    uint32_t at, size;
    uint32_t count;
    uint32_t next;
} MoTechJsonNode;

/**
 * A document that was read.
 * @behavior Ties the nodes to the text they name.
 * @invariant The text and the nodes belong to the caller and outlive the document.
 */
typedef struct MoTechJson {
    const char *text MOTECH_COUNTED_BY(size);
    size_t size;
    const MoTechJsonNode *nodes MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechJson;

/**
 * The nodes a caller lends for one document.
 * @behavior Says where the nodes go and how many fit.
 * @invariant A text of n bytes never needs more than n nodes.
 */
typedef struct MoTechJsonRoom {
    MoTechJsonNode *nodes MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechJsonRoom;

/**
 * Reads one document.
 * @behavior Fills the nodes in the order of the text and writes the document.
 * @invariant Returns MOTECH_ERR_FORMAT for a text that is not one strict JSON value,
 * MOTECH_ERR_FULL when the nodes are too few and MOTECH_ERR_INVALID for a null argument. A refused
 * call leaves the document as it was.
 */
[[nodiscard]] int motech_json_read(const char *text, size_t size, MoTechJsonRoom room,
                                   MoTechJson *out);

/**
 * Finds a member of an object.
 * @behavior Returns the node of the value with that name.
 * @invariant Returns MOTECH_JSON_NONE for a node that is no object and for a name it lacks.
 */
uint32_t motech_json_member(const MoTechJson *json, uint32_t object, const char *name);

/**
 * Finds an item of an array.
 * @behavior Returns the node of the item at the index.
 * @invariant Returns MOTECH_JSON_NONE for a node that is no array and past its end.
 */
uint32_t motech_json_item(const MoTechJson *json, uint32_t array, uint32_t index);

/**
 * Tells the kind of a node.
 * @behavior Returns whether the node is there and has the kind.
 * @invariant MOTECH_JSON_NONE has no kind.
 */
bool motech_json_is(const MoTechJson *json, uint32_t node, MoTechJsonKind kind);

/**
 * Counts what a container holds.
 * @behavior Returns the number of items or members.
 * @invariant Returns 0 for a node that is no container.
 */
uint32_t motech_json_count(const MoTechJson *json, uint32_t node);

/**
 * Reads a number.
 * @behavior Writes the value of a number node.
 * @invariant Returns false for any other node and then writes nothing. The value is finite.
 */
[[nodiscard]] bool motech_json_number(const MoTechJson *json, uint32_t node, double *out);

/**
 * Reads a truth value.
 * @behavior Writes true or false.
 * @invariant Returns false for a node of another kind and then writes nothing.
 */
[[nodiscard]] bool motech_json_bool(const MoTechJson *json, uint32_t node, bool *out);

/**
 * Copies a string.
 * @behavior Writes the string in UTF-8, its escapes read, and one NUL byte.
 * @invariant Returns false, and leaves an empty text, for a node of another kind, an empty string,
 * one with an escape for a control character or for half a surrogate pair and one that does not fit
 * the cap.
 */
[[nodiscard]] bool motech_json_text(const MoTechJson *json, uint32_t node, char *out, size_t cap);

/**
 * The member names that an object may have.
 * @behavior Lists those it must have first and then those it may have.
 * @invariant required is at most count, and no name stands twice.
 */
typedef struct MoTechJsonMembers {
    const char *const *names MOTECH_COUNTED_BY(count);
    size_t count;
    size_t required;
} MoTechJsonMembers;

/**
 * Holds an object to its members.
 * @behavior Returns true for an object with every required member and no unknown one.
 * @invariant A node that is no object gives false.
 */
[[nodiscard]] bool motech_json_has_only(const MoTechJson *json, uint32_t object,
                                        const MoTechJsonMembers *members);

#endif
