#ifndef MOTECH_RECORD_H
#define MOTECH_RECORD_H

#include <stddef.h>
#include <stdint.h>

#include "json_place.h"
#include "motech/safety.h"

/* The objects of the character documents as tables. One table names the members of an object,
 * bounds their values and says where each of them goes in a struct, so no member is listed twice.
 */

typedef struct MoTechRecordField MoTechRecordField;

/** Reads the value of a member into its place. False for a value that the field does not allow. */
typedef bool (*MoTechRecordRead)(const MoTechJson *json, uint32_t node,
                                 const MoTechRecordField *field, void *place);

/** One member of an object. */
struct MoTechRecordField {
    const char *name;
    MoTechRecordRead read; /* nullptr leaves the value to the caller */
    size_t at;             /* the offset of the place in the struct */
    size_t cap;            /* the bytes of a text, the NUL included */
    MoTechJsonRange range; /* the bounds of a number */
    bool optional;         /* a member that is left out leaves its place as it was */
};

/** Every member that an object may have. */
typedef struct MoTechRecord {
    const MoTechRecordField *fields MOTECH_COUNTED_BY(count);
    size_t count;
} MoTechRecord;

/** A list of objects of one form that goes into an array. */
typedef struct MoTechRecordList {
    const MoTechRecord *item;
    uint32_t least, most;
    size_t stride; /* the bytes from one struct of the array to the next */
} MoTechRecordList;

/** Tells whether an object has every required member and exactly this many beside the record. */
[[nodiscard]] bool motech_record_holds(const MoTechJson *json, uint32_t object,
                                       const MoTechRecord *record, uint32_t beside);
/** Reads the members in the order of the record. Returns the index of the first one that is missing
 * or wrong, or the count of the record. */
[[nodiscard]] size_t motech_record_fill(const MoTechJson *json, uint32_t object,
                                        const MoTechRecord *record, void *out);
/** Reads an object that has the members of the record, all of them right, and no other. */
[[nodiscard]] bool motech_record_read(const MoTechJson *json, uint32_t object,
                                      const MoTechRecord *record, void *out);
/** Reads a list of objects and writes their count. */
[[nodiscard]] bool motech_record_items(const MoTechJson *json, uint32_t node,
                                       const MoTechRecordList *list, void *items, size_t *count);

/** Reads a text into cap bytes. */
bool motech_record_text(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                        void *place);
/** Reads the path of a model into cap bytes. */
bool motech_record_model(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                         void *place);
/** Reads true or false into a bool. */
bool motech_record_truth(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                         void *place);
/** Reads a number of the range into a float. */
bool motech_record_number(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                          void *place);
/** Reads a whole number of the range, which fits 32 bits, into an int32_t. */
bool motech_record_whole(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                         void *place);
/** Reads three numbers, each at most range.high from 0, into a MoTechVec3. */
bool motech_record_position(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                            void *place);
/** Reads a quaternion of unit length into a MoTechQuat. */
bool motech_record_rotation(const MoTechJson *json, uint32_t node, const MoTechRecordField *field,
                            void *place);

#endif
