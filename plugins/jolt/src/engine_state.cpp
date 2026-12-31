#include "world.h"

#include <Jolt/Physics/Constraints/MotorSettings.h>
#include <Jolt/Physics/StateRecorder.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

/*
 * The engine reads its own saved state without checking it: counts drive its loops, raw bytes
 * become booleans and enumerations, and a failure leaves the world half read. So every field is
 * checked here first, in the layout of the pinned engine.
 */

namespace motech_jolt {

namespace {

/** The largest size of the numbers of the engine. A live world stays far below each, and the engine
 * squares them, which past about 1.8e19 is infinite and turns into NaN. A body that falls out of
 * the level passes PLACE_MOST, so the place of a live body may lie farther than that. */
constexpr float LIVE_PLACE_MOST = 1.0e3f * PLACE_MOST;
constexpr float LIVE_SPEED_MOST = 1.0e11f; /* a moved body covers twice PLACE_MOST in one step */
constexpr float LIVE_NUMBER_MOST = 1.0e18f;

/** What one entry of the contact cache takes of its store, with the padding before a pair. */
constexpr uint64_t PAIR_STORE_BYTES = 40;
constexpr uint64_t PAIR_PADDED_BYTES = 48;
constexpr uint64_t MANIFOLD_STORE_BYTES = 80;
constexpr uint64_t POINT_STORE_BYTES = 28;
constexpr uint32_t POINTS_MOST = 4;

/** The floats of the parts of a saved state. */
constexpr size_t VECTOR_FLOATS = 3;
constexpr size_t QUAT_FLOATS = 4;
constexpr size_t PUSH_FLOATS = 2 * VECTOR_FLOATS; /* force and torque */
constexpr size_t SLEEP_SPHERES = 3;
constexpr size_t PAIR_FLOATS = 2 * VECTOR_FLOATS;     /* the way from one body to the other */
constexpr size_t MANIFOLD_FLOATS = VECTOR_FLOATS + 3; /* the normal and the friction impulses */
constexpr size_t POINT_FLOATS = 2 * VECTOR_FLOATS + 1;
constexpr size_t HINGE_IMPULSES = 7; /* a slider has as many */
constexpr size_t HINGE_TARGETS = 2;
constexpr size_t BALL_IMPULSES = 9;
constexpr size_t BALL_MOTORS = 2;
constexpr size_t WELD_IMPULSES = 6;

/** The names of a contact between two parts of two bodies, in the order the engine sorts them. */
using ContactKey = std::array<uint32_t, 4>;

/** Reads the section and remembers the first thing that was wrong. */
class Cursor {
  public:
    Cursor(const uint8_t *bytes, size_t size) : in(bytes), left(size) {
    }

    template <class T> T take() {
        T value = {};
        if (sizeof(T) > left) {
            refuse();
            return value;
        }
        std::memcpy(&value, in, sizeof(T));
        in += sizeof(T);
        left -= sizeof(T);
        return value;
    }
    void require(bool fits) {
        if (!fits) {
            refuse();
        }
    }
    bool flag() {
        const uint8_t value = take<uint8_t>();
        require(value <= 1);
        return value == 1;
    }
    /** A float no larger than a bound, which no NaN and no infinity is. */
    float number(float most = LIVE_NUMBER_MOST) {
        const float value = take<float>();
        require(std::fabs(value) <= most);
        return value;
    }
    void numbers(size_t count, float most = LIVE_NUMBER_MOST) {
        for (size_t i = 0; i < count; i++) {
            (void)number(most);
        }
    }
    void same(float value) {
        require(std::bit_cast<uint32_t>(take<float>()) == std::bit_cast<uint32_t>(value));
    }
    /** A velocity or a spin, and true when the engine counts it as none. */
    bool still() {
        std::array<float, VECTOR_FLOATS> part = {};
        for (float &value : part) {
            value = number(LIVE_SPEED_MOST);
        }
        return JPH::Vec3(part[0], part[1], part[2]).IsNearZero();
    }
    /** A unit, by the very test that the engine asserts. */
    void rotation() {
        std::array<float, QUAT_FLOATS> part = {};
        for (float &value : part) {
            value = number();
        }
        require(JPH::Quat(part[0], part[1], part[2], part[3]).IsNormalized());
    }
    bool ok() const {
        return good;
    }
    bool done() const {
        return good && left == 0;
    }

