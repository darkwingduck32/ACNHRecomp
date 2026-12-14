#version 450

layout(location = 0) in vec4 destination_rect;
layout(location = 1) in vec4 source_rect;
layout(location = 2) in vec4 instance_tint;
layout(location = 0) out vec2 uv;
layout(location = 1) flat out vec4 tint;

void main() {
    // Each instance supplies the bounds for a four-vertex triangle strip.
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    vec2 screen_position = mix(destination_rect.xy, destination_rect.zw, corner);
    gl_Position = vec4(screen_position * 2.0 - 1.0, 0.0, 1.0);

    uv = mix(source_rect.xy, source_rect.zw, corner);
    tint = instance_tint;
}
