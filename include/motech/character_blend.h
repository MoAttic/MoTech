#ifndef MOTECH_CHARACTER_BLEND_H
#define MOTECH_CHARACTER_BLEND_H

#include <stddef.h>
#include <stdint.h>

#include "motech/animation.h"
#include "motech/physics.h"
#include "motech/ragdoll_profile.h"
#include "motech/safety.h"
#include "motech/state.h"
#include "motech/status.h"
#include "motech/vec3.h"

/**
 * @module Blends the animation of a character with its ragdoll and corrects the pose of a living
 * character with inverse kinematics. A death drives the ragdoll towards the running animation with
 * falling strength, a hit weakens one limb for a short time, and the IK plants feet, holds what the
 * hands carry and turns the head or the back. Everything that a tick decides is in
 * MoTechCharacterBlend, which MUST be a part of the tick state. All results have equal bits on
 * every processor.
 *
 * One tick of a game runs in this order: kill and hit for what happened, apply for every character,
 * the physics step, then step for every character. An API that returns an int returns a negative
 * status on failure and then changes nothing it was given, unless its comment says otherwise.
 */

/* The most ticks a death or a flinch can last. */
#define MOTECH_CHARACTER_BLEND_MAX_TICKS 65536u

/**
 * Whether a character lives.
 * @behavior Names the two phases of a character.
 * @invariant 0 is not a phase, so a record that was never set up is refused.
 */
typedef enum MoTechCharacterPhase {
    MOTECH_CHARACTER_ALIVE = 1,
    MOTECH_CHARACTER_DEAD
} MoTechCharacterPhase;

/**
 * The tick state of one character.
 * @behavior Holds the toggle, the phase, the ticks since death, the joint that the killing hit
 * struck and the ticks that the flinch of each joint still lasts.
 * @invariant It is plain data without padding. Only the functions of this header change it. A
 * record with enabled 0 leaves every pose and every ragdoll of the game untouched.
 */
typedef struct MoTechCharacterBlend {
    uint32_t enabled;    /* 0 or 1 */
    uint32_t phase;      /* MoTechCharacterPhase */
    uint32_t dead_ticks; /* stops past the death ticks of the config */
    int32_t struck;      /* -1 when no joint is known */
    uint32_t flinch[MOTECH_RAGDOLL_MAX_JOINTS];
} MoTechCharacterBlend;

/**
 * The skeleton of the ragdoll of a character.
 * @behavior Lists the parent of each joint in the joint order of the ragdoll.
 * @invariant Joint 0 is the only root and has the parent -1. Every other parent is a lower index.
 * The count is from 1 to MOTECH_RAGDOLL_MAX_JOINTS. The rig is content and is not saved.
 */
typedef struct MoTechCharacterRig {
    const int32_t *parents MOTECH_COUNTED_BY(joint_count);
    uint32_t joint_count;
} MoTechCharacterRig;

/**
 * How a character blends.
 * @behavior Sets the length of a death, the shorter time in which the struck limb goes limp, the
 * length of a flinch, the strength of a limb at the start of a flinch and the motors of the drive.
 * @invariant No field has a default. death_limb_ticks is from 1 to below death_ticks. death_ticks
 * and flinch_ticks are at most MOTECH_CHARACTER_BLEND_MAX_TICKS. flinch_strength is from 0 to
 * below 1. hertz and max_torque are above 0 and damping_ratio is not below 0.
 */
typedef struct MoTechCharacterBlendConfig {
    uint32_t death_ticks;
    uint32_t death_limb_ticks;
    uint32_t flinch_ticks;
    float flinch_strength;
    float hertz;
    float damping_ratio;
    float max_torque;
} MoTechCharacterBlendConfig;

/**
 * Takes the death and the drive of a config from a ragdoll profile.
 * @behavior Writes death_ticks and death_limb_ticks from the seconds of the profile at the rate,
 * and hertz, damping_ratio and max_torque from its drive. The flinch fields stay.
 * @invariant Returns MOTECH_ERR_INVALID and writes nothing on a bad profile or rate, a null config
 * or a rate at which the limb is not fewer ticks than the death or the death passes
 * MOTECH_CHARACTER_BLEND_MAX_TICKS. A game calls it again when its rate changes.
 */
