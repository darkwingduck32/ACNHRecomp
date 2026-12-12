#version 450

layout(location = 0) out vec2 clip_xy;

void main() {
    clip_xy = vec2(ivec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2)) * 2.0 - 1.0;
    gl_Position = vec4(clip_xy, 1.0, 1.0);
}
