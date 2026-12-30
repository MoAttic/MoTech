#ifndef MOTECH_LIGHT_SCENE_H
#define MOTECH_LIGHT_SCENE_H

#include <stddef.h>
#include <stdint.h>

#include "motech/scene.h"

/**
 * @module The lightmap contract between a level, a baker and a renderer. A light scene holds the
 * static surfaces of a level with their albedo coordinate, uv1, their lightmap coordinate, uv2, and
 * its lights. A light bake
 * holds irradiance images, says where in them each surface lies and names the baked lights they
 * were made from by their signature. Surfaces are keyed by a room
 * and a surface id that the game picks. A bake holds no position, mesh or texture, so it can be
 * kept apart from the level it was made for. Both have a binary and a JSON form. A light scene is
 * of version 2 and a light bake of version 2, and a reader takes no other version. JSON numbers
 * need the "C" numeric locale.
 *
 * A light of group 0 is static and goes into the bake. A light of any other group stays live, so
 * a game can move, dim or recolor it every frame. A live light goes to submit_light and to
 * motech_shadow_plan as it is.
 */

/**
 * Limits of a light scene and a light bake.
 * @behavior Bounds every count, side and size, so a reader never trusts a number of a file.
 * @invariant Validation and both readers refuse anything past a limit.
 */
enum : uint32_t {
    MOTECH_LIGHT_SCENE_VERSION = 2,
    MOTECH_LIGHT_BAKE_VERSION = 2,
    MOTECH_LIGHT_SCENE_MAX_SURFACES = 1u << 16,
    MOTECH_LIGHT_SCENE_MAX_VERTICES = 1u << 16, /* of one surface */
    MOTECH_LIGHT_SCENE_MAX_INDICES = 3u << 16,  /* of one surface */
    MOTECH_LIGHT_SCENE_MAX_LIGHTS = 4096,
    MOTECH_LIGHT_SCENE_MAX_GROUP = 65535,
    MOTECH_LIGHT_BAKE_MAX_IMAGES = 1024,
    MOTECH_LIGHT_BAKE_MAX_SIDE = 8192,
    MOTECH_LIGHT_BAKE_MAX_RANGE = 1024, /* of RGBM8 */
    MOTECH_LIGHT_FILE_MAX_BYTES = 1u << 28
};

/**
 * One vertex of a static surface.
 * @behavior Holds a position, a normal, the coordinate of the albedo texture of the surface and the
 * coordinate of the surface in its own lightmap.
 * @invariant The normal has unit length. Both parts of uv1 are finite, and they may pass 0 to 1 so
 * a texture can repeat. Both parts of uv2 are from 0 to 1.
 */
typedef struct MoTechLightVertex {
    MoTechVec3 position;
    MoTechVec3 normal;
    float uv1[2];
    float uv2[2];
} MoTechLightVertex;

/**
 * One static surface of a level.
 * @behavior Holds the indexed triangles of the surface that the room and surface ids name.
 * @invariant index_count is a positive multiple of 3 and every index is below vertex_count. flags
 * holds MoTechSurfaceFlags bits only. material is a number of the game and is not read here.
 */
typedef struct MoTechLightSurface {
    uint32_t room;
    uint32_t surface;
    uint32_t material; /* the material tag of the game */
    uint32_t flags;    /* MoTechSurfaceFlags */
    uint32_t vertex_count;
    uint32_t index_count;
    const MoTechLightVertex *vertices MOTECH_COUNTED_BY(vertex_count);
    const uint32_t *indices MOTECH_COUNTED_BY(index_count);
} MoTechLightSurface;

/**
 * One light of a level.
 * @behavior Holds a scene light and the group that switches it.
 * @invariant The light passes motech_light_valid. Group 0 is static.
 */
typedef struct MoTechLightSceneLight {
    MoTechLight light;
    uint32_t group;
} MoTechLightSceneLight;

/**
 * The static form of a level.
 * @behavior Borrows the surfaces and lights of a level.
 * @invariant The surfaces are in strictly rising order of room, then surface, so each key is one
 * surface.
 */
typedef struct MoTechLightScene {
    const MoTechLightSurface *surfaces MOTECH_COUNTED_BY(surface_count);
    const MoTechLightSceneLight *lights MOTECH_COUNTED_BY(light_count);
    uint32_t surface_count;
    uint32_t light_count;
} MoTechLightScene;

/**
 * How the texels of a lightmap image are stored. Rows run from the top.
 * @behavior RGBM8 is 4 bytes a texel, and irradiance is rgb / 255 times a / 255 times range.
 * RGBA16F is 4 little endian half floats of linear irradiance. BC6H is the unsigned float block
 * format of 16 bytes for each 4 by 4 texels.
 * @invariant The values are consecutive from 0.
 */
