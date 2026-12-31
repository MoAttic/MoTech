#version 450
// Places an overlay corner that is given in output pixels from the top left.
layout(location = 0) in vec2 a_at;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_tint;
layout(location = 3) in float a_range;
layout(set = 1, binding = 0, std140) uniform Output {
    vec4 size; // width, height
};
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_tint;
layout(location = 2) flat out float v_range;

void main() {
    v_uv = a_uv;
    v_tint = a_tint;
    v_range = a_range;
    gl_Position = vec4(a_at.x / size.x * 2.0 - 1.0, 1.0 - a_at.y / size.y * 2.0, 0.0, 1.0);
}
