#version 450

layout(location=0) out vec2 uv;

invariant gl_Position;

void main() {
    const vec2 corners[3] = vec2[](vec2(0.0, 0.0), vec2(0.0, 2.0), vec2(2.0, 0.0));
    uv = corners[gl_VertexIndex];
    gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}
