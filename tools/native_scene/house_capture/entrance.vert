#version 450
#extension GL_GOOGLE_include_directive : require
#include "../vertex_skinning.glsl"
#include "soft_depth_view.glsl"

layout(location = 5) in vec3 texcoord_coverage;
layout(location = 0) out float vertex_red;
layout(location = 1) out float fog_amount;
layout(location = 2) out vec3 eye_ray;
layout(location = 3) out float view_depth;

void main() {
    vec3 world = vertex_world_position(local_vertex_position());
    gl_Position = project_world_position(world);
    vertex_red = texcoord_coverage.x;
    view_depth = gl_Position.w;
    eye_ray = world - depth_view.eye.xyz;
    float fog = clamp(fma(-view_depth * depth_view.dark_fog_plane.z,
                          depth_view.fog_controls.x, depth_view.dark_fog_plane.w), 0.0, 1.0);
    fog_amount = fog * fog * depth_view.dark_fog_color.a;
}
