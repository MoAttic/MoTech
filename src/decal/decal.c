#include "motech/decal.h"

#include <math.h>

/* A face with a dot below this with the hit normal is turned: it is unfolded and has a side. */
static constexpr float TURNED = 0.9f;
/* A face plane nearer to the hit than this share of the depth runs through the hit point. */
static constexpr float ON_PLANE = 1.0e-3f;
/* The corners of a level triangle. */
static constexpr size_t CORNERS = 3;
/* The channels of a color: red, green, blue and alpha. */
static constexpr size_t CHANNELS = 4;
/* The corners that a face can have after all cuts: its own and one more for each plane. */
static constexpr size_t POLYGON = 10;
/* The planes that cut a face: both ends of u, v and depth, and the hit plane. */
static constexpr size_t PLANES = 7;

static_assert(MOTECH_DECAL_TRIANGLE_VERTICES == (POLYGON - 2) * CORNERS);

/** The frame of a mark: unit tangent, bitangent and normal. */
typedef struct Frame {
    MoTechVec3 t, b, n;
} Frame;

/** A corner of a face: its place, its place in the picture and its height over the hit plane. */
typedef struct Corner {
    MoTechVec3 position;
    float u, v, w;
} Corner;

/** A cut: a corner stays when a * u + b * v + c * w <= limit. */
typedef struct Plane {
    float a, b, c, limit;
} Plane;

/** The face in work: its normal, how it unfolds and its cuts. */
typedef struct Face {
    MoTechVec3 normal;
    float fold_u, fold_v;
    Plane planes[PLANES];
    size_t plane_count;
} Face;

/** Where the pieces go. A null array only counts. */
typedef struct Sink {
    MoTechSceneVertex *vertices;
    size_t count;
} Sink;

