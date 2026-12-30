#include "world.h"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

#include <algorithm>

namespace motech_jolt {

namespace {

constexpr uint32_t ENGINE_GENERATION_MASK = 0xffu;
constexpr float BOX_EDGE = 0.05f;       /* the largest rounding of a box edge */
constexpr float BOX_EDGE_SHARE = 0.25f; /* and its largest share of the thinnest side */

constexpr float MASS_LEAST = 1.0e-6f;
constexpr float MASS_MOST = 1.0e12f;
/** Far past any real surface, and the product of two stays finite. */
constexpr float FRICTION_MOST = 1.0e6f;
/** A power of two, so it scales without rounding and no finite vector squares past the range. */
constexpr float SHRINK = 0x1p-70f;

/** Shortens a vector to a length and keeps its direction. */
MoTechVec3 limited(MoTechVec3 v, float most) {
    const float length = motech_vec3_length(v);
    if (!std::isfinite(length)) {
        const MoTechVec3 small = motech_vec3_scale(v, SHRINK);
        return motech_vec3_scale(small, most / motech_vec3_length(small));
    }
    return length > most ? motech_vec3_scale(v, most / length) : v;
}

bool finite3(MoTechVec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

JPH::EMotionType motion_of(const MoTechBodyDesc &desc) {
    switch (desc.motion) {
    case MOTECH_MOTION_FREE:
        return JPH::EMotionType::Dynamic;
    case MOTECH_MOTION_MOVED:
        return JPH::EMotionType::Kinematic;
    default:
        return JPH::EMotionType::Static;
    }
}

/** The use count of the mesh of a body goes up and down with the body. */
void count_mesh(MoTechPhysicsWorld &world, const MoTechBodyDesc &desc, bool added) {
    if (MeshSlot *mesh = mesh_of(world, desc)) {
        mesh->users = added ? mesh->users + 1 : mesh->users - 1;
    }
}

int body_create(MoTechPhysicsWorld *world, const MoTechBodyDesc *desc, MoTechBodyId *out) {
    int rc = motech_body_validate(desc);
    if (world == nullptr || rc != MOTECH_OK || out == nullptr || !engine_can_hold(*desc)) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    if (desc->mesh != 0 && mesh_of(*world, *desc) == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint32_t index = free_body_index(*world);
    if (index == world->bodies.size()) {
        return MOTECH_ERR_FULL;
    }
    BodySlot &slot = world->bodies[index];
    slot.desc = *desc;
    if (!build_body(*world, index, true)) {
        return MOTECH_ERR_INVALID;
    }
    slot.used = true;
    *out = make_id(index, slot.generation);
    return MOTECH_OK;
}

int body_destroy(MoTechPhysicsWorld *world, MoTechBodyId id) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (slot->ragdoll != 0) {
        return MOTECH_ERR_READONLY; /* a bone leaves with its ragdoll */
    }
    untie_body(*world, id);
    drop_body(*world, index_of(id));
    free_slot(*slot);
    return MOTECH_OK;
}

int body_state(MoTechPhysicsWorld *world, MoTechBodyId id, MoTechBodyState *out) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr || out == nullptr) {
        return slot == nullptr ? MOTECH_ERR_NOT_FOUND : MOTECH_ERR_INVALID;
    }
    const JPH::BodyID body = engine_id(index_of(id), slot->generation);
    JPH::RVec3 position;
    JPH::Quat rotation;
    JPH::Vec3 velocity;
    JPH::Vec3 spin;
    world->bodies_api().GetPositionAndRotation(body, position, rotation);
    world->bodies_api().GetLinearAndAngularVelocity(body, velocity, spin);
    *out = {from_jolt(JPH::Vec3(position)), from_jolt(rotation), from_jolt(velocity),
            from_jolt(spin), world->bodies_api().IsActive(body) ? 0u : 1u};
    return MOTECH_OK;
}

int body_set_state(MoTechPhysicsWorld *world, MoTechBodyId id, const MoTechBodyState *state) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (state == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechBodyDesc next = slot->desc;
    next.position = state->position;
    next.rotation = state->rotation;
    next.velocity = state->velocity;
    next.spin = state->spin;
    if (motech_body_validate(&next) != MOTECH_OK || !place_fits(state->position) ||
        state->resting > 1) {
        return MOTECH_ERR_INVALID;
    }
    if (RagdollSlot *doll = find_slot(world->ragdolls, slot->ragdoll)) {
        doll->powered = false; /* a bone set apart from its parent leaves the motors limp */
    }
    const JPH::BodyID body = engine_id(index_of(id), slot->generation);
    const bool still = slot->desc.motion == MOTECH_MOTION_FIXED;
    const bool awake = !still && state->resting == 0;
    if (slot->moving) {
        /* a move that waits for its step would carry the body away from the place set here */
        slot->moving = false;
        world->bodies_api().SetLinearAndAngularVelocity(body, JPH::Vec3::sZero(),
                                                        JPH::Vec3::sZero());
    }
    world->bodies_api().SetPositionAndRotation(
        body, JPH::RVec3(to_jolt(state->position)), to_jolt(state->rotation),
        awake ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (!still && !awake) {
        world->bodies_api().DeactivateBody(body); /* the engine drops its velocity and spin */
    } else if (slot->desc.motion == MOTECH_MOTION_FREE) {
        world->bodies_api().SetLinearAndAngularVelocity(
            body, to_jolt(limited(state->velocity, world->config.max_speed)),
            to_jolt(limited(state->spin, world->config.max_spin)));
    }
    return MOTECH_OK;
}

int body_set_mask(MoTechPhysicsWorld *world, MoTechBodyId id, uint16_t mask) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    slot->desc.mask = mask;
    world->bodies_api().SetObjectLayer(engine_id(index_of(id), slot->generation),
                                       layer_of(slot->desc));
    return MOTECH_OK;
}

int body_set_matter(MoTechPhysicsWorld *world, MoTechBodyId id, const MoTechBodyMatter *matter) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (matter == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MoTechBodyDesc next = slot->desc;
    next.mass = matter->mass;
    next.friction = matter->friction;
    next.bounce = matter->bounce;
    next.damping = matter->damping;
    next.spin_damping = matter->spin_damping;
    if (motech_body_validate(&next) != MOTECH_OK || !engine_can_hold(next) ||
        !tied_body_holds(*world, id, next)) {
        return MOTECH_ERR_INVALID;
    }
    if (slot->ragdoll != 0 && next.mass != slot->desc.mass) {
        return MOTECH_ERR_READONLY;
    }
    slot->desc = next;
    apply_matter(*world, index_of(id));
    return MOTECH_OK;
}

int body_move(MoTechPhysicsWorld *world, MoTechBodyId id, const MoTechPose *pose) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (pose == nullptr || slot->desc.motion != MOTECH_MOTION_MOVED) {
        return MOTECH_ERR_INVALID;
    }
    MoTechBodyDesc next = slot->desc;
    next.position = pose->position;
    next.rotation = pose->rotation;
    /* the engine divides the way by the step, so a far place would poison the world */
    if (motech_body_validate(&next) != MOTECH_OK || !place_fits(pose->position)) {
        return MOTECH_ERR_INVALID;
    }
    const JPH::BodyID body = engine_id(index_of(id), slot->generation);
    world->bodies_api().MoveKinematic(body, JPH::RVec3(to_jolt(pose->position)),
                                      to_jolt(pose->rotation), world->dt);
    slot->moving = true;
    return MOTECH_OK;
}

