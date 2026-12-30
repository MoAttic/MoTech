#ifndef MOTECH_CHARACTER_DOLL_H
#define MOTECH_CHARACTER_DOLL_H

#include <stddef.h>
#include <stdint.h>

#include "motech/character_rig.h"
#include "motech/pack_fault.h"
#include "motech/ragdoll_anatomy.h"
#include "motech/status.h"

/**
 * @module The bones that fall of a pack character, read from motech.ragdoll/1. The file says which
 * joint of a body each bone turns about, so it also tells a game with a skeleton of its own which
 * joint of the rig is a knee or an elbow. The names of the joints say nothing.
 */

/**
 * One bone that falls.
 * @behavior Names its joint of the rig, the bone it hangs on and what ties the two.
 * @invariant joint is an index into the joints of the rig and no two bones share it. parent is -1
 * for the first bone, whose anatomy is 0, and else a lower index into the bones. mass is above 0
 * and strength from 0 to 1.
 */
typedef struct MoTechDollBone {
    uint32_t joint;
    int32_t parent;
    uint32_t anatomy; /* MoTechAnatomy, 0 for the first bone */
    float mass, strength;
} MoTechDollBone;

/**
 * The bones of one character.
 * @behavior Holds the bones in the order of the file, each after the one it hangs on.
 * @invariant bone_count is from 1 to MOTECH_RAGDOLL_MAX_JOINTS.
 */
typedef struct MoTechDoll {
    MoTechDollBone bones[MOTECH_RAGDOLL_MAX_JOINTS];
    size_t bone_count;
} MoTechDoll;

/**
 * Reads the bones of a rig.
 * @behavior Fills the doll from the bytes of a motech.ragdoll/1 document.
 * @invariant Returns MOTECH_ERR_FORMAT for a document that breaks a rule of the format or names a
 * joint that the rig lacks, MOTECH_ERR_VERSION for another schema, MOTECH_ERR_NOMEM without memory
 * and MOTECH_ERR_INVALID for a null argument. A refused call leaves the doll as it was.
 */
[[nodiscard]] int motech_doll_read(const void *bytes, size_t size, const MoTechRig *rig,
                                   MoTechDoll *out, MoTechPackFault *fault);

#endif