/** True when every component is finite. */
static bool finite3(MoTechVec3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

/** True when a value is finite and above 0. */
static bool positive(float v) {
    return isfinite(v) && v > 0.0f;
}

/** True when the sizes and the color of a mark are in range. */
static bool mark_valid(const MoTechDecal *d) {
    bool color = true;
    for (size_t i = 0; i < CHANNELS; i++) {
        color = color && isfinite(d->color[i]);
    }
    bool sized = finite3(d->center) && positive(d->half_width) && positive(d->half_height);
    bool facing = d->min_facing >= MOTECH_DECAL_LEAST_FACING && d->min_facing < 1.0f;
    bool lifted = isfinite(d->offset) && d->offset >= 0.0f;
    bool boxed = sized && positive(d->depth) && facing;
    return boxed && lifted && color;
}

/** Builds the frame of a mark, or refuses a normal and an up that give none. */
static bool frame_of(const MoTechDecal *d, Frame *out) {
    MoTechVec3 n = motech_vec3_normalize(d->normal);
    MoTechVec3 t = motech_vec3_normalize(motech_vec3_cross(motech_vec3_normalize(d->up), n));
    if (motech_vec3_dot(n, n) == 0.0f || motech_vec3_dot(t, t) == 0.0f) {
        return false;
    }
    *out = (Frame){.t = t, .b = motech_vec3_cross(n, t), .n = n};
    return true;
}

/** Sets how a face unfolds and what cuts it, or refuses a face that takes no mark. */
static bool face_of(const MoTechDecal *d, const Frame *frame, const MoTechVec3 p[static CORNERS],
                    Face *out) {
    MoTechVec3 normal = motech_vec3_normalize(
        motech_vec3_cross(motech_vec3_sub(p[1], p[0]), motech_vec3_sub(p[2], p[0])));
    float facing = motech_vec3_dot(normal, frame->n);
    if (motech_vec3_dot(normal, normal) == 0.0f || !(facing > d->min_facing)) {
        return false;
    }
    bool turned = facing < TURNED;
    float fold_u = 0.0f;
    float fold_v = 0.0f;
    if (turned) {
        fold_u = motech_vec3_dot(normal, frame->t) / (1.0f + facing);
        fold_v = motech_vec3_dot(normal, frame->b) / (1.0f + facing);
    }
    *out = (Face){.normal = normal,
                  .fold_u = fold_u,
                  .fold_v = fold_v,
                  .planes = {{1, 0, 0, d->half_width},
                             {-1, 0, 0, d->half_width},
                             {0, 1, 0, d->half_height},
                             {0, -1, 0, d->half_height},
                             {0, 0, 1, d->depth},
                             {0, 0, -1, d->depth}},
                  .plane_count = PLANES - 1};
    /* The plane of the face lies `side` from the hit. Below 0 the face looks at it. A face through
     * the hit point, as at a hit on an edge, takes the mark on both sides. */
    float side = motech_vec3_dot(normal, motech_vec3_sub(p[0], d->center));
    if (turned && fabsf(side) > ON_PLANE * d->depth) {
        out->planes[PLANES - 1] = (Plane){0, 0, side > 0.0f ? 1.0f : -1.0f, 0.0f};
        out->plane_count = PLANES;
    }
    return true;
}

/** The place of a point in the frame, unfolded along the face. */
static Corner corner_of(const MoTechDecal *d, const Frame *frame, const Face *face, MoTechVec3 p) {
    MoTechVec3 local = motech_vec3_sub(p, d->center);
    float w = motech_vec3_dot(local, frame->n);
    return (Corner){.position = p,
                    .u = motech_vec3_dot(local, frame->t) - face->fold_u * w,
                    .v = motech_vec3_dot(local, frame->b) - face->fold_v * w,
                    .w = w};
}

/** How far a corner is past a plane. Not above 0 is inside. */
static float past(const Plane *plane, const Corner *c) {
    return plane->a * c->u + plane->b * c->v + plane->c * c->w - plane->limit;
}

/** The corner on the way from a to b at the share s. */
static Corner between(const Corner *a, const Corner *b, float s) {
    MoTechVec3 step = motech_vec3_scale(motech_vec3_sub(b->position, a->position), s);
    return (Corner){.position = motech_vec3_add(a->position, step),
                    .u = a->u + (b->u - a->u) * s,
                    .v = a->v + (b->v - a->v) * s,
                    .w = a->w + (b->w - a->w) * s};
}

/** Cuts a polygon at one plane and returns the new corner count. */
static size_t cut(const Plane *plane, const Corner *in, size_t count, Corner out[static POLYGON]) {
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        const Corner *a = &in[i];
        const Corner *b = &in[(i + 1) % count];
        float da = past(plane, a);
        float db = past(plane, b);
        if (da <= 0.0f && kept < POLYGON) {
            out[kept++] = *a;
        }
        bool falling = da < 0.0f && db > 0.0f;
        bool rising = da > 0.0f && db < 0.0f;
        if (falling || rising) {
            if (kept < POLYGON) {
                out[kept++] = between(a, b, da / (da - db));
            }
        }
    }
    return kept;
}

/** The vertex of a corner, lifted off its face. */
static MoTechSceneVertex vertex_of(const MoTechDecal *d, const Face *face, const Corner *c) {
    MoTechSceneVertex vertex = {
        .position = motech_vec3_add(c->position, motech_vec3_scale(face->normal, d->offset)),
        .normal = face->normal,
        .u = 0.5f + c->u / (2.0f * d->half_width),
        .v = 0.5f - c->v / (2.0f * d->half_height)};
    for (size_t i = 0; i < CHANNELS; i++) {
        vertex.color[i] = d->color[i];
    }
    return vertex;
}

/** Writes a polygon as a fan of triangles. */
static void emit(const MoTechDecal *d, const Face *face, const Corner *corners, size_t count,
                 Sink *sink) {
    for (size_t i = 2; i < count; i++) {
        const size_t fan[CORNERS] = {0, i - 1, i};
        for (size_t k = 0; k < CORNERS; k++) {
            if (sink->vertices) {
                sink->vertices[sink->count] = vertex_of(d, face, &corners[fan[k]]);
            }
            sink->count++;
        }
    }
}

/** Cuts one level triangle to the mark and writes what is left of it. */
static void project_one(const MoTechDecal *d, const Frame *frame,
                        const MoTechVec3 p[static CORNERS], Sink *sink) {
    Face face;
    if (!face_of(d, frame, p, &face)) {
        return;
    }
    Corner work[2][POLYGON];
    for (size_t i = 0; i < CORNERS; i++) {
        work[0][i] = corner_of(d, frame, &face, p[i]);
    }
    size_t count = CORNERS;
    size_t from = 0;
    for (size_t i = 0; i < face.plane_count && count > 0; i++) {
        count = cut(&face.planes[i], work[from], count, work[1 - from]);
        from = 1 - from;
    }
    emit(d, &face, work[from], count, sink);
}

