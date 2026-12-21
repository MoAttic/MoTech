<!-- cakeunbake:generated, do not edit by hand -->

# UiUi

Source: `src/ui/ui.c`

## clampf

```c
static float clampf(float v, float lo, float hi);
```

No docblock yet.

## nonneg

```c
static float nonneg(float v);
```

No docblock yet.

## motech_ui_nine_slice

```c
void motech_ui_nine_slice(MoTechRect dst, MoTechInsets in, MoTechRect out[9]);
```

No docblock yet.

## motech_ui_safe_rect

```c
MoTechRect motech_ui_safe_rect(float width, float height, float percent);
```

No docblock yet.

## motech_ui_layout_compute

```c
void motech_ui_layout_compute(MoTechUiLayout *layout, float width, float height, float safe_percent, float max_aspect);
```

No docblock yet.

## motech_ui_anchor_rect

```c
MoTechRect motech_ui_anchor_rect(const MoTechUiLayout *layout, MoTechAnchor anchor, float w, float h, float off_x, float off_y);
```

No docblock yet.

## motech_ui_approach

```c
float motech_ui_approach(float current, float target, float rate, double dt);
```

No docblock yet.

## motech_ui_smooth

```c
float motech_ui_smooth(float current, float target, float rate, double dt);
```

No docblock yet.

## motech_ui_transition_start

```c
void motech_ui_transition_start(MoTechUiTransition *t, float from, float to, float duration);
```

No docblock yet.

## motech_ui_transition_advance

```c
void motech_ui_transition_advance(MoTechUiTransition *t, double dt);
```

No docblock yet.

## motech_ui_transition_done

```c
bool motech_ui_transition_done(const MoTechUiTransition *t);
```

No docblock yet.

## motech_ui_transition_value

```c
float motech_ui_transition_value(const MoTechUiTransition *t);
```

No docblock yet.
