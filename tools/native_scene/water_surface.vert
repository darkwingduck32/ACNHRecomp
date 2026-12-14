#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_vertex.glsl"

layout(location = 4) in vec4 color;
layout(location = 0) flat out vec4 instance_color;
layout(location = 3) out vec3 light_position;
layout(location = 4) flat out vec3 water_view;

void main() {
    vec3 world_position = vertex_world_position(vec4(position, 1.0));
    gl_Position = project_world_position(world_position);
    instance_color = color;
    light_position = world_position;

    // Perspective cameras carry their view axis in the projective row.
    vec3 view_axis = -camera.camera_rows[3].xyz;
    water_view = dot(view_axis, view_axis) > 1e-8 ? normalize(view_axis) : vec3(0.0, 1.0, 0.0);
}