int body_impulse(MoTechPhysicsWorld *world, MoTechBodyId id, MoTechVec3 impulse,
                 const MoTechVec3 *point) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    const BodySlot *slot = find_slot(world->bodies, id);
    if (slot == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (slot->desc.motion != MOTECH_MOTION_FREE || !finite3(impulse) ||
        (point != nullptr && !finite3(*point))) {
        return MOTECH_ERR_INVALID;
    }
    /* the engine may have changed the mass of a bone, so the limit uses the real one */
    const JPH::BodyID body = engine_id(index_of(id), slot->generation);
    const JPH::Body *engine = world->system.GetBodyLockInterfaceNoLock().TryGetBody(body);
    if (engine == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    /* a point farther out than any body would turn the push into a spin past the float range */
    if (point != nullptr &&
        !(motech_vec3_length(motech_vec3_sub(
              *point, from_jolt(JPH::Vec3(engine->GetCenterOfMassPosition())))) <= EXTENT_MOST)) {
        return MOTECH_ERR_INVALID;
    }
    const float per_mass = engine->GetMotionProperties()->GetInverseMass();
    const MoTechVec3 push = limited(impulse, world->config.max_kick / per_mass);
    if (point != nullptr) {
        world->bodies_api().AddImpulse(body, to_jolt(push), JPH::RVec3(to_jolt(*point)));
    } else {
        world->bodies_api().AddImpulse(body, to_jolt(push));
    }
    return MOTECH_OK;
}

} // namespace

