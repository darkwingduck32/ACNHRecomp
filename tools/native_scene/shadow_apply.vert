#version 450

void main() {
    // One triangle covers the viewport with its diagonal beyond the visible area.
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(corner * 4.0 - 1.0, 0.0, 1.0);
}
