#version 450
/* A level floor of 2000 by 1125 units that fills the picture, one layer a draw, each nearer than the one before. */
layout(set = 1, binding = 0, std140) uniform Draw {
    vec4 layer; /* x the depth, y how often the image repeats */
} draw;
layout(location = 0) out vec4 vertex_color;
layout(location = 1) out vec2 vertex_uv;
layout(location = 2) out vec2 vertex_clip;
layout(location = 3) out float vertex_fog;
layout(location = 4) out vec3 vertex_world;
layout(location = 5) out vec3 vertex_normal;
void main() {
    vec2 at = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(at * 2.0 - 1.0, draw.layer.x, 1.0);
    vertex_color = vec4(at, 1.0, 1.0);
    vertex_uv = at * draw.layer.y;
    vertex_clip = vec2(at.y, 1.0);
    vertex_fog = 0.0;
    vertex_world = vec3((at.x - 0.5) * 2000.0, 0.0, (at.y - 0.5) * 1125.0);
    vertex_normal = vec3(0.0, 1.0, 0.0);
}
