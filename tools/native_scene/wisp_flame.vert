#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_vertex.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(location = 4) in vec4 color;
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 0) flat out vec4 instance_color;
layout(location = 1) out vec2 uv;
layout(location = 3) out vec3 light_position;
layout(location = 4) out float vertex_coverage;

void main() {
    vec3 center = bend_world(vec3(model_row_0.w, model_row_1.w, model_row_2.w), camera.drum);
    vec3 facing = normalize(depth_view.eye.xyz - depth_view.eye.w * center);
    vec3 up = normalize(-camera.camera_rows[1].xyz);
    vec3 right = normalize(cross(up, facing));
    vec3 offset = (position + vec3(0.0, 0.1575, -0.15)) * vec3(model_row_0.x, model_row_1.y, model_row_2.z);
    vec3 world = center + mat3(right, cross(facing, right), facing) * offset;
    gl_Position = transform_clip_position(camera.camera_rows, world);
    // The stock vertex stage biases only the depth projection toward the camera.
    if (depth_view.eye.w != 0.0) {
        vec3 forward = normalize(camera.camera_rows[3].xyz);
        vec4 biased = transform_clip_position(camera.camera_rows, world - 0.5 * forward);
        gl_Position.z = biased.z * gl_Position.w / biased.w;
    }
    instance_color = color;
    uv = texcoord_coverage.xy;
    light_position = world;
    vertex_coverage = texcoord_coverage.z;
}
