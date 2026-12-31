/* A game without people links motech_pack and motech_physics whole, with every unit of both, and
 * takes each name of motech_character for a function of its own. A module that holds one of them
 * makes the link fail on a double definition, and one that needs the character module fails it on a
 * missing symbol. */

#include "check.h"
#include "motech/mesh_reader.h"
#include "motech/physics.h"

#define TAKEN(name)                                                                                \
    void name(void);                                                                               \
    void name(void) {                                                                              \
    }

TAKEN(motech_character_pack_file)
TAKEN(motech_character_pack_free)
TAKEN(motech_character_pack_read)
TAKEN(motech_clips_find)
TAKEN(motech_clips_free)
TAKEN(motech_clips_read)
TAKEN(motech_clips_tracks)
TAKEN(motech_doll_read)
TAKEN(motech_joint_bind)
TAKEN(motech_joint_check)
TAKEN(motech_joint_range)
TAKEN(motech_joint_settle)
TAKEN(motech_joint_stance)
TAKEN(motech_physics_seconds_to_ticks)
TAKEN(motech_ragdoll_drive_validate)
TAKEN(motech_ragdoll_enter)
TAKEN(motech_ragdoll_profile_apply)
TAKEN(motech_ragdoll_profile_gravity)
TAKEN(motech_ragdoll_profile_grounded)
TAKEN(motech_ragdoll_profile_validate)
TAKEN(motech_ragdoll_validate)
TAKEN(motech_rig_free)
TAKEN(motech_rig_joint)
TAKEN(motech_rig_read)
TAKEN(motech_select_exit_at)
TAKEN(motech_select_exit_read)
TAKEN(motech_select_exit_roll)
TAKEN(motech_select_exit_seconds)

int main(void) {
    test_begin();
    MoTechModel model = {0};
    CHECK_EQ(motech_model_read(nullptr, 0, &model), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_physics_api_check(nullptr), MOTECH_ERR_INVALID);
    return test_finish();
}