typedef enum MoTechLightEncoding : uint32_t {
    MOTECH_LIGHT_ENCODING_RGBM8 = 0, /* "rgbm8" */
    MOTECH_LIGHT_ENCODING_RGBA16F,   /* "rgba16f" */
    MOTECH_LIGHT_ENCODING_BC6H,      /* "bc6h" */
    MOTECH_LIGHT_ENCODING_COUNT
} MoTechLightEncoding;

/**
 * One lightmap image.
 * @behavior Describes the texels by encoding, size and bytes.
 * @invariant byte_count is motech_light_image_bytes of the other fields. The sides of BC6H are
 * multiples of 4. range is above 0 for RGBM8 and 0 for every other encoding. No half float of
 * RGBA16F is negative, infinite or not a number.
 */
typedef struct MoTechLightImage {
    uint32_t encoding; /* MoTechLightEncoding */
    uint32_t width;
    uint32_t height;
    uint32_t byte_count;
    float range;
    const uint8_t *bytes MOTECH_COUNTED_BY(byte_count);
} MoTechLightImage;

/**
 * Where one surface lies in the images of a bake.
 * @behavior Names a surface, an image, a rectangle of texels in it and the uv2 layout that the
 * rectangle was baked for. uv2 0 to 1 spans the rectangle.
 * @invariant The rectangle has a texel or more and lies inside the image.
 */
typedef struct MoTechLightBinding {
    uint32_t room;
    uint32_t surface;
    uint32_t image;
    uint32_t x, y, width, height;
    uint64_t layout; /* motech_light_surface_layout of the surface */
} MoTechLightBinding;

/**
 * The baked light of a level.
 * @behavior Borrows the images and the bindings. light_signature is
 * motech_light_scene_light_signature of the scene that was baked.
 * @invariant The bindings are in strictly rising order of room, then surface.
 */
typedef struct MoTechLightBake {
    const MoTechLightImage *images MOTECH_COUNTED_BY(image_count);
    const MoTechLightBinding *bindings MOTECH_COUNTED_BY(binding_count);
    uint32_t image_count;
    uint32_t binding_count;
    uint64_t light_signature;
} MoTechLightBake;

/**
 * The two forms of a file.
 * @behavior BINARY is little endian and starts with a magic of 4 bytes and the version. JSON holds
 * the same fields in one fixed order and names the version in its "format" member.
 * @invariant A reader reads the form that it is told and never guesses.
 */
typedef enum MoTechLightFileFormat : uint32_t {
    MOTECH_LIGHT_FILE_BINARY = 0,
    MOTECH_LIGHT_FILE_JSON
} MoTechLightFileFormat;

/**
 * The size of an image.
 * @behavior Returns the byte count of an image of this encoding and size, or 0 for an unknown
 * encoding, a side of 0 or past the limit, or a BC6H side that is no multiple of 4.
 * @invariant The result fits in 32 bits.
 */
[[nodiscard]] uint32_t motech_light_image_bytes(uint32_t encoding, uint32_t width, uint32_t height);
/**
 * Checks a light scene.
 * @behavior Returns true when every rule of the scene, its surfaces and its lights holds.
 * @invariant The scene is not changed.
 */
[[nodiscard]] bool motech_light_scene_valid(MOTECH_NULLABLE(const MoTechLightScene *) scene);
/**
 * Checks a light bake.
 * @behavior Returns true when every rule of the bake, its images and its bindings holds.
 * @invariant The bake is not changed.
 */
[[nodiscard]] bool motech_light_bake_valid(MOTECH_NULLABLE(const MoTechLightBake *) bake);
/**
 * The digest of the uv2 layout of a surface.
 * @behavior Returns the 64 bit FNV-1a of the counts, the indices and the uv2 bits, so a bake made
 * for another unwrap is told apart. Positions and normals are left out.
 * @invariant Equal layouts give equal digests on every machine.
 */
[[nodiscard]] uint64_t motech_light_surface_layout(const MoTechLightSurface *surface);
/**
 * The signature of the baked lights of a scene.
 * @behavior Returns the 64 bit FNV-1a of the count and of every member of the lights that
 * motech_light_scene_baked_lights lists, in the order of the scene. Live lights are left out, since
 * no bake holds them.
 * @invariant The scene must be valid. Equal baked lights give equal signatures on every machine.
 */
[[nodiscard]] uint64_t motech_light_scene_light_signature(const MoTechLightScene *scene);
/**
 * Checks that a bake belongs to a scene.
 * @behavior Returns MOTECH_OK when the bake has the light signature of the scene, every binding
 * names a surface of the scene with the same layout and every surface without MOTECH_SURFACE_UNLIT
 * has a binding. Returns MOTECH_ERR_NOT_FOUND for a binding without a surface or a lit surface
 * without a binding, MOTECH_ERR_FORMAT for another light signature or layout and
 * MOTECH_ERR_INVALID for a scene or bake that is not valid.
 * @invariant Neither is changed.
 */
[[nodiscard]] int motech_light_bake_binds(const MoTechLightBake *bake,
                                          const MoTechLightScene *scene);
