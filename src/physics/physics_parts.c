#include "motech/physics_parts.h"

#include <math.h>

constexpr float UNIT_TOLERANCE = 1.0e-3f;
constexpr uint32_t HULL_LEAST_POINTS = 4;
constexpr uint32_t INDICES_PER_TRIANGLE = 3;

/** True when every component is a finite number. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when a value is a finite number above 0. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True when a value is a finite number and 0 at least. */
static bool not_negative(float v) {
    return isfinite(v) && v >= 0.0f;
}

/** True when a place is finite and a rotation has unit length. */
static bool pose_ok(MoTechVec3 position, MoTechQuat rotation) {
    return finite3(position) && fabsf(motech_quat_dot(rotation, rotation) - 1.0f) <= UNIT_TOLERANCE;
}

int motech_level_mesh_validate(const MoTechLevelMesh *mesh) {
    bool absent = !mesh || !mesh->vertices || !mesh->indices;
    bool sparse = absent || !mesh->surfaces || mesh->vertex_count < INDICES_PER_TRIANGLE;
    if (sparse || mesh->triangle_count == 0 ||
        mesh->triangle_count > UINT32_MAX / INDICES_PER_TRIANGLE) {
        return MOTECH_ERR_INVALID;
    }
    for (uint32_t i = 0; i < mesh->vertex_count; i++) {
        if (!finite3(mesh->vertices[i])) {
            return MOTECH_ERR_INVALID;
        }
    }
    for (uint32_t i = 0; i < mesh->triangle_count * INDICES_PER_TRIANGLE; i++) {
        if (mesh->indices[i] >= mesh->vertex_count) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/** True when a hull has enough points and all are finite. */
static bool points_ok(const MoTechCompoundPart *part) {
    const bool counted =
        part->point_count >= HULL_LEAST_POINTS && part->point_count <= MOTECH_HULL_MAX_POINTS;
    if (!part->points || !counted) {
        return false;
    }
    for (uint32_t i = 0; i < part->point_count; i++) {
        if (!finite3(part->points[i])) {
            return false;
        }
    }
    return true;
}

/** True when the kind, the size or the points, and the place of a part are in range. */
static bool part_ok(const MoTechCompoundPart *part) {
    if (!finite3(part->size) || !pose_ok(part->position, part->rotation)) {
        return false;
    }
    if (part->kind == MOTECH_PART_HULL) {
        return points_ok(part);
    }
    const bool plain = part->kind == MOTECH_PART_BOX && !part->points && part->point_count == 0;
    return plain && positive(fminf(part->size.x, fminf(part->size.y, part->size.z)));
}

int motech_compound_validate(const MoTechCompoundDesc *desc) {
    if (!desc || !desc->parts) {
        return MOTECH_ERR_INVALID;
    }
    if (desc->part_count == 0 || desc->part_count > MOTECH_COMPOUND_MAX_PARTS) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < desc->part_count; i++) {
        if (!part_ok(&desc->parts[i])) {
            return MOTECH_ERR_INVALID;
        }
    }
    return MOTECH_OK;
}

/** True when the limits of a joint hold its place 0 and suit its kind. */
static bool limits_ok(const MoTechBodyJointDesc *desc) {
    if (!isfinite(desc->min) || !isfinite(desc->max)) {
        return false;
    }
    if (desc->kind == MOTECH_BODY_JOINT_FIXED) {
        return desc->min == 0.0f && desc->max == 0.0f;
    }
    if (desc->min > 0.0f || desc->max < 0.0f || desc->min == desc->max) {
        return false;
    }
    return desc->kind == MOTECH_BODY_JOINT_SLIDER ||
           fmaxf(-desc->min, desc->max) <= MOTECH_HINGE_FREE;
}

int motech_body_joint_validate(const MoTechBodyJointDesc *desc) {
    if (!desc || desc->kind < MOTECH_BODY_JOINT_FIXED || desc->kind > MOTECH_BODY_JOINT_SLIDER) {
        return MOTECH_ERR_INVALID;
    }
    const bool frames = pose_ok(desc->frame_a.position, desc->frame_a.rotation) &&
                        pose_ok(desc->frame_b.position, desc->frame_b.rotation);
    const bool bodies = desc->body_a != desc->body_b && frames;
    return bodies && limits_ok(desc) && not_negative(desc->friction) ? MOTECH_OK
                                                                     : MOTECH_ERR_INVALID;
}

int motech_body_joint_drive_read(uint32_t kind, const MoTechBodyJointDrive *drive,
                                 MoTechBodyJointDrive *out) {
    if (!drive || !out) {
        return MOTECH_ERR_INVALID;
    }
    if (drive->mode == MOTECH_BODY_DRIVE_OFF) {
        *out = (MoTechBodyJointDrive){.mode = MOTECH_BODY_DRIVE_OFF};
        return MOTECH_OK;
    }
    const bool usable = isfinite(drive->target) && positive(drive->max_force);
    if (kind == MOTECH_BODY_JOINT_FIXED || !usable) {
        return MOTECH_ERR_INVALID;
    }
    if (drive->mode == MOTECH_BODY_DRIVE_SPEED) {
        *out = (MoTechBodyJointDrive){
            .mode = drive->mode, .target = drive->target, .max_force = drive->max_force};
        return MOTECH_OK;
    }
    const bool spring = positive(drive->hertz) && not_negative(drive->damping_ratio);
    if (drive->mode != MOTECH_BODY_DRIVE_PLACE || !spring) {
        return MOTECH_ERR_INVALID;
    }
    *out = *drive;
    return MOTECH_OK;
}
