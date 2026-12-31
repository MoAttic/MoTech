#version 450
// Covers the viewport with one strip. The scissor picks the pixels.
void main() {
    gl_Position = vec4(float(gl_VertexIndex % 2) * 2.0 - 1.0,
                       float(gl_VertexIndex / 2) * 2.0 - 1.0, 0.0, 1.0);
}
