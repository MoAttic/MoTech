#include "world.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/RegisterTypes.h>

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
/** How deep a resting contact may stay. The engine default of 2 cm suits bodies of a meter and lets
 * a thin limb sink into a floor. It stays above 0, so a resting body still falls asleep. */
constexpr float PENETRATION_SLOP = 0.003f;
/** A collision step lasts at most one over this many seconds, so a falling body does not pass a one
 * sided triangle in one long tick. */
constexpr uint64_t COLLISION_HZ = 60;

/** The collision steps of one tick, the fewest that are short enough. It counts in integers, since
 * a float step times the rate can round above a whole number. */
int collision_steps_of(MoTechTickRate rate) {
    const uint64_t length = COLLISION_HZ * rate.period_ns;
    const uint64_t unit = rate.ticks * MOTECH_NS_PER_SECOND;
    return static_cast<int>((length + unit - 1) / unit);
}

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

int world_create(void *, const MoTechPhysicsConfig *config, MoTechPhysicsWorld **out) {
    int rc = motech_physics_config_check(config);
    if (rc != MOTECH_OK || out == nullptr || !gravity_fits(config->gravity) ||
        !limits_fit(*config)) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    if (config->state_bytes == 0) {
        return MOTECH_ERR_INVALID; /* the plugin saves states, so the limit is mandatory */
    }
    auto *world = new (std::nothrow) MoTechPhysicsWorld(*config);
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

int step(MoTechPhysicsWorld *world) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    slacken_torn(*world);
    JPH::EPhysicsUpdateError error =
        world->system.Update(world->dt, world->collision_steps, &world->scratch, world->jobs.get());
    /* a moved body stands still again until the next body_move */
    for (uint32_t i = 0; i < world->bodies.size(); i++) {
        BodySlot &slot = world->bodies[i];
        if (slot.used && slot.moving) {
            slot.moving = false;
            world->bodies_api().SetLinearAndAngularVelocity(engine_id(i, slot.generation),
                                                            JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
    }
    return error == JPH::EPhysicsUpdateError::None ? MOTECH_OK : MOTECH_ERR_FULL;
}

} // namespace

MoTechPhysicsWorld::MoTechPhysicsWorld(const MoTechPhysicsConfig &settings)
    : config(settings), dt(static_cast<float>(1.0 / motech_tick_rate_hz(settings.tick_rate))),
      collision_steps(collision_steps_of(settings.tick_rate)),
      scratch(scratch_limit(settings.max_bodies)), jobs(make_jobs(settings.threads)),
      bodies(settings.max_bodies), ragdolls(settings.max_ragdolls) {
    const JPH::uint count = settings.max_bodies;
    system.Init(count, 0, pair_limit(count), contact_limit(count), layers, broad, pairs);
    system.SetGravity(to_jolt(settings.gravity));
    JPH::PhysicsSettings physics = system.GetPhysicsSettings();
    physics.mPointVelocitySleepThreshold = settings.rest_speed;
    physics.mTimeBeforeSleep = settings.rest_seconds;
    physics.mPenetrationSlop = PENETRATION_SLOP;
    system.SetPhysicsSettings(physics);
    own_bones = new JPH::GroupFilterTable(MOTECH_RAGDOLL_MAX_JOINTS);
    for (JPH::CollisionGroup::SubGroupID a = 1; a < MOTECH_RAGDOLL_MAX_JOINTS; a++) {
        for (JPH::CollisionGroup::SubGroupID b = 0; b < a; b++) {
            own_bones->DisableCollision(a, b);
        }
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
                       MOTECH_PHYSICS_CAP_POSE_DRIVE | MOTECH_PHYSICS_CAP_LEVEL_MESH;
    api.world_create = world_create;
    api.world_destroy = world_destroy;
    api.step = step;
    fill_body_calls(api);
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