[[nodiscard]] int motech_character_blend_profile(const MoTechRagdollProfile *profile,
                                                 MoTechTickRate rate,
                                                 MoTechCharacterBlendConfig *config);

/**
 * What the blend of one character reads in a tick.
 * @behavior Names the rig, the config, the record and the world pose that the running death, hit
 * or live animation gives each joint of the rig in this tick.
 * @invariant animation holds one entry for each joint of the rig and every rotation has unit
 * length. root is the body of joint 0 and is read only while the character lives.
 */
typedef struct MoTechCharacterFrame {
    const MoTechCharacterRig *rig;
    const MoTechCharacterBlendConfig *config;
    const MoTechCharacterBlend *blend;
    const MoTechPose *animation;
    MoTechBodyId root;
} MoTechCharacterFrame;

/**
 * A physics world and its plugin table.
 * @behavior Names where the ragdolls and the level meshes are.
 * @invariant Both pointers are set and the world is one of the table.
 */
typedef struct MoTechCharacterWorld {
    const MoTechPhysicsApi *api;
    MoTechPhysicsWorld *world;
} MoTechCharacterWorld;

/**
 * How a ragdoll leaves its living character at a death.
 * @behavior Names the bodies of the bones in the joint order of the rig, the velocity the character
 * had, the extra velocity that the bone farthest along up gets to tip the body over, and the world
 * up direction.
 * @invariant No field has a default. count is the joint count of the rig. velocity is finite. up
 * has unit length. topple is finite, is not zero and stands at a right angle to up.
 */
typedef struct MoTechCharacterRelease {
    const MoTechBodyId *bones MOTECH_COUNTED_BY(count);
    uint32_t count;
    MoTechVec3 velocity;
    MoTechVec3 topple;
    MoTechVec3 up;
} MoTechCharacterRelease;

/**
 * A skeleton of the animation and the local pose to correct.
 * @behavior Holds the parent of each joint and the pose in the joint order of the Animation
 * contract.
 * @invariant A parent is a lower index or -1. The count is from 1 to MOTECH_SKELETON_MAX_JOINTS.
 * The IK reads the chain from a joint to its root and refuses a scale on that chain whose three
 * parts differ with MOTECH_ERR_UNSUPPORTED.
 */
typedef struct MoTechCharacterFigure {
    const int32_t *parents MOTECH_COUNTED_BY(joint_count);
    MoTechTransform *pose MOTECH_COUNTED_BY(joint_count);
    size_t joint_count;
} MoTechCharacterFigure;

/**
 * One leg to plant on the level.
 * @behavior Names the two bone chain from hip to foot, the world place and rotation of the model
 * of the character, the world up direction and how far above and below the foot the ray looks.
 * @invariant The origin of the model is where the animation puts the floor. The target of the chain
 * is ignored, because the ray gives it. up has unit length. above and below are above 0. mask names
 * the groups of the level. The pole and the middle axis of the chain are in model space and joint
 * space, as in MoTechTwoBoneIk.
 */
typedef struct MoTechCharacterFoot {
    MoTechTwoBoneIk leg;
    MoTechPose model;
    MoTechVec3 up;
    float above;
    float below;
    uint32_t mask;
} MoTechCharacterFoot;

/**
 * The records that one state part saves.
 * @behavior Views the records of all characters of a match.
 * @invariant The array belongs to the game, outlives the part and holds at least one record.
 */
typedef struct MoTechCharacterSet {
    MoTechCharacterBlend *blends MOTECH_COUNTED_BY(count);
    uint32_t count;
} MoTechCharacterSet;

/**
 * Checks the settings of a blend.
 * @behavior Returns MOTECH_OK when every field is finite and in range.
 * @invariant Returns MOTECH_ERR_INVALID otherwise.
 */
[[nodiscard]] int motech_character_blend_config_check(const MoTechCharacterBlendConfig *config);

/**
 * Checks a rig.
 * @behavior Returns MOTECH_OK for one root at joint 0 and parents that come before their joints.
 * @invariant Returns MOTECH_ERR_INVALID otherwise.
 */
[[nodiscard]] int motech_character_rig_check(const MoTechCharacterRig *rig);

