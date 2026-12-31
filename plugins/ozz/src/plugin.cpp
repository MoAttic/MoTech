#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/ik_aim_job.h>
#include <ozz/animation/runtime/ik_two_bone_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/simd_quaternion.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/memory/unique_ptr.h>
#include <ozz/base/span.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <vector>

extern "C" {
#include "motech/profiler.h"
#include "motech_ozz.h"
}

namespace {

namespace anim = ozz::animation;
namespace math = ozz::math;

constexpr size_t LANES = 4;
constexpr float REST_BELOW = 1.0e-3f; /* a joint with less weight than this keeps its rest place */
constexpr float HALF_MOST = 65504.0f; /* clips store positions and scales as half floats */
/* The builder divides by the length of a clip and indexes it every few seconds, so a length near 0
 * makes its key times NaN and an endless one never finishes. */
constexpr float SECONDS_LEAST = 1.0e-6f;
constexpr float SECONDS_MOST = 86400.0f;

using SoaPose = std::vector<math::SoaTransform>;

/** One skeleton. The engine orders joints depth first, so every pose is reordered on its way. */
struct Skeleton {
    ozz::unique_ptr<anim::Skeleton> engine;
    std::vector<uint32_t> place; /* the engine index of each joint */
    std::vector<int32_t> parents;
    std::vector<MoTechTransform> rest;
    SoaPose soa_rest;
    uint32_t clips = 0;
};

/** One clip and its cursor. */
struct Clip {
    MoTechSkeletonId skeleton = 0;
    float seconds = 0.0f;
    ozz::unique_ptr<anim::Animation> engine;
    anim::SamplingJob::Context cursor;
};

} // namespace

/** The plugin. An id is an index above 0, and it is never used twice. */
struct MoTechOzz {
    MoTechAnimationApi api;
    std::vector<std::unique_ptr<Skeleton>> skeletons;
    std::vector<std::unique_ptr<Clip>> clips;
};

