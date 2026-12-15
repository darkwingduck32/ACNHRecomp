#version 450
#ifdef NATIVE_SCENE_STANDALONE_DRUM
#extension GL_GOOGLE_include_directive : require
#include "drum.glsl"
#endif

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_0;
layout(location = 2) in vec4 model_row_1;
layout(location = 3) in vec4 model_row_2;
layout(location = 4) in vec4 color;
layout(location = 0) flat out vec4 instance_color;
#ifdef NATIVE_SCENE_STANDALONE_DRUM
layout(location = 3) out vec3 light_position;
#endif
#ifdef NATIVE_SCENE_WATER
layout(location = 4) flat out vec3 water_view;
// The position the camera sees: after the Drum bend, in the eye's space.
layout(location = 6) out vec3 view_position;
#endif
#ifdef NATIVE_SCENE_OCEAN_VERTEX
layout(location = 5) in vec3 stored_ocean_uv_coverage;
layout(location = 5) out vec3 ocean_uv_coverage;
#endif

layout(push_constant) uniform Camera {
    vec4 camera_rows[4];
#ifdef NATIVE_SCENE_STANDALONE_DRUM
    vec4 wave;
    vec4 drum;
#endif
} camera;

void main() {
    vec4 local_position = vec4(position, 1.0);
    vec4 world_position = vec4(dot(model_row_0, local_position),
                               dot(model_row_1, local_position),
                               dot(model_row_2, local_position), 1.0);
#ifdef NATIVE_SCENE_STANDALONE_DRUM
    light_position = world_position.xyz;
    world_position.xyz = deform_world(world_position.xyz, camera.wave, camera.drum);
#endif
    gl_Position = vec4(dot(camera.camera_rows[0], world_position),
                       dot(camera.camera_rows[1], world_position),
                       dot(camera.camera_rows[2], world_position),
                       dot(camera.camera_rows[3], world_position));
#ifdef NATIVE_SCENE_WATER
    view_position = world_position.xyz;
    vec3 axis = -camera.camera_rows[3].xyz;
    water_view = dot(axis, axis) > 1e-8 ? normalize(axis) : vec3(0.0, 1.0, 0.0);
#endif
#ifdef NATIVE_SCENE_OCEAN_VERTEX
    ocean_uv_coverage = stored_ocean_uv_coverage;
#endif
    instance_color = color;
}
