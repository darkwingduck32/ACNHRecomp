#ifndef NATIVE_SCENE_VERTEX_GLSL
#define NATIVE_SCENE_VERTEX_GLSL

#include "terrain_material/terrain_transform.glsl"
#ifdef NATIVE_SCENE_STANDALONE_DRUM
#include "drum.glsl"
#endif

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_0;
layout(location = 2) in vec4 model_row_1;
layout(location = 3) in vec4 model_row_2;

// The standalone renderer sends deformation after the camera rows.
// The affine terrain probe sends only the first 64 bytes.
layout(push_constant) uniform Camera {
    vec4 camera_rows[4];
#ifdef NATIVE_SCENE_STANDALONE_DRUM
    vec4 wave;
    vec4 drum;
#endif
} camera;

vec3 vertex_world_position(vec4 local_position) {
    return transform_affine_position(model_row_0, model_row_1, model_row_2, local_position);
}

vec4 project_world_position(vec3 world_position) {
#ifdef NATIVE_SCENE_STANDALONE_DRUM
    world_position = deform_world(world_position, camera.wave, camera.drum);
#endif
    return transform_clip_position(camera.camera_rows, world_position);
}

#endif