bool engine_can_hold(const MoTechBodyDesc &desc) {
    if (desc.motion == MOTECH_MOTION_FREE && !(desc.mass >= MASS_LEAST && desc.mass <= MASS_MOST)) {
        return false;
    }
    if (!place_fits(desc.position) || !(desc.friction <= FRICTION_MOST)) {
        return false;
    }
    switch (desc.shape) {
    case MOTECH_SHAPE_SPHERE:
        return extent_fits(desc.size.x);
    case MOTECH_SHAPE_BOX:
        return extent_fits(desc.size.x) && extent_fits(desc.size.y) && extent_fits(desc.size.z);
    case MOTECH_SHAPE_CAPSULE:
        return extent_fits(desc.size.x) && extent_fits(desc.size.y);
    default:
        return true;
    }
}

JPH::BodyID engine_id(uint32_t index, uint32_t generation) {
    return JPH::BodyID(index, static_cast<JPH::uint8>(generation & ENGINE_GENERATION_MASK));
}

JPH::ObjectLayer layer_of(const MoTechBodyDesc &desc) {
    return JPH::ObjectLayerPairFilterMask::sGetObjectLayer(desc.group, desc.mask);
}

JPH::Ref<JPH::Shape> make_box(MoTechVec3 size) {
    const float edge = BOX_EDGE_SHARE * std::min(size.x, std::min(size.y, size.z));
    return new JPH::BoxShape(to_jolt(size), std::min(BOX_EDGE, edge));
}

JPH::ShapeRefC make_shape(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc) {
    const MoTechVec3 size = desc.size;
    switch (desc.shape) {
    case MOTECH_SHAPE_SPHERE:
        return new JPH::SphereShape(size.x);
    case MOTECH_SHAPE_BOX:
        return make_box(size);
    case MOTECH_SHAPE_CAPSULE:
        return new JPH::CapsuleShape(size.y, size.x);
    default: {
        const MeshSlot *mesh = mesh_of(const_cast<MoTechPhysicsWorld &>(world), desc);
        return mesh != nullptr ? mesh->shape : nullptr;
    }
    }
}

JPH::BodyCreationSettings body_settings(const MoTechPhysicsWorld &world, const MoTechBodyDesc &desc,
                                        const JPH::Shape *shape) {
    JPH::BodyCreationSettings s(shape, JPH::RVec3(to_jolt(desc.position)), to_jolt(desc.rotation),
                                motion_of(desc), layer_of(desc));
    s.mFriction = desc.friction;
    s.mRestitution = desc.bounce;
    /* a world that lists contacts also tells of a moved body that meets the level */
    s.mCollideKinematicVsNonDynamic = world.config.max_contacts > 0;
    if (desc.motion == MOTECH_MOTION_FREE) {
        s.mLinearVelocity = to_jolt(limited(desc.velocity, world.config.max_speed));
        s.mAngularVelocity = to_jolt(limited(desc.spin, world.config.max_spin));
        s.mLinearDamping = desc.damping;
        s.mAngularDamping = desc.spin_damping;
        s.mMaxLinearVelocity = world.config.max_speed;
        s.mMaxAngularVelocity = world.config.max_spin;
        s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        s.mMassPropertiesOverride.mMass = desc.mass;
        s.mMotionQuality =
            desc.fast != 0 ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
    }
    return s;
}

