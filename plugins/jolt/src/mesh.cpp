#include "world.h"

#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>

/*
 * The content of a world: level meshes and compounds. Both live in one list of slots, and a body
 * that uses one counts as a user of it.
 */

namespace motech_jolt {

namespace {

/** A hull whose volume is a smaller share of the cube around it is flat, and its inertia is lost in
 * the float math. */
constexpr float FLAT_SHARE = 1.0e-6f;

/** Puts a shape into the first free slot. */
int keep_shape(MoTechPhysicsWorld &world, const JPH::ShapeRefC &shape, bool compound,
               MoTechMeshId *out) {
    size_t index = 0;
    while (index < world.meshes.size() && world.meshes[index].shape != nullptr) {
        index++;
    }
    if (index >= ID_INDEX_MASK) {
        return MOTECH_ERR_FULL;
    }
    if (index == world.meshes.size()) {
        world.meshes.emplace_back();
    }
    world.meshes[index].shape = shape;
    world.meshes[index].compound = compound;
    *out = make_id(static_cast<uint32_t>(index), world.meshes[index].generation);
    return MOTECH_OK;
}

/** Frees the slot of a shape that no body uses. */
int free_shape(MoTechPhysicsWorld *world, MoTechMeshId id, bool compound) {
    if (world == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    MeshSlot *mesh = find_mesh(*world, id, compound);
    if (mesh == nullptr) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (mesh->users > 0) {
        return MOTECH_ERR_READONLY;
    }
    mesh->shape = nullptr;
    mesh->generation++;
    return MOTECH_OK;
}

int mesh_create(MoTechPhysicsWorld *world, const MoTechLevelMesh *mesh, MoTechMeshId *out) {
    int rc = motech_level_mesh_validate(mesh);
    if (world == nullptr || rc != MOTECH_OK || out == nullptr) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    JPH::VertexList corners;
    corners.reserve(mesh->vertex_count);
    for (uint32_t i = 0; i < mesh->vertex_count; i++) {
        const MoTechVec3 &v = mesh->vertices[i];
        if (!place_fits(v)) {
            return MOTECH_ERR_INVALID;
        }
        corners.push_back(JPH::Float3(v.x, v.y, v.z));
    }
    JPH::IndexedTriangleList triangles;
    triangles.reserve(mesh->triangle_count);
    for (uint32_t i = 0; i < mesh->triangle_count; i++) {
        const uint32_t *k = &mesh->indices[static_cast<size_t>(i) * 3];
        triangles.push_back(JPH::IndexedTriangle(k[0], k[1], k[2], 0, mesh->surfaces[i]));
    }
    JPH::MeshShapeSettings settings(std::move(corners), std::move(triangles));
    settings.mPerTriangleUserData = true;
    JPH::Shape::ShapeResult result = settings.Create();
    if (result.HasError()) {
        return MOTECH_ERR_INVALID;
    }
    return keep_shape(*world, result.Get(), false, out);
}

int mesh_destroy(MoTechPhysicsWorld *world, MoTechMeshId id) {
    return free_shape(world, id, false);
}

/** Builds the hull of a part, or returns null when its points enclose no volume. */
JPH::Ref<JPH::Shape> make_hull(const MoTechCompoundPart &part) {
    JPH::Array<JPH::Vec3> points;
    points.reserve(part.point_count);
    for (uint32_t i = 0; i < part.point_count; i++) {
        if (!(motech_vec3_length(part.points[i]) <= EXTENT_MOST)) {
            return nullptr;
        }
        points.push_back(to_jolt(part.points[i]));
    }
    const JPH::Shape::ShapeResult result = JPH::ConvexHullShapeSettings(points).Create();
    if (result.HasError()) {
        return nullptr;
    }
    const JPH::Ref<JPH::Shape> hull = result.Get();
    const float across = hull->GetLocalBounds().GetSize().ReduceMax();
    return hull->GetVolume() > FLAT_SHARE * across * across * across ? hull : nullptr;
}

/** Builds one part, or returns null when the engine cannot hold it. */
JPH::Ref<JPH::Shape> make_part(const MoTechCompoundPart &part) {
    if (!(motech_vec3_length(part.position) <= EXTENT_MOST)) {
        return nullptr;
    }
    if (part.kind == MOTECH_PART_HULL) {
        return make_hull(part);
    }
    const bool fits =
        extent_fits(part.size.x) && extent_fits(part.size.y) && extent_fits(part.size.z);
    return fits ? make_box(part.size) : nullptr;
}

int compound_create(MoTechPhysicsWorld *world, const MoTechCompoundDesc *desc, MoTechMeshId *out) {
    const int rc = motech_compound_validate(desc);
    if (world == nullptr || rc != MOTECH_OK || out == nullptr) {
        return rc != MOTECH_OK ? rc : MOTECH_ERR_INVALID;
    }
    JPH::StaticCompoundShapeSettings settings;
    for (size_t i = 0; i < desc->part_count; i++) {
        const MoTechCompoundPart &part = desc->parts[i];
        const JPH::Ref<JPH::Shape> shape = make_part(part);
        if (shape == nullptr) {
            return MOTECH_ERR_INVALID;
        }
        shape->SetUserData(part.surface);
        settings.AddShape(to_jolt(part.position), to_jolt(part.rotation).Normalized(), shape);
    }
    const JPH::Shape::ShapeResult result = settings.Create();
    if (result.HasError()) {
        return MOTECH_ERR_INVALID;
    }
    return keep_shape(*world, result.Get(), true, out);
}

int compound_destroy(MoTechPhysicsWorld *world, MoTechMeshId id) {
    return free_shape(world, id, true);
}

} // namespace

MeshSlot *find_mesh(MoTechPhysicsWorld &world, MoTechMeshId id, bool compound) {
    uint32_t index = index_of(id);
    if (id == 0 || index >= world.meshes.size() || world.meshes[index].shape == nullptr ||
        world.meshes[index].compound != compound ||
        make_id(index, world.meshes[index].generation) != id) {
        return nullptr;
    }
    return &world.meshes[index];
}

MeshSlot *mesh_of(MoTechPhysicsWorld &world, const MoTechBodyDesc &desc) {
    return find_mesh(world, desc.mesh, desc.shape == MOTECH_SHAPE_COMPOUND);
}

uint32_t surface_of(const BodySlot &slot, const JPH::Body &body, const JPH::SubShapeID &part) {
    if (slot.desc.shape == MOTECH_SHAPE_MESH) {
        return static_cast<const JPH::MeshShape *>(body.GetShape())->GetTriangleUserData(part);
    }
    if (slot.desc.shape == MOTECH_SHAPE_COMPOUND) {
        return static_cast<uint32_t>(body.GetShape()->GetSubShapeUserData(part));
    }
    return 0;
}

void fill_mesh_calls(MoTechPhysicsApi &api) {
    api.mesh_create = mesh_create;
    api.mesh_destroy = mesh_destroy;
    api.compound_create = compound_create;
    api.compound_destroy = compound_destroy;
}

} // namespace motech_jolt
