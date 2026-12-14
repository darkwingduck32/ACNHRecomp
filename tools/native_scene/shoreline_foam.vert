#version 450
#extension GL_GOOGLE_include_directive : require
#include "drum.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_0;
layout(location = 2) in vec4 model_row_1;
layout(location = 3) in vec4 model_row_2;
layout(location = 4) in vec4 color;
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 9) in vec3 indirect_uv_blend;
layout(location = 10) in vec4 origin_uv_scale;

layout(location = 0) flat out vec4 instance_color;
layout(location = 1) out vec3 base_uv_coverage;
layout(location = 2) out vec3 indirect_uv_blend_out;
layout(location = 3) out vec4 origin_uv_scale_out;

layout(push_constant) uniform Camera {
    vec4 camera_rows[4];
    vec4 wave;
    vec4 drum;
} camera;

void main() {
    vec4 local_position = vec4(position, 1.0);
    vec4 world_position = vec4(dot(model_row_0, local_position),
                               dot(model_row_1, local_position),
                               dot(model_row_2, local_position), 1.0);
    world_position.xyz = deform_world(world_position.xyz, camera.wave, camera.drum);
    gl_Position = vec4(dot(camera.camera_rows[0], world_position),
                       dot(camera.camera_rows[1], world_position),
                       dot(camera.camera_rows[2], world_position),
                       dot(camera.camera_rows[3], world_position));
    instance_color = color;
    base_uv_coverage = texcoord_coverage;
    indirect_uv_blend_out = indirect_uv_blend;
    origin_uv_scale_out = origin_uv_scale;
}