JPH::Body *add_body(MoTechPhysicsWorld &world, uint32_t index,
                    const JPH::BodyCreationSettings &settings, bool awake) {
    const JPH::BodyID id = engine_id(index, world.bodies[index].generation);
    if (world.added >= ADDS_FLOOR + world.config.max_bodies / ADDS_SHARE) {
        world.system.OptimizeBroadPhase(); /* the tree decides no result, only its own room */
        world.added = 0;
    }
    world.added++;
    JPH::Body *body = world.bodies_api().CreateBodyWithID(id, settings);
    if (body != nullptr) {
        const bool wake = awake && settings.mMotionType != JPH::EMotionType::Static;
        world.bodies_api().AddBody(id, wake ? JPH::EActivation::Activate
                                            : JPH::EActivation::DontActivate);
    }
    return body;
}

bool build_body(MoTechPhysicsWorld &world, uint32_t index, bool awake) {
    const MoTechBodyDesc &desc = world.bodies[index].desc;
    JPH::ShapeRefC shape = make_shape(world, desc);
    if (shape == nullptr ||
        add_body(world, index, body_settings(world, desc, shape), awake) == nullptr) {
        return false;
    }
    count_mesh(world, desc, true);
    world.level_known = world.level_known && desc.motion == MOTECH_MOTION_FREE;
    return true;
}

void apply_matter(MoTechPhysicsWorld &world, uint32_t index) {
    const BodySlot &slot = world.bodies[index];
    JPH::Body *body =
        world.system.GetBodyLockInterfaceNoLock().TryGetBody(engine_id(index, slot.generation));
    if (body == nullptr) {
        return;
    }
    body->SetFriction(slot.desc.friction);
    body->SetRestitution(slot.desc.bounce);
    if (slot.desc.motion != MOTECH_MOTION_FREE) {
        return;
    }
    JPH::MotionProperties *motion = body->GetMotionProperties();
    motion->SetLinearDamping(slot.desc.damping);
    motion->SetAngularDamping(slot.desc.spin_damping);
    if (slot.ragdoll == 0) {
        const JPH::BodyCreationSettings fresh = body_settings(world, slot.desc, body->GetShape());
        motion->SetMassProperties(motion->GetAllowedDOFs(), fresh.GetMassProperties());
    }
}

void drop_body(MoTechPhysicsWorld &world, uint32_t index) {
    const BodySlot &slot = world.bodies[index];
    const JPH::BodyID id = engine_id(index, slot.generation);
    world.bodies_api().RemoveBody(id);
    world.bodies_api().DestroyBody(id);
    count_mesh(world, slot.desc, false);
    world.level_known = world.level_known && slot.desc.motion == MOTECH_MOTION_FREE;
}

void free_slot(BodySlot &slot) {
    const uint32_t next = slot.generation + 1;
    slot = BodySlot{};
    slot.generation = next;
}

uint32_t free_body_index(const MoTechPhysicsWorld &world) {
    uint32_t index = 0;
    while (index < world.bodies.size() && world.bodies[index].used) {
        index++;
    }
    return index;
}

void fill_body_calls(MoTechPhysicsApi &api) {
    api.body_create = body_create;
    api.body_destroy = body_destroy;
    api.body_state = body_state;
    api.body_set_state = body_set_state;
    api.body_set_mask = body_set_mask;
    api.body_set_matter = body_set_matter;
    api.body_move = body_move;
    api.body_impulse = body_impulse;
}

} // namespace motech_jolt