/**
 * Sets up the record of a living character.
 * @behavior Writes an ALIVE record without any timer and with the given toggle.
 * @invariant enabled is 0 or 1, anything else returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_character_blend_init(MoTechCharacterBlend *blend, uint32_t enabled);

/**
 * Turns the layer of one character on or off.
 * @behavior Off drops every timer, so the game shows its own animation again.
 * @invariant The phase stays, so a dead character never gets IK back. A game that turns the layer
 * off destroys the ragdoll that it made for the blend or drives it limp.
 */
[[nodiscard]] int motech_character_blend_enable(MoTechCharacterBlend *blend, uint32_t enabled);

/**
 * Records a killing hit.
 * @behavior Returns 1 and starts the death when the character lived, with the struck joint or -1
 * when no joint is known. A running flinch ends. The struck limb is that joint and every joint
 * below it.
 * @invariant Returns 0 and changes nothing when the character is dead. While the layer is off it
 * returns 0 and only the phase becomes DEAD. Returns MOTECH_ERR_INVALID for a joint outside the
 * rig.
 */
[[nodiscard]] int motech_character_blend_kill(MoTechCharacterBlend *blend,
                                              const MoTechCharacterRig *rig, int32_t joint);

/**
 * Records a hit that does not kill.
 * @behavior Returns 1 and weakens the struck joint and every joint below it. A second hit starts
 * their flinch again. The game pushes the struck body with motech_physics_hit_impulse.
 * @invariant Returns 0 and changes nothing when the layer is off or the character is dead.
 */
[[nodiscard]] int motech_character_blend_hit(MoTechCharacterBlend *blend,
                                             const MoTechCharacterRig *rig,
                                             const MoTechCharacterBlendConfig *config,
                                             int32_t joint);

/**
 * Advances the timers of one tick.
 * @behavior Counts the death up and every flinch down, after the physics step of the tick.
 * @invariant A record that is off or idle does not change.
 */
[[nodiscard]] int motech_character_blend_step(MoTechCharacterBlend *blend,
                                              const MoTechCharacterBlendConfig *config);

/**
 * Tells whether the character needs its ragdoll in this tick.
 * @behavior Returns 1 during a flinch and from a death until the tick after its last strength.
 * @invariant Returns 0 when the layer is off. A game keeps the ragdoll of a dead character after
 * that, as a limp body. It destroys that of a living one.
 */
[[nodiscard]] int motech_character_blend_active(const MoTechCharacterBlend *blend,
                                                const MoTechCharacterBlendConfig *config);

/**
 * The drive strength of every joint in this tick.
 * @behavior In a death the strengths fall from 1 to 0 over death_ticks, and those of the struck
 * limb over death_limb_ticks. In a flinch a struck joint starts at flinch_strength and rises to 1
 * over flinch_ticks. Every other joint has 1.
 * @invariant Writes one entry for each joint of the rig. The frame animation is not read.
 */
[[nodiscard]] int motech_character_blend_strengths(const MoTechCharacterFrame *frame,
                                                   float *strengths);

/**
 * Drives the ragdoll of a character towards its animation.
 * @behavior Returns 1 after it gave the ragdoll the local rotations of the animation and the
 * strengths of this tick. While the character lives it also sets the root body to joint 0 of the
 * animation at rest, because a drive cannot hold a root. The game enters a new ragdoll with
 * motech_ragdoll_enter.
 * @invariant Returns 0 and calls nothing when motech_character_blend_active is 0. Returns
 * MOTECH_ERR_UNSUPPORTED for a plugin without POSE_DRIVE and the status of a failed call of the
 * plugin. A failed call may leave the root body set.
 */
[[nodiscard]] int motech_character_blend_apply(const MoTechCharacterFrame *frame,
                                               const MoTechCharacterWorld *world,
                                               MoTechRagdollId ragdoll);

