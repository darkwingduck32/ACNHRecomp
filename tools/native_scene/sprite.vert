#version 450

layout(location = 0) in vec4 destination;
layout(location = 1) in vec4 source;
layout(location = 2) in vec4 tint;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 color;

void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec2 position = mix(destination.xy, destination.zw, corner);
    gl_Position = vec4(position * 2.0 - 1.0, 0, 1);
    uv = mix(source.xy, source.zw, corner);
    color = tint;
}
