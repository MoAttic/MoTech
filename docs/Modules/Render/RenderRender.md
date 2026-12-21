<!-- cakeunbake:generated, do not edit by hand -->

# RenderRender

Source: `src/render/render.c`

## struct MoTechSoftRenderer

```c
struct MoTechSoftRenderer
```

No docblock yet.

## motech_renderer_api_complete

```c
bool motech_renderer_api_complete(const MoTechRendererApi *a);
```

No docblock yet.

## motech_render_hash

```c
uint64_t motech_render_hash(const uint8_t *rgba, size_t size);
```

No docblock yet.

## mul255

```c
static uint32_t mul255(uint32_t a, uint32_t b);
```

No docblock yet.

## clampf

```c
static float clampf(float v, float lo, float hi);
```

No docblock yet.

## blend

```c
static void blend(uint8_t *dst, uint8_t r, uint8_t g, uint8_t b, uint32_t a);
```

No docblock yet.

## struct Clip

```c
struct Clip
```

No docblock yet.

## clip_of

```c
static Clip clip_of(const MoTechSoftRenderer *r);
```

No docblock yet.

## to_screen_x

```c
static float to_screen_x(const MoTechSoftRenderer *r, float wx);
```

No docblock yet.

## to_screen_y

```c
static float to_screen_y(const MoTechSoftRenderer *r, float wy);
```

No docblock yet.

## image_valid

```c
static bool image_valid(const MoTechImage *img);
```

No docblock yet.

## need_frame

```c
static int need_frame(const MoTechSoftRenderer *r);
```

No docblock yet.

## sr_begin_frame

```c
static int sr_begin_frame(void *self, uint32_t width, uint32_t height);
```

No docblock yet.

## sr_clear

```c
static int sr_clear(void *self, MoTechColor c);
```

No docblock yet.

## sr_set_viewport

```c
static int sr_set_viewport(void *self, MoTechViewport v);
```

No docblock yet.

## sr_set_camera

```c
static int sr_set_camera(void *self, const MoTechCamera *cam);
```

No docblock yet.

## sr_draw_quad

```c
static int sr_draw_quad(void *self, const MoTechQuad *q);
```

No docblock yet.

## sr_draw_9slice

```c
static int sr_draw_9slice(void *self, const MoTech9Slice *s);
```

No docblock yet.

## struct FixPoint

```c
struct FixPoint
```

No docblock yet.

## to_fix

```c
static FixPoint to_fix(const MoTechSoftRenderer *r, const MoTechVertex *v);
```

No docblock yet.

## fix_floor

```c
static int64_t fix_floor(int64_t v);
```

No docblock yet.

## edge

```c
static int64_t edge(FixPoint a, FixPoint b, int64_t px, int64_t py);
```

No docblock yet.

## top_left

```c
static bool top_left(FixPoint a, FixPoint b);
```

No docblock yet.

## inside

```c
static bool inside(int64_t e, bool tl);
```

No docblock yet.

## fill_triangle

```c
static void fill_triangle(MoTechSoftRenderer *r, FixPoint a, FixPoint b, FixPoint c, MoTechColor col);
```

No docblock yet.

## sr_draw_mesh

```c
static int sr_draw_mesh(void *self, const MoTechMesh *m);
```

No docblock yet.

## sr_end_frame

```c
static int sr_end_frame(void *self);
```

No docblock yet.

## sr_readback

```c
static int sr_readback(void *self, uint8_t *out, size_t capacity, uint32_t *width, uint32_t *height);
```

No docblock yet.

## motech_soft_renderer_create

```c
MoTechSoftRenderer *motech_soft_renderer_create(void);
```

No docblock yet.

## motech_soft_renderer_destroy

```c
void motech_soft_renderer_destroy(MoTechSoftRenderer *r);
```

No docblock yet.

## motech_soft_renderer_api

```c
const MoTechRendererApi *motech_soft_renderer_api(const MoTechSoftRenderer *r);
```

No docblock yet.