  private:
    void refuse() {
        good = false;
        left = 0;
    }

    const uint8_t *in;
    size_t left;
    bool good = true;
};

/** The step and the pull must be those of this world, which never changes them. */
void check_globals(Cursor &c, const MoTechPhysicsWorld &world) {
    c.require(c.take<uint8_t>() == static_cast<uint8_t>(JPH::EStateRecorderState::All));
    /* the engine keeps the length of its last collision step, or 0 before the first */
    const float step = world.dt / static_cast<float>(world.config.collision_steps);
    const float dt = c.take<float>();
    c.require(std::bit_cast<uint32_t>(dt) == 0 ||
              std::bit_cast<uint32_t>(dt) == std::bit_cast<uint32_t>(step));
    const JPH::Vec3 gravity = world.system.GetGravity();
    c.same(gravity.GetX());
    c.same(gravity.GetY());
    c.same(gravity.GetZ());
}

/** The engine lists every body of the world, in the order of the slots. */
void check_bodies(Cursor &c, const std::vector<EngineBody> &bodies) {
    c.require(c.take<uint32_t>() == bodies.size());
    for (size_t i = 0; c.ok() && i < bodies.size(); i++) {
        c.require(c.take<uint32_t>() == bodies[i].id);
        const bool active = c.flag();
        c.require(!active || !bodies[i].fixed);
        c.numbers(VECTOR_FLOATS, LIVE_PLACE_MOST);
        c.rotation();
        if (bodies[i].fixed) {
            continue;
        }
        const bool halted = c.still();
        const bool unturned = c.still();
        c.require(active || (halted && unturned)); /* the engine stops a body that falls asleep */
        c.numbers(PUSH_FLOATS);
        for (size_t sphere = 0; sphere < SLEEP_SPHERES; sphere++) {
            c.numbers(VECTOR_FLOATS, LIVE_PLACE_MOST);
            const float radius = c.number(LIVE_PLACE_MOST);
            c.require(radius >= 0.0f);
        }
        c.require(c.number() >= 0.0f); /* how long it has been still */
        c.require(c.flag());           /* every body may rest */
    }
}

bool has_body(const std::vector<EngineBody> &bodies, uint32_t id) {
    const auto place =
        std::lower_bound(bodies.begin(), bodies.end(), id & JPH::BodyID::cMaxBodyIndex,
                         [](const EngineBody &body, uint32_t index) {
                             return (body.id & JPH::BodyID::cMaxBodyIndex) < index;
                         });
    return place != bodies.end() && place->id == id;
}

ContactKey take_key(Cursor &c) {
    ContactKey key = {};
    for (uint32_t &part : key) {
        part = c.take<uint32_t>();
    }
    return key;
}

/** What the contacts of a state take of the cache. */
struct Contacts {
    uint64_t pairs = 0;
    uint64_t manifolds = 0;
    uint64_t bytes = 0;
};

/** The contacts of one pair of bodies, sorted and each between those two. */
void check_pair(Cursor &c, const std::vector<EngineBody> &bodies, uint64_t pair, Contacts &sum) {
    const uint32_t first = static_cast<uint32_t>(pair);
    const uint32_t second = static_cast<uint32_t>(pair >> 32);
    c.require(first != second && has_body(bodies, first) && has_body(bodies, second));
    c.numbers(PAIR_FLOATS);
    const uint32_t count = c.take<uint32_t>();
    ContactKey last = {};
    for (uint32_t i = 0; c.ok() && i < count; i++) {
        const ContactKey key = take_key(c);
        c.require(key[0] == first && key[2] == second && (i == 0 || last < key));
        last = key;
        const uint32_t points = c.take<uint16_t>();
        c.require(points >= 1 && points <= POINTS_MOST);
        c.numbers(MANIFOLD_FLOATS);
        for (uint32_t point = 0; c.ok() && point < points; point++) {
            c.numbers(POINT_FLOATS);
        }
        sum.manifolds++;
        sum.bytes += MANIFOLD_STORE_BYTES + POINT_STORE_BYTES * (points - 1);
    }
}

/** The contacts fit the cache of the world, so reading them cannot run out of room half way. */
void check_contacts(Cursor &c, const MoTechPhysicsWorld &world,
                    const std::vector<EngineBody> &bodies) {
    const uint64_t pair_room = pair_limit(world.config.max_bodies);
    const uint64_t contact_room = contact_limit(world.config.max_bodies);
    Contacts sum;
    sum.pairs = c.take<uint32_t>();
    c.require(sum.pairs <= pair_room);
    uint64_t last_pair = 0;
    for (uint64_t i = 0; c.ok() && i < sum.pairs; i++) {
        const uint64_t pair = c.take<uint64_t>();
        c.require(i == 0 || last_pair < pair);
        last_pair = pair;
        sum.bytes += PAIR_PADDED_BYTES;
        check_pair(c, bodies, pair, sum);
    }
    /* then the contacts that a fast body only reported */
    const uint32_t swept = c.take<uint32_t>();
    ContactKey last = {};
    for (uint32_t i = 0; c.ok() && i < swept; i++) {
        const ContactKey key = take_key(c);
        c.require(has_body(bodies, key[0]) && has_body(bodies, key[2]) && (i == 0 || last < key));
        last = key;
        sum.manifolds++;
        sum.bytes += MANIFOLD_STORE_BYTES;
    }
    const uint64_t store =
        pair_room * PAIR_STORE_BYTES +
        contact_room * (MANIFOLD_STORE_BYTES + POINT_STORE_BYTES * (POINTS_MOST - 1));
    c.require(sum.manifolds <= contact_room && sum.bytes <= store);
}

void check_motor_state(Cursor &c, bool speeds) {
    const uint32_t state = c.take<uint32_t>();
    c.require(state == static_cast<uint32_t>(JPH::EMotorState::Off) ||
              state == static_cast<uint32_t>(JPH::EMotorState::Position) ||
              (speeds && state == static_cast<uint32_t>(JPH::EMotorState::Velocity)));
}

/** The joints of the state, in the order of the solver. */
void check_joints(Cursor &c, const std::vector<EngineJoint> &kinds) {
    c.require(c.take<uint32_t>() == kinds.size());
    for (size_t i = 0; c.ok() && i < kinds.size(); i++) {
        c.require(c.take<uint32_t>() == i);
        c.require(c.flag()); /* every joint holds */
        if (kinds[i] == EngineJoint::Welded) {
            c.numbers(WELD_IMPULSES);
            continue;
        }
        if (kinds[i] != EngineJoint::Ball) {
            c.numbers(HINGE_IMPULSES);
            check_motor_state(c, kinds[i] == EngineJoint::Driven);
            c.numbers(HINGE_TARGETS);
            continue;
        }
        c.numbers(BALL_IMPULSES);
        for (size_t motor = 0; motor < BALL_MOTORS; motor++) {
            check_motor_state(c, false);
        }
        c.numbers(VECTOR_FLOATS);
        c.rotation();
    }
}

} // namespace

bool engine_state_fits(const MoTechPhysicsWorld &world, const uint8_t *bytes, size_t size,
                       const EngineContent &content) {
    Cursor c(bytes, size);
    check_globals(c, world);
    check_bodies(c, content.bodies);
    check_contacts(c, world, content.bodies);
    check_joints(c, content.joint_kinds);
    return c.done();
}

} // namespace motech_jolt
