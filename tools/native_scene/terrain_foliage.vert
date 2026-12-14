#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_vertex.glsl"

layout(location = 4) in vec4 color;
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 6) in float atlas_v;

layout(location = 0) flat out vec4 instance_color;
layout(location = 1) out vec2 uv;
layout(location = 2) flat out float foliage_v;

void main() {
    vec3 world_position = vertex_world_position(vec4(position, 1.0));
    gl_Position = project_world_position(world_position);
    instance_color = color;
    uv = texcoord_coverage.xy;
    foliage_v = atlas_v;
}
