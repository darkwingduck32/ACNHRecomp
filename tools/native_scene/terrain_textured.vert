#version 450
#extension GL_GOOGLE_include_directive : require
#include "vertex_skinning.glsl"

layout(location = 4) in vec4 color;
layout(location = 5) in vec3 texcoord_coverage;

layout(location = 0) flat out vec4 instance_color;
layout(location = 1) out vec2 uv;
layout(location = 3) out vec3 light_position;
layout(location = 4) out float vertex_coverage;

void main() {
    vec3 world_position = vertex_world_position(local_vertex_position());
    gl_Position = project_world_position(world_position);
    instance_color = color;
    uv = texcoord_coverage.xy;
    light_position = world_position;
    vertex_coverage = texcoord_coverage.z;
}