namespace {

template <class T> T *find(const std::vector<std::unique_ptr<T>> &list, uint32_t id) {
    return id != 0 && id <= list.size() ? list[id - 1].get() : nullptr;
}

/** The seven parts and three scales of one group of four joints. */
struct Lanes {
    float value[10][LANES];
};

void put_lane(Lanes &lanes, size_t lane, const MoTechTransform &t) {
    const float parts[10] = {t.position.x, t.position.y, t.position.z, t.rotation.x, t.rotation.y,
                             t.rotation.z, t.rotation.w, t.scale.x,    t.scale.y,    t.scale.z};
    for (size_t i = 0; i < 10; i++) {
        lanes.value[i][lane] = parts[i];
    }
}

MoTechTransform take_lane(const Lanes &lanes, size_t lane) {
    const auto part = [&](size_t i) { return lanes.value[i][lane]; };
    return {motech_vec3(part(0), part(1), part(2)), motech_quat(part(3), part(4), part(5), part(6)),
            motech_vec3(part(7), part(8), part(9))};
}

/** Packs a pose into the order and the layout of the engine. */
SoaPose pack(const Skeleton &skeleton, const MoTechTransform *pose) {
    static constexpr MoTechTransform nothing = {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    const size_t groups = static_cast<size_t>(skeleton.engine->num_soa_joints());
    std::vector<Lanes> lanes(groups);
    for (size_t i = 0; i < groups * LANES; i++) {
        put_lane(lanes[i / LANES], i % LANES, nothing);
    }
    for (size_t i = 0; i < skeleton.place.size(); i++) {
        put_lane(lanes[skeleton.place[i] / LANES], skeleton.place[i] % LANES, pose[i]);
    }
    SoaPose out(groups);
    for (size_t g = 0; g < groups; g++) {
        const auto load = [&](size_t i) { return math::simd_float4::LoadPtrU(lanes[g].value[i]); };
        out[g].translation = {load(0), load(1), load(2)};
        out[g].rotation = {load(3), load(4), load(5), load(6)};
        out[g].scale = {load(7), load(8), load(9)};
    }
    return out;
}

/** Unpacks a pose of the engine into the joint order of the contract. Writes nothing and returns
 * false when the math overflowed, so no caller ever gets a pose that is not finite. */
bool unpack(const Skeleton &skeleton, const SoaPose &pose, MoTechTransform *out) {
    std::vector<Lanes> lanes(pose.size());
    for (size_t g = 0; g < pose.size(); g++) {
        const math::SoaTransform &t = pose[g];
        const math::SimdFloat4 parts[10] = {
            t.translation.x, t.translation.y, t.translation.z, t.rotation.x, t.rotation.y,
            t.rotation.z,    t.rotation.w,    t.scale.x,       t.scale.y,    t.scale.z};
        for (size_t i = 0; i < 10; i++) {
            math::StorePtrU(parts[i], lanes[g].value[i]);
        }
    }
    std::vector<MoTechTransform> made(skeleton.place.size());
    for (size_t i = 0; i < made.size(); i++) {
        made[i] = take_lane(lanes[skeleton.place[i] / LANES], skeleton.place[i] % LANES);
        made[i].rotation = motech_quat_normalize(made[i].rotation);
    }
    if (!motech_transforms_valid(made.data(), made.size())) {
        return false;
    }
    std::copy(made.begin(), made.end(), out);
    return true;
}

/** Adds the children of one joint, named by their index so the new order can be read back. */
void add_children(const MoTechSkeletonDesc &desc, int32_t parent,
                  anim::offline::RawSkeleton::Joint::Children &out) {
    for (size_t i = 0; i < desc.joint_count; i++) {
        if (desc.joints[i].parent != parent) {
            continue;
        }
        const MoTechTransform &rest = desc.joints[i].rest;
        anim::offline::RawSkeleton::Joint joint;
        joint.name = std::to_string(i).c_str();
        joint.transform.translation = {rest.position.x, rest.position.y, rest.position.z};
        joint.transform.rotation = {rest.rotation.x, rest.rotation.y, rest.rotation.z,
                                    rest.rotation.w};
        joint.transform.scale = {rest.scale.x, rest.scale.y, rest.scale.z};
        add_children(desc, static_cast<int32_t>(i), joint.children);
        out.push_back(std::move(joint));
    }
}

int skeleton_create(void *self, const MoTechSkeletonDesc *desc, MoTechSkeletonId *out) {
    const int rc = motech_skeleton_validate(desc);
    if (rc != MOTECH_OK || out == nullptr) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    anim::offline::RawSkeleton raw;
    add_children(*desc, -1, raw.roots);
    auto skeleton = std::make_unique<Skeleton>();
    skeleton->engine = anim::offline::SkeletonBuilder()(raw);
    if (!skeleton->engine) {
        return MOTECH_ERR_INVALID;
    }
    skeleton->place.resize(desc->joint_count);
    uint32_t at = 0;
    for (const char *name : skeleton->engine->joint_names()) {
        size_t joint = 0;
        std::from_chars(name, name + std::strlen(name), joint);
        skeleton->place[joint] = at++;
    }
    for (size_t i = 0; i < desc->joint_count; i++) {
        skeleton->parents.push_back(desc->joints[i].parent);
        skeleton->rest.push_back(desc->joints[i].rest);
    }
    skeleton->soa_rest = pack(*skeleton, skeleton->rest.data());
    auto *plugin = static_cast<MoTechOzz *>(self);
    plugin->skeletons.push_back(std::move(skeleton));
    *out = static_cast<MoTechSkeletonId>(plugin->skeletons.size());
    return MOTECH_OK;
}

int skeleton_destroy(void *self, MoTechSkeletonId id) {
    auto *plugin = static_cast<MoTechOzz *>(self);
    const Skeleton *skeleton = find(plugin->skeletons, id);
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (skeleton->clips > 0) {
        return MOTECH_ERR_READONLY;
    }
    plugin->skeletons[id - 1].reset();
    return MOTECH_OK;
}

/** Adds a key. The builder keeps a key time as a share of the length, and a sample between two keys
 * of one share divides by 0, so the later of them replaces the earlier one. */
template <class List, class Value>
void add_key(List &list, float seconds, float length, const Value &value) {
    const float per_second = 1.0f / length;
    const float share = seconds * per_second;
    float time = seconds;
    if (share == 0.0f) {
        time = 0.0f; /* the builder adds its own key at 0 unless this one is there */
    } else if (share == length * per_second) {
        time = length; /* and its own key at the end */
    }
    if (!list.empty() && list.back().time * per_second == time * per_second) {
        list.pop_back();
    }
    list.push_back({time, value});
}

/** Copies the keys of one joint. A list without keys holds the rest value from the start. */
void copy_track(const MoTechClipTrack &from, const MoTechTransform &rest, float length,
                anim::offline::RawAnimation::JointTrack &to) {
    const MoTechVec3Key still = {0.0f, rest.position};
    const MoTechQuatKey straight = {0.0f, rest.rotation};
    const MoTechVec3Key whole = {0.0f, rest.scale};
    const auto keys = [](auto *list, uint32_t count, const auto &fallback) {
        return count > 0 ? std::span(list, count) : std::span(&fallback, 1);
    };
    for (const MoTechVec3Key &k : keys(from.positions, from.position_count, still)) {
        add_key(to.translations, k.seconds, length, math::Float3(k.value.x, k.value.y, k.value.z));
    }
    for (const MoTechQuatKey &k : keys(from.rotations, from.rotation_count, straight)) {
        add_key(to.rotations, k.seconds, length,
                math::Quaternion(k.value.x, k.value.y, k.value.z, k.value.w));
    }
    for (const MoTechVec3Key &k : keys(from.scales, from.scale_count, whole)) {
        add_key(to.scales, k.seconds, length, math::Float3(k.value.x, k.value.y, k.value.z));
    }
}

/** True when every position and scale of a clip survives the compression. */
bool storable(const anim::offline::RawAnimation &raw) {
    const auto fits = [](const auto &key) {
        return std::abs(key.value.x) <= HALF_MOST && std::abs(key.value.y) <= HALF_MOST &&
               std::abs(key.value.z) <= HALF_MOST;
    };
    return std::all_of(raw.tracks.begin(), raw.tracks.end(), [&](const auto &track) {
        return std::all_of(track.translations.begin(), track.translations.end(), fits) &&
               std::all_of(track.scales.begin(), track.scales.end(), fits);
    });
}

int clip_create(void *self, const MoTechClipDesc *desc, MoTechClipId *out) {
    if (desc == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    auto *plugin = static_cast<MoTechOzz *>(self);
    Skeleton *skeleton = find(plugin->skeletons, desc->skeleton);
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const int rc = motech_clip_validate(desc, skeleton->place.size());
    if (rc != MOTECH_OK) {
        return rc;
    }
    if (!(desc->seconds >= SECONDS_LEAST && desc->seconds <= SECONDS_MOST)) {
        return MOTECH_ERR_INVALID;
    }
    anim::offline::RawAnimation raw;
    raw.duration = desc->seconds;
    raw.tracks.resize(desc->track_count);
    for (size_t i = 0; i < desc->track_count; i++) {
        copy_track(desc->tracks[i], skeleton->rest[i], desc->seconds,
                   raw.tracks[skeleton->place[i]]);
    }
    if (!storable(raw)) {
        return MOTECH_ERR_INVALID;
    }
    auto clip = std::make_unique<Clip>();
    clip->engine = anim::offline::AnimationBuilder()(raw);
    if (!clip->engine) {
        return MOTECH_ERR_INVALID;
    }
    clip->skeleton = desc->skeleton;
    clip->seconds = desc->seconds;
    clip->cursor.Resize(skeleton->engine->num_joints());
    plugin->clips.push_back(std::move(clip));
    skeleton->clips++; /* only once the clip is kept */
    *out = static_cast<MoTechClipId>(plugin->clips.size());
    return MOTECH_OK;
}

int clip_destroy(void *self, MoTechClipId id) {
    auto *plugin = static_cast<MoTechOzz *>(self);
    const Clip *clip = find(plugin->clips, id);
    /* a skeleton outlives its clips, so a clip has one */
    Skeleton *skeleton = clip != nullptr ? find(plugin->skeletons, clip->skeleton) : nullptr;
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    skeleton->clips--;
    plugin->clips[id - 1].reset();
    return MOTECH_OK;
}

int sample(void *self, MoTechClipId id, float seconds, MoTechTransform *pose, size_t joint_count) {
    const auto *plugin = static_cast<MoTechOzz *>(self);
    Clip *clip = find(plugin->clips, id);
    if (clip == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    const Skeleton &skeleton = *find(plugin->skeletons, clip->skeleton);
    if (pose == nullptr || joint_count != skeleton.place.size() || !(seconds >= 0.0f) ||
        seconds > clip->seconds) {
        return MOTECH_ERR_INVALID;
    }
    SoaPose local(skeleton.soa_rest.size());
    anim::SamplingJob job;
    job.animation = clip->engine.get();
    job.context = &clip->cursor;
    /* the builder puts the last key at this share, which may round below 1 */
    job.ratio = std::min(seconds / clip->seconds, clip->seconds * (1.0f / clip->seconds));
    job.output = ozz::make_span(local);
    /* nothing in the zone throws, so it always ends */
    MOTECH_PROFILE_BEGIN(sample_zone, "Animation Sample", MOTECH_PROFILE_TAG_ANIMATION,
                         MOTECH_PROFILE_WALL);
    const bool sampled = job.Run() && unpack(skeleton, local, pose);
    MOTECH_PROFILE_END(sample_zone);
    return sampled ? MOTECH_OK : MOTECH_ERR_INVALID;
}

/** The scale that an additive layer adds. A joint without a rest scale gains nothing. */
float scale_ratio(float now, float rest) {
    const float ratio = now / rest;
    return std::isfinite(ratio) ? ratio : 1.0f;
}

/** The difference between a pose and the rest pose, which is what an additive layer adds. */
std::vector<MoTechTransform> difference(const Skeleton &skeleton, const MoTechTransform *pose) {
    std::vector<MoTechTransform> out(skeleton.rest.size());
    for (size_t i = 0; i < out.size(); i++) {
        const MoTechTransform &rest = skeleton.rest[i];
        out[i].position = motech_vec3_sub(pose[i].position, rest.position);
        out[i].rotation = motech_quat_normalize(
            motech_quat_mul(pose[i].rotation, motech_quat_inverse(rest.rotation)));
        out[i].scale = motech_vec3(scale_ratio(pose[i].scale.x, rest.scale.x),
                                   scale_ratio(pose[i].scale.y, rest.scale.y),
                                   scale_ratio(pose[i].scale.z, rest.scale.z));
    }
    return out;
}

/** The weight of each joint in the order and the layout of the engine. */
std::vector<math::SimdFloat4> pack_weights(const Skeleton &skeleton, const float *weights) {
    std::vector<float> flat(skeleton.soa_rest.size() * LANES, 0.0f);
    for (size_t i = 0; i < skeleton.place.size(); i++) {
        flat[skeleton.place[i]] = weights[i];
    }
    std::vector<math::SimdFloat4> out(skeleton.soa_rest.size());
    for (size_t g = 0; g < out.size(); g++) {
        out[g] = math::simd_float4::LoadPtrU(&flat[g * LANES]);
    }
    return out;
}

int blend(void *self, MoTechSkeletonId id, const MoTechBlendLayer *layers, size_t layer_count,
          MoTechTransform *pose, size_t joint_count) {
    const Skeleton *skeleton = find(static_cast<MoTechOzz *>(self)->skeletons, id);
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (pose == nullptr || joint_count != skeleton->place.size() ||
        motech_blend_validate(layers, layer_count, joint_count) != MOTECH_OK) {
        return MOTECH_ERR_INVALID;
    }
    std::vector<SoaPose> poses(layer_count);
    std::vector<std::vector<math::SimdFloat4>> weights(layer_count);
    std::vector<anim::BlendingJob::Layer> mixed;
    std::vector<anim::BlendingJob::Layer> added;
    for (size_t i = 0; i < layer_count; i++) {
        const bool additive = layers[i].additive != 0;
        poses[i] = additive ? pack(*skeleton, difference(*skeleton, layers[i].pose).data())
                            : pack(*skeleton, layers[i].pose);
        anim::BlendingJob::Layer layer;
        layer.weight = layers[i].weight;
        layer.transform = ozz::make_span(poses[i]);
        if (layers[i].joint_weights != nullptr) {
            weights[i] = pack_weights(*skeleton, layers[i].joint_weights);
            layer.joint_weights = ozz::make_span(weights[i]);
        }
        (additive ? added : mixed).push_back(layer);
    }
    SoaPose result(skeleton->soa_rest.size());
    anim::BlendingJob job;
    job.threshold = REST_BELOW;
    job.layers = ozz::make_span(mixed);
    job.additive_layers = ozz::make_span(added);
    job.rest_pose = ozz::make_span(skeleton->soa_rest);
    job.output = ozz::make_span(result);
    if (!job.Run() || !unpack(*skeleton, result, pose)) {
        return MOTECH_ERR_INVALID;
    }
    return MOTECH_OK;
}

/** True when every number of a matrix is finite. */
bool finite_matrix(const math::Float4x4 &matrix) {
    return std::all_of(std::begin(matrix.cols), std::end(matrix.cols), [](math::SimdFloat4 column) {
        float values[LANES];
        math::StorePtrU(column, values);
        return std::all_of(std::begin(values), std::end(values),
                           [](float value) { return std::isfinite(value); });
    });
}

/** Computes the model matrix of every joint in the order of the engine. */
bool to_model(const Skeleton &skeleton, const MoTechTransform *pose,
              std::vector<math::Float4x4> &out) {
    const SoaPose local = pack(skeleton, pose);
    out.resize(skeleton.place.size());
    anim::LocalToModelJob job;
    job.skeleton = skeleton.engine.get();
    job.input = ozz::make_span(local);
    job.output = ozz::make_span(out);
    /* finite joints far apart still overflow when the chain is multiplied out */
    return job.Run() && std::all_of(out.begin(), out.end(), finite_matrix);
}

int model_matrices(void *self, MoTechSkeletonId id, const MoTechTransform *pose,
                   float (*matrices)[MOTECH_MATRIX_FLOATS], size_t joint_count) {
    const Skeleton *skeleton = find(static_cast<MoTechOzz *>(self)->skeletons, id);
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    std::vector<math::Float4x4> model;
    if (matrices == nullptr || joint_count != skeleton->place.size() ||
        !motech_transforms_valid(pose, joint_count) || !to_model(*skeleton, pose, model)) {
        return MOTECH_ERR_INVALID;
    }
    for (size_t i = 0; i < joint_count; i++) {
        for (size_t column = 0; column < LANES; column++) {
            math::StorePtrU(model[skeleton->place[i]].cols[column], &matrices[i][column * LANES]);
        }
    }
    return MOTECH_OK;
}

math::SimdFloat4 load3(MoTechVec3 v) {
    return math::simd_float4::Load(v.x, v.y, v.z, 0.0f);
}

bool finite3(MoTechVec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/** A joint turned by a correction that the solver gives in the space of the joint. */
MoTechTransform turned(const MoTechTransform &joint, const math::SimdQuaternion &correction) {
    float q[LANES];
    math::StorePtrU(correction.xyzw, q);
    MoTechTransform out = joint;
    out.rotation =
        motech_quat_normalize(motech_quat_mul(joint.rotation, motech_quat(q[0], q[1], q[2], q[3])));
    return out;
}

/** True when `above` is a parent of `below`, near or far. */
bool is_ancestor(const Skeleton &skeleton, uint32_t above, uint32_t below) {
    if (above >= skeleton.parents.size() || below >= skeleton.parents.size()) {
        return false;
    }
    int32_t at = skeleton.parents[below];
    while (at >= 0 && static_cast<uint32_t>(at) != above) {
        at = skeleton.parents[static_cast<size_t>(at)];
    }
    return at >= 0;
}

int two_bone_ik(void *self, MoTechSkeletonId id, const MoTechTwoBoneIk *ik, MoTechTransform *pose,
                size_t joint_count) {
    const Skeleton *skeleton = find(static_cast<MoTechOzz *>(self)->skeletons, id);
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    std::vector<math::Float4x4> model;
    if (ik == nullptr || joint_count != skeleton->place.size() ||
        !motech_transforms_valid(pose, joint_count) || !finite3(ik->target) || !finite3(ik->pole) ||
        !finite3(ik->middle_axis) || !(ik->soften > 0.0f) || ik->soften > 1.0f ||
        !(ik->weight >= 0.0f) || ik->weight > 1.0f ||
        !is_ancestor(*skeleton, ik->start, ik->middle) ||
        !is_ancestor(*skeleton, ik->middle, ik->end) || !to_model(*skeleton, pose, model)) {
        return MOTECH_ERR_INVALID;
    }
    math::SimdQuaternion start;
    math::SimdQuaternion middle;
    bool reached = false;
    anim::IKTwoBoneJob job;
    job.target = load3(ik->target);
    job.pole_vector = load3(ik->pole);
    job.mid_axis = load3(ik->middle_axis);
    job.soften = ik->soften;
    job.weight = ik->weight;
    job.start_joint = &model[skeleton->place[ik->start]];
    job.mid_joint = &model[skeleton->place[ik->middle]];
    job.end_joint = &model[skeleton->place[ik->end]];
    job.start_joint_correction = &start;
    job.mid_joint_correction = &middle;
    job.reached = &reached;
    if (!job.Run()) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechTransform bent[] = {turned(pose[ik->start], start),
                                    turned(pose[ik->middle], middle)};
    if (!motech_transforms_valid(bent, 2)) {
        return MOTECH_ERR_INVALID;
    }
    pose[ik->start] = bent[0];
    pose[ik->middle] = bent[1];
    return reached ? 1 : 0;
}

int aim_ik(void *self, MoTechSkeletonId id, const MoTechAimIk *ik, MoTechTransform *pose,
           size_t joint_count) {
    const Skeleton *skeleton = find(static_cast<MoTechOzz *>(self)->skeletons, id);
    if (skeleton == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    std::vector<math::Float4x4> model;
    if (ik == nullptr || joint_count != skeleton->place.size() || ik->joint >= joint_count ||
        !motech_transforms_valid(pose, joint_count) || !finite3(ik->target) || !finite3(ik->pole) ||
        !finite3(ik->forward) || !finite3(ik->up) || !finite3(ik->offset) ||
        !(ik->weight >= 0.0f) || ik->weight > 1.0f || !to_model(*skeleton, pose, model)) {
        return MOTECH_ERR_INVALID;
    }
    math::SimdQuaternion turn;
    bool reached = false;
    anim::IKAimJob job;
    job.target = load3(ik->target);
    job.pole_vector = load3(ik->pole);
    job.forward = load3(ik->forward);
    job.up = load3(ik->up);
    job.offset = load3(ik->offset);
    job.weight = ik->weight;
    job.joint = &model[skeleton->place[ik->joint]];
    job.joint_correction = &turn;
    job.reached = &reached;
    if (!job.Run()) {
        return MOTECH_ERR_INVALID;
    }
    const MoTechTransform aimed = turned(pose[ik->joint], turn);
    if (!motech_transforms_valid(&aimed, 1)) {
        return MOTECH_ERR_INVALID;
    }
    pose[ik->joint] = aimed;
    return reached ? 1 : 0;
}

/** A callback of the table. No exception may cross into C, so a lack of memory becomes a status.
 * The library allocates with malloc and reports nothing, so this covers the plugin only. */
template <auto call, class... Args> int guarded(Args... args) noexcept {
    try {
        return call(args...);
    } catch (const std::bad_alloc &) {
        return MOTECH_ERR_NOMEM;
    }
}

} // namespace

int motech_ozz_create(MoTechOzz **out) {
    if (out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    auto *plugin = new (std::nothrow) MoTechOzz{};
    if (plugin == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    MoTechAnimationApi &api = plugin->api;
    api.table = MOTECH_TABLE_HEADER(MoTechAnimationApi);
    api.self = plugin;
    api.capabilities = MOTECH_ANIMATION_CAP_EQUAL_BITS | MOTECH_ANIMATION_CAP_IK;
    api.skeleton_create = guarded<skeleton_create>;
    api.skeleton_destroy = skeleton_destroy; /* the destroys allocate nothing */
    api.clip_create = guarded<clip_create>;
    api.clip_destroy = clip_destroy;
    api.sample = guarded<sample>;
    api.blend = guarded<blend>;
    api.model_matrices = guarded<model_matrices>;
    api.two_bone_ik = guarded<two_bone_ik>;
    api.aim_ik = guarded<aim_ik>;
    *out = plugin;
    return MOTECH_OK;
}

void motech_ozz_destroy(MoTechOzz *plugin) {
    delete plugin;
}

const MoTechAnimationApi *motech_ozz_api(const MoTechOzz *plugin) {
    return plugin != nullptr ? &plugin->api : nullptr;
}