/** Runs every triangle of a mesh through the mark. */
static void project_all(const MoTechLevelMesh *mesh, const MoTechDecal *d, const Frame *frame,
                        Sink *sink) {
    for (uint32_t i = 0; i < mesh->triangle_count; i++) {
        const uint32_t *index = &mesh->indices[(size_t)i * CORNERS];
        const MoTechVec3 p[CORNERS] = {mesh->vertices[index[0]], mesh->vertices[index[1]],
                                       mesh->vertices[index[2]]};
        project_one(d, frame, p, sink);
    }
}

int motech_decal_project(const MoTechLevelMesh *mesh, const MoTechDecal *decal,
                         MoTechSceneVertex *vertices, size_t capacity, size_t *count) {
    bool no_source = !mesh || !decal;
    if (no_source || !vertices || !count) {
        return MOTECH_ERR_INVALID;
    }
    Frame frame;
    if (!mark_valid(decal) || !frame_of(decal, &frame)) {
        return MOTECH_ERR_INVALID;
    }
    int rc = motech_level_mesh_validate(mesh);
    if (rc != MOTECH_OK) {
        return rc;
    }
    Sink sink = {nullptr, 0};
    project_all(mesh, decal, &frame, &sink);
    if (sink.count > capacity) {
        return MOTECH_ERR_FULL;
    }
    sink = (Sink){vertices, 0};
    project_all(mesh, decal, &frame, &sink);
    *count = sink.count;
    return MOTECH_OK;
}

int motech_decal_ring_init(MoTechDecalRing *ring, MoTechDecalSlot *slots, uint32_t capacity,
                           uint32_t limit, uint32_t fade_ticks) {
    bool unset = !ring || !slots || limit == 0;
    if (unset || capacity < limit) {
        return MOTECH_ERR_INVALID;
    }
    *ring = (MoTechDecalRing){
        .slots = slots, .capacity = capacity, .limit = limit, .fade_ticks = fade_ticks};
    return MOTECH_OK;
}

/** The place of the mark that is `age` places after the oldest one. */
static uint32_t ring_place(const MoTechDecalRing *ring, uint32_t age) {
    return (uint32_t)(((uint64_t)ring->next + ring->capacity - ring->used + age) % ring->capacity);
}

/** True for a ring whose counts agree with each other. */
static bool ring_valid(const MoTechDecalRing *ring) {
    bool held = ring && ring->slots && ring->limit > 0;
    bool bounded = held && ring->capacity >= ring->limit && ring->next < ring->capacity;
    return bounded && ring->used <= ring->capacity && ring->fading <= ring->used;
}

int motech_decal_ring_push(MoTechDecalRing *ring, uint64_t tick, uint32_t *slot) {
    if (!slot || !ring_valid(ring)) {
        return MOTECH_ERR_INVALID;
    }
    if (ring->used - ring->fading >= ring->limit) {
        ring->slots[ring_place(ring, ring->fading)].fade_start = tick;
        ring->fading++;
    }
    if (ring->used == ring->capacity) {
        ring->used--;
        ring->fading -= ring->fading > 0 ? 1u : 0u;
    }
    *slot = ring->next;
    ring->next = (ring->next + 1) % ring->capacity;
    ring->used++;
    return MOTECH_OK;
}

float motech_decal_ring_alpha(const MoTechDecalRing *ring, uint32_t slot, uint64_t tick) {
    if (!ring_valid(ring) || slot >= ring->capacity) {
        return 0.0f;
    }
    uint32_t oldest = ring_place(ring, 0);
    uint32_t age = (uint32_t)(((uint64_t)slot + ring->capacity - oldest) % ring->capacity);
    if (age >= ring->used) {
        return 0.0f;
    }
    if (age >= ring->fading) {
        return 1.0f;
    }
    uint64_t start = ring->slots[slot].fade_start;
    uint64_t gone = tick > start ? tick - start : 0;
    return gone >= ring->fade_ticks ? 0.0f
                                    : (float)(ring->fade_ticks - gone) / (float)ring->fade_ticks;
}
