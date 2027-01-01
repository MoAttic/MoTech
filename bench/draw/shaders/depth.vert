#version 450
/* A standing body of 1536 triangles, 90 units high, made from the vertex number alone. */
layout(set = 1, binding = 0, std140) uniform Draw {
    mat4 to_clip;
    vec4 place;
} draw;
layout(location = 0) out vec2 vertex_uv;
const ivec2 CORNERS[6] = ivec2[6](ivec2(0, 0), ivec2(1, 0), ivec2(0, 1), ivec2(0, 1), ivec2(1, 0), ivec2(1, 1));
void main() {
    int cell = gl_VertexIndex / 6;
    ivec2 corner = ivec2(cell % 32, cell / 32) + CORNERS[gl_VertexIndex % 6];
    vec2 share = vec2(corner) / vec2(32.0, 24.0);
    float turn = share.x * 6.2831853;
    float wide = sin(share.y * 3.1415927) * (14.0 + 6.0 * sin(share.y * 20.0));
    vec3 at = vec3(cos(turn) * wide, share.y * 90.0, sin(turn) * wide);
    gl_Position = draw.to_clip * vec4(draw.place.xyz + at, 1.0);
    vertex_uv = share;
}