/**
 * Finds the binding of a surface.
 * @behavior Returns the binding of the room and surface ids, or nullptr.
 * @invariant The bake must be valid, since the search relies on the order of its bindings.
 */
[[nodiscard]] MOTECH_NULLABLE(const MoTechLightBinding *)
    motech_light_bake_find(const MoTechLightBake *bake MOTECH_BORROWED, uint32_t room,
                           uint32_t surface);
/**
 * Turns uv2 of a surface into a coordinate of its image.
 * @behavior Writes 0 to 1 coordinates of the image for uv2 inside the rectangle of the binding.
 * @invariant Returns false and writes nothing for a binding that does not fit its image.
 */
[[nodiscard]] bool motech_light_binding_uv(const MoTechLightBinding *binding,
                                           const MoTechLightImage *image, const float uv2[2],
                                           float out[2]);

/**
 * A list of lights that a call fills.
 * @behavior lights takes up to capacity lights and count says how many were written.
 * @invariant A refused call writes neither lights nor count.
 */
typedef struct MoTechLightList {
    MoTechLight *lights MOTECH_COUNTED_BY(capacity);
    uint32_t capacity;
    uint32_t count;
} MoTechLightList;

/**
 * The lights that a baker bakes.
 * @behavior Lists the lights of group 0 that are neither disabled nor effect lights. Returns
 * MOTECH_ERR_FULL when the list is too small and MOTECH_ERR_INVALID for a broken argument.
 * @invariant The order of the scene is kept.
 */
[[nodiscard]] int motech_light_scene_baked_lights(const MoTechLightScene *scene,
                                                  MoTechLightList *out);
/**
 * The lights that a backend lights live.
 * @behavior Lists nothing for AUTHENTIC, every light for TRACED, and for BAKED the lights of every
 * group but 0 and the effect lights, since no bake holds them. Fails as
 * motech_light_scene_baked_lights does, and for an unknown backend with MOTECH_ERR_INVALID.
 * @invariant Over BAKED no light is both baked and listed.
 */
[[nodiscard]] int motech_light_scene_live_lights(const MoTechLightScene *scene,
                                                 MoTechLightBackend backend, MoTechLightList *out);
/**
 * The lights of one group.
 * @behavior Lists the lights of the group, so a game can animate them together.
 * @invariant Fails as motech_light_scene_baked_lights does.
 */
[[nodiscard]] int motech_light_scene_group_lights(const MoTechLightScene *scene, uint32_t group,
                                                  MoTechLightList *out);

/**
 * Writes a light scene.
 * @behavior Sets size to the bytes of the file. With out nullptr and capacity 0 nothing else
 * happens. Returns MOTECH_ERR_INVALID for a scene that is not valid or an unknown format and
 * MOTECH_ERR_FULL when the file does not fit capacity or the file limit.
 * @invariant A refused call writes no byte of out. Equal scenes give equal bytes.
 */
[[nodiscard]] int motech_light_scene_write(const MoTechLightScene *scene,
                                           MoTechLightFileFormat format,
                                           MOTECH_NULLABLE(uint8_t *) out, size_t capacity,
                                           size_t *size);
/**
 * Reads a light scene.
 * @behavior Allocates one scene that motech_light_scene_free releases. Returns
 * MOTECH_ERR_VERSION for another version, MOTECH_ERR_FORMAT for bytes that are no valid scene,
 * MOTECH_ERR_NOMEM without memory and MOTECH_ERR_INVALID for a broken argument.
 * @invariant A refused call writes nothing.
 */
[[nodiscard]] int motech_light_scene_read(const uint8_t *data, size_t size,
                                          MoTechLightFileFormat format, MoTechLightScene **out);
/**
 * Releases a scene of motech_light_scene_read.
 * @behavior Frees the scene with its surfaces and lights.
 * @invariant nullptr is ignored.
 */
void motech_light_scene_free(MOTECH_NULLABLE(MoTechLightScene *) scene);
/**
 * Writes a light bake.
 * @behavior Works as motech_light_scene_write does.
 * @invariant A refused call writes no byte of out. Equal bakes give equal bytes.
 */
[[nodiscard]] int motech_light_bake_write(const MoTechLightBake *bake, MoTechLightFileFormat format,
                                          MOTECH_NULLABLE(uint8_t *) out, size_t capacity,
                                          size_t *size);
/**
 * Reads a light bake.
 * @behavior Works as motech_light_scene_read does.
 * @invariant A refused call writes nothing.
 */
[[nodiscard]] int motech_light_bake_read(const uint8_t *data, size_t size,
                                         MoTechLightFileFormat format, MoTechLightBake **out);
/**
 * Releases a bake of motech_light_bake_read.
 * @behavior Frees the bake with its images and bindings.
 * @invariant nullptr is ignored.
 */
void motech_light_bake_free(MOTECH_NULLABLE(MoTechLightBake *) bake);

#endif
