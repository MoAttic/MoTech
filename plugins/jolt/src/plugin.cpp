#include "world.h"

extern "C" {
#include "motech/profiler.h"
}

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cstring>
#include <new>

/** The plugin: its table. */
struct MoTechJolt {
    MoTechPhysicsApi api;
};

namespace {

using namespace motech_jolt;

constexpr float GRAVITY_MOST = 1.0e6f;
/** The largest speed, spin and kick of a world. The engine squares a velocity to hold it to its
 * limit, and past the float range the limit turns into NaN. */
constexpr float LIMIT_MOST = 1.0e6f;
/** The awake bodies from which a step is shared with the other threads. Below it, waking them costs
 * more than they take off. The result has the same bits either way. */
constexpr uint32_t SHARED_LEAST = 64;

/** The plugins that share the engine setup of the process. */
int g_plugins = 0;

void start_engine() {
    if (g_plugins++ > 0) {
        return;
    }
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory;
    JPH::RegisterTypes();
}

void stop_engine() {
    if (--g_plugins > 0) {
        return;
    }
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

/** One thread runs every job on the caller. More threads share the jobs, with the same result. */
std::unique_ptr<JPH::JobSystem> make_jobs(uint32_t threads) {
    if (threads == 1) {
        return std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
    }
    return std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(threads) - 1);
}

/** A pull that the engine can add to a velocity for ever without leaving the float range. */
bool gravity_fits(MoTechVec3 g) {
    return std::fabs(g.x) <= GRAVITY_MOST && std::fabs(g.y) <= GRAVITY_MOST &&
           std::fabs(g.z) <= GRAVITY_MOST;
}

/** True when the speed limits of a checked config, all above 0, are ones the engine can hold. */
bool limits_fit(const MoTechPhysicsConfig &config) {
    return config.max_speed <= LIMIT_MOST && config.max_spin <= LIMIT_MOST &&
           config.max_kick <= LIMIT_MOST;
}

/** Copies a checked config. One of an older minor version ends early, and the rest of it is 0. */
MoTechPhysicsConfig read_config(const MoTechPhysicsConfig &config) {
    MoTechPhysicsConfig out = {};
    std::memcpy(&out, &config,
                std::min(static_cast<size_t>(config.table.struct_size), sizeof(out)));
    return out;
}

int world_create(void *, const MoTechPhysicsConfig *config, MoTechPhysicsWorld **out) {
    int rc = motech_physics_config_check(config);
    if (rc != MOTECH_OK || out == nullptr || !gravity_fits(config->gravity) ||
        !limits_fit(*config)) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    if (config->state_bytes == 0) {
        return MOTECH_ERR_INVALID; /* the plugin saves states, so the limit is mandatory */
    }
    auto *world = new (std::nothrow) MoTechPhysicsWorld(read_config(*config));
    if (world == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    *out = world;
    return MOTECH_OK;
}

void world_destroy(MoTechPhysicsWorld *world) {
    if (world == nullptr) {
        return;
    }
    for (uint32_t i = 0; i < world->ties.size(); i++) {
        if (world->ties[i].used) {
            drop_tie(*world, i);
        }
    }
    for (uint32_t i = 0; i < world->ragdolls.size(); i++) {
        if (world->ragdolls[i].used) {
            drop_ragdoll(*world, i);
        }
    }
    for (uint32_t i = 0; i < world->bodies.size(); i++) {
        if (world->bodies[i].used && world->bodies[i].ragdoll == 0) {
            drop_body(*world, i);
        }
    }
    delete world;
}

/** Starts the rest of a loose body anew while any point of it moves faster than a resting one. The
 * engine alone lets a body sleep that stays in a small place, and a box that rocks slowly on its
 * edge does, so it would stop while it leans. The bones of a heap never lie that still, so the
 * engine alone settles them. */
void keep_moving_awake(MoTechPhysicsWorld &world) {
    const JPH::BodyID *awake = world.system.GetActiveBodiesUnsafe(JPH::EBodyType::RigidBody);
    const uint32_t count = world.system.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t index = awake[i].GetIndex();
        if (world.bodies[index].ragdoll != 0) {
            continue;
        }
        const JPH::Body &body = body_at(world, index);
        if (!body.IsDynamic()) {
            continue;
        }
        const float reach = body.GetShape()->GetLocalBounds().GetExtent().Length();
        const float speed =
            body.GetLinearVelocity().Length() + reach * body.GetAngularVelocity().Length();
        if (speed > world.config.rest_speed) {
            world.bodies_api().ResetSleepTimer(body.GetID());
        }
    }
}

/** Runs the collision steps of a tick one by one, since the engine forgets the push of each at the
 * next. */
JPH::EPhysicsUpdateError update_listing(MoTechPhysicsWorld &world, JPH::JobSystem *jobs) {
    const float dt = world.dt / static_cast<float>(world.config.collision_steps);
    JPH::EPhysicsUpdateError error = JPH::EPhysicsUpdateError::None;
    world.contacts.clear();
    for (uint32_t i = 0; i < world.config.collision_steps; i++) {
        error |= world.system.Update(dt, 1, &world.scratch, jobs);
        world.log.end_collision_step();
    }
    if (!world.log.end_step()) {
        error |= JPH::EPhysicsUpdateError::ContactConstraintsFull;
    }
    return error;
}

int step(MoTechPhysicsWorld *world) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MOTECH_PROFILE_BEGIN(step_zone, "Physics Step", MOTECH_PROFILE_TAG_PHYSICS, MOTECH_PROFILE_CPU);
    slacken_torn(*world);
    slacken_torn_ties(*world);
    const bool few = world->system.GetNumActiveBodies(JPH::EBodyType::RigidBody) < SHARED_LEAST;
    JPH::JobSystem *jobs = few ? &world->alone : world->jobs.get();
    const JPH::EPhysicsUpdateError error =
        world->config.max_contacts > 0
            ? update_listing(*world, jobs)
            : world->system.Update(world->dt, static_cast<int>(world->config.collision_steps),
                                   &world->scratch, jobs);
    find_level(*world);
    hold_joints(*world, *jobs);
    keep_moving_awake(*world);
    /* a moved body stands still again until the next body_move */
    for (const uint32_t i : world->moved) {
        BodySlot &slot = world->bodies[i];
        if (slot.moving) {
            slot.moving = false;
            world->bodies_api().SetLinearAndAngularVelocity(engine_id(i, slot.generation),
                                                            JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
    }
    MOTECH_PROFILE_END(step_zone);
    return error == JPH::EPhysicsUpdateError::None ? MOTECH_OK : MOTECH_ERR_FULL;
}

} // namespace

MoTechPhysicsWorld::MoTechPhysicsWorld(const MoTechPhysicsConfig &settings)
    : config(settings), dt(static_cast<float>(1.0 / motech_tick_rate_hz(settings.tick_rate))),
      scratch(scratch_limit(settings.max_bodies)), jobs(make_jobs(settings.threads)),
      bodies(settings.max_bodies), ragdolls(settings.max_ragdolls) {
    const JPH::uint count = settings.max_bodies;
    system.Init(count, 0, pair_limit(count), contact_limit(count), layers, broad, pairs);
    system.SetGravity(to_jolt(settings.gravity));
    system.SetSimCollideBodyVsBody(&collide_bodies);
    JPH::PhysicsSettings physics = system.GetPhysicsSettings();
    physics.mPointVelocitySleepThreshold = settings.rest_speed;
    physics.mTimeBeforeSleep = settings.rest_seconds;
    physics.mPenetrationSlop = PENETRATION_SLOP;
    system.SetPhysicsSettings(physics);
    if (settings.max_contacts > 0) {
        system.SetContactListener(&log);
    }
}

int motech_jolt_create(MoTechJolt **out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    auto *plugin = new (std::nothrow) MoTechJolt{};
    if (plugin == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    start_engine();
    MoTechPhysicsApi &api = plugin->api;
    api.table = MOTECH_TABLE_HEADER(MoTechPhysicsApi);
    api.self = plugin;
    api.capabilities = MOTECH_PHYSICS_CAP_SAVE_STATE | MOTECH_PHYSICS_CAP_EQUAL_BITS |
                       MOTECH_PHYSICS_CAP_POSE_DRIVE | MOTECH_PHYSICS_CAP_LEVEL_MESH |
                       MOTECH_PHYSICS_CAP_OWN_CONTACTS | MOTECH_PHYSICS_CAP_BODY_JOINTS |
                       MOTECH_PHYSICS_CAP_CONTACTS | MOTECH_PHYSICS_CAP_COMPOUND |
                       MOTECH_PHYSICS_CAP_RAGDOLL;
    api.world_create = world_create;
    api.world_destroy = world_destroy;
    api.step = step;
    fill_body_calls(api);
    fill_mesh_calls(api);
    fill_tie_calls(api);
    fill_contact_calls(api);
    fill_ragdoll_calls(api);
    fill_query_calls(api);
    fill_state_calls(api);
    *out = plugin;
    return MOTECH_OK;
}

void motech_jolt_destroy(MoTechJolt *plugin) {
    if (plugin != nullptr) {
        stop_engine();
        delete plugin;
    }
}

int motech_jolt_scratch(const MoTechPhysicsWorld *world, MoTechJoltScratch *out) {
    if (world == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    *out = world->scratch.use();
    return MOTECH_OK;
}

const MoTechPhysicsApi *motech_jolt_api(const MoTechJolt *plugin) {
    return plugin != nullptr ? &plugin->api : nullptr;
}