/**
 * Lets the ragdoll of a character go at its death, so it never stays standing or hangs in the air.
 * @behavior Returns 1 after it moved every bone by the same step, so that joint 0 is where the
 * frame animation puts it, and gave every bone the velocity of the release plus its own velocity
 * relative to joint 0. A bone also gets a share of topple that grows from 0 at the lowest bone
 * along up to all of it at the highest one, and all of it when no bone is higher than another.
 * Every bone wakes. The game calls it once in the tick of the death, before it pushes the bones.
 * @invariant Returns 0 and calls nothing when the layer is off or the character died in an earlier
 * tick. A bad argument changes nothing. A failed call of the plugin returns its status and may
 * leave bones moved.
 */
[[nodiscard]] int motech_character_blend_release(const MoTechCharacterFrame *frame,
                                                 const MoTechCharacterWorld *world,
                                                 const MoTechCharacterRelease *release);

/**
 * The pose to draw.
 * @behavior Mixes the pose of the ragdoll over the animation, more where a joint is weaker. The
 * ragdoll of a living character is first moved so that its joint 0 lies on that of the animation,
 * so no limb trails behind a moving character. A dead character whose layer is on takes the ragdoll
 * pose.
 * @invariant ragdoll and out hold one entry for each joint. A joint at strength 1 and every joint
 * of a record that is off or idle and alive gets the bits of the animation.
 */
[[nodiscard]] int motech_character_blend_pose(const MoTechCharacterFrame *frame,
                                              const MoTechPose *ragdoll, MoTechPose *out);

/**
 * Bends two bones so that the end joint reaches a target.
 * @behavior Does the work of two_bone_ik of the Animation contract with equal bits and without a
 * table of trigonometry. It turns only the start and the middle joint.
 * @invariant Returns 1 when the target was reached with a weight of 1 and 0 when it was out of
 * reach or the weight is below 1. Returns 0 and leaves the pose when the layer is off or the
 * character is dead. A chain without length returns MOTECH_ERR_INVALID.
 */
[[nodiscard]] int motech_character_blend_two_bone(const MoTechCharacterBlend *blend,
                                                  const MoTechCharacterFigure *figure,
                                                  const MoTechTwoBoneIk *ik);

/**
 * Turns one joint so that an axis of it points at a target.
 * @behavior Does the work of aim_ik of the Animation contract with equal bits. It aims the ray from
 * offset along forward at the target and then turns the up axis towards the pole.
 * @invariant Returns 1 when the target was reached with a weight of 1. Returns 0 and leaves the
 * pose when the layer is off, the character is dead or the target is nearer than the offset allows.
 */
[[nodiscard]] int motech_character_blend_aim(const MoTechCharacterBlend *blend,
                                             const MoTechCharacterFigure *figure,
                                             const MoTechAimIk *ik);

/**
 * Puts a hand on the grip of a weapon.
 * @behavior Reaches the target of the arm like motech_character_blend_two_bone, then turns the end
 * joint to the model space rotation of the grip with the weight of the arm.
 * @invariant Returns as motech_character_blend_two_bone. rotation has unit length.
 */
[[nodiscard]] int motech_character_blend_grip(const MoTechCharacterBlend *blend,
                                              const MoTechCharacterFigure *figure,
                                              const MoTechTwoBoneIk *arm, MoTechQuat rotation);

/**
 * Plants one foot on the level.
 * @behavior Casts a ray down at the animated foot. The foot keeps its animated height above the
 * floor, now above the ground that the ray hit, and tilts with that ground.
 * @invariant Returns 1 when it reached the ground and 0 when the ray missed, the place was out of
 * reach, the weight is below 1, the layer is off or the character is dead. A miss and a layer that
 * is off leave the pose.
 */
[[nodiscard]] int motech_character_blend_foot(const MoTechCharacterBlend *blend,
                                              const MoTechCharacterFigure *figure,
                                              const MoTechCharacterFoot *foot,
                                              const MoTechCharacterWorld *world);

/**
 * Makes the part "character_blend" of the tick state.
 * @behavior Fills a part that saves, restores and hashes every record of the set.
 * @invariant Returns MOTECH_ERR_INVALID on a null argument, an empty set or a saved form past
 * MOTECH_STATE_PART_MAX_BYTES. A saved form of another size or with a record that no function
 * writes returns MOTECH_ERR_FORMAT and changes no record.
 */
[[nodiscard]] int motech_character_blend_state_part(MoTechCharacterSet *set, MoTechStatePart *out);

#endif
