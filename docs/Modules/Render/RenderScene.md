<!-- cakeunbake:generated, do not edit by hand -->

# RenderScene

Source: `src/render/scene.c`

## motech_mat4_identity

```c
MoTechMat4 motech_mat4_identity(void);
```

No docblock yet.

## motech_mat4_translation

```c
MoTechMat4 motech_mat4_translation(MoTechVec3 offset);
```

No docblock yet.

## motech_mat4_scaling

```c
MoTechMat4 motech_mat4_scaling(MoTechVec3 factors);
```

No docblock yet.

## motech_mat4_rotation_y

```c
MoTechMat4 motech_mat4_rotation_y(float radians);
```

No docblock yet.

## motech_mat4_mul

```c
MoTechMat4 motech_mat4_mul(const MoTechMat4 *a, const MoTechMat4 *b);
```

No docblock yet.

## motech_mat4_point

```c
MoTechVec3 motech_mat4_point(const MoTechMat4 *m, MoTechVec3 p);
```

No docblock yet.

## motech_mat4_direction

```c
MoTechVec3 motech_mat4_direction(const MoTechMat4 *m, MoTechVec3 d);
```

No docblock yet.

## clampf

```c
static float clampf(float v, float lo, float hi);
```

No docblock yet.

## maxf

```c
static float maxf(float a, float b);
```

No docblock yet.

## finite3

```c
static bool finite3(MoTechVec3 v);
```

No docblock yet.

## nonneg3

```c
static bool nonneg3(MoTechVec3 v);
```

No docblock yet.

## in_unit

```c
static bool in_unit(float v);
```

No docblock yet.

## motech_material_default

```c
MoTechMaterial motech_material_default(void);
```

No docblock yet.

## motech_material_valid

```c
bool motech_material_valid(const MoTechMaterial *m);
```

No docblock yet.

## motech_attenuation_inverse_square

```c
MoTechAttenuation motech_attenuation_inverse_square(float range);
```

No docblock yet.

## attenuation_valid

```c
static bool attenuation_valid(const MoTechAttenuation *a);
```

No docblock yet.

## area_up

```c
static MoTechVec3 area_up(const MoTechLight *l, MoTechVec3 normal, MoTechVec3 *right);
```

No docblock yet.

## motech_light_valid

```c
bool motech_light_valid(const MoTechLight *l);
```

No docblock yet.

## attenuate

```c
static float attenuate(const MoTechAttenuation *a, float d);
```

No docblock yet.

## motech_light_sample

```c
bool motech_light_sample(const MoTechLight *l, MoTechVec3 point, MoTechLightSample *out);
```

No docblock yet.

## geometry_schlick

```c
static float geometry_schlick(float x, float k);
```

No docblock yet.

## motech_pbr_shade

```c
MoTechVec3 motech_pbr_shade(const MoTechMaterial *m, MoTechVec3 n, MoTechVec3 v, const MoTechLightSample *s);
```

No docblock yet.

## struct SceneTri

```c
struct SceneTri
```

No docblock yet.

## struct MoTechSoftScene

```c
struct MoTechSoftScene
```

No docblock yet.

## mesh_triangles

```c
static size_t mesh_triangles(const MoTechSceneMesh *mesh);
```

No docblock yet.

## mesh_valid

```c
static bool mesh_valid(const MoTechSceneMesh *mesh);
```

No docblock yet.

## ss_set_geometry

```c
static int ss_set_geometry(void *self, const MoTechSceneGeometry *geo);
```

No docblock yet.

## ss_begin_scene

```c
static int ss_begin_scene(void *self, uint32_t width, uint32_t height);
```

No docblock yet.

## ss_set_camera

```c
static int ss_set_camera(void *self, const MoTechSceneCamera *cam);
```

No docblock yet.

## ss_set_environment

```c
static int ss_set_environment(void *self, const MoTechSceneEnvironment *env);
```

No docblock yet.

## ss_submit_light

```c
static int ss_submit_light(void *self, const MoTechLight *light);
```

No docblock yet.

## ss_submit_instance

```c
static int ss_submit_instance(void *self, const MoTechSceneInstance *inst);
```

No docblock yet.

## build_triangles

```c
static int build_triangles(MoTechSoftScene *s, size_t *count_out);
```

No docblock yet.

## shadow_transmittance

```c
static float shadow_transmittance(const SceneTri *tris, size_t count, MoTechVec3 origin, MoTechVec3 dir, float dist);
```

No docblock yet.

## shade_point

```c
static MoTechVec3 shade_point(const MoTechSoftScene *s, size_t tri_count, const MoTechMaterial *mat, MoTechVec3 p, MoTechVec3 n, MoTechVec3 view);
```

No docblock yet.

## struct CamVertex

```c
struct CamVertex
```

No docblock yet.

## struct Projection

```c
struct Projection
```

No docblock yet.

## lerp_vertex

```c
static CamVertex lerp_vertex(const CamVertex *a, const CamVertex *b, float t);
```

No docblock yet.

## struct ScreenPoint

```c
struct ScreenPoint
```

No docblock yet.

## edge_fn

```c
static float edge_fn(ScreenPoint a, ScreenPoint b, float px, float py);
```

No docblock yet.

## attr3

```c
static MoTechVec3 attr3(const CamVertex *v, const float w[3], float z, bool use_normal);
```

No docblock yet.

## draw_clipped

```c
static void draw_clipped(MoTechSoftScene *s, const Projection *pr, size_t tri_count, const SceneTri *tri, const CamVertex v[3], bool flip, MoTechVec3 face);
```

No docblock yet.

## draw_triangle

```c
static void draw_triangle(MoTechSoftScene *s, const Projection *pr, size_t tri_count, const SceneTri *tri);
```

No docblock yet.

## encode

```c
static uint8_t encode(float linear);
```

No docblock yet.

## ss_end_scene

```c
static int ss_end_scene(void *self);
```

No docblock yet.

## ss_readback

```c
static int ss_readback(void *self, uint8_t *out, size_t capacity, uint32_t *width, uint32_t *height);
```

No docblock yet.

## motech_scene_api_complete

```c
bool motech_scene_api_complete(const MoTechSceneApi *a);
```

No docblock yet.

## motech_soft_scene_create

```c
MoTechSoftScene *motech_soft_scene_create(void);
```

No docblock yet.

## motech_soft_scene_destroy

```c
void motech_soft_scene_destroy(MoTechSoftScene *s);
```

No docblock yet.

## motech_soft_scene_api

```c
const MoTechSceneApi *motech_soft_scene_api(const MoTechSoftScene *s);
```

No docblock yet.

## motech_soft_scene_present

```c
int motech_soft_scene_present(const MoTechSoftScene *s, const MoTechRendererApi *renderer);
```

No docblock yet.
