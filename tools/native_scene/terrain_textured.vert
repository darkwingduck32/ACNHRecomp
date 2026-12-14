#version 450
#ifdef NATIVE_SCENE_STANDALONE_DRUM
#extension GL_GOOGLE_include_directive : require
#include "drum.glsl"
#endif
#ifdef NATIVE_SCENE_PLANT_WIND
#include "plant_wind.glsl"
layout(location = 10) in vec4 plant_pivot_weight;
layout(location = 11) in vec4 plant_wind;
#endif

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_0;
layout(location = 2) in vec4 model_row_1;
layout(location = 3) in vec4 model_row_2;
#if !defined(NATIVE_SCENE_SHADOW) || defined(NATIVE_SCENE_MASK_ALPHA)
layout(location = 4) in vec4 color;
#endif
#if !defined(NATIVE_SCENE_SHADOW) || defined(NATIVE_SCENE_MASK_ALPHA)
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 1) out vec2 uv;
#ifndef NATIVE_SCENE_FOLIAGE
layout(location = 4) out float vertex_coverage;
#endif
#endif
#ifdef NATIVE_SCENE_FOLIAGE
#ifdef NATIVE_SCENE_SKINNING
layout(location = 9) in float atlas_v;
#else
layout(location = 6) in float atlas_v;
#endif
layout(location = 2) flat out float foliage_v;
#endif
#ifdef NATIVE_SCENE_SKINNING
layout(location = 6) in uvec4 skin_joints;
layout(location = 7) in uvec4 skin_weights;
layout(location = 8) in uint first_bone;

struct BoneMatrix {
    vec4 rows[3];
};
#ifndef NATIVE_SCENE_PALETTE_SET
#define NATIVE_SCENE_PALETTE_SET 1
#endif
layout(set = NATIVE_SCENE_PALETTE_SET, binding = 0, std430) readonly buffer BonePalette {
    BoneMatrix matrices[];
} palette;
#endif
#ifndef NATIVE_SCENE_SHADOW
layout(location = 0) flat out vec4 instance_color;
#endif
#if !defined(NATIVE_SCENE_FOLIAGE) && !defined(NATIVE_SCENE_SHADOW)
layout(location = 3) out vec3 light_position;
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
#ifdef NATIVE_SCENE_SKINNING
    vec3 posed = vec3(0.0);
    for (uint i = 0; i < 4; ++i) {
        if (skin_weights[i] == 0u)
            continue;
        BoneMatrix bone = palette.matrices[first_bone + skin_joints[i]];
        vec3 sample_position = vec3(dot(bone.rows[0], local_position),
                                    dot(bone.rows[1], local_position),
                                    dot(bone.rows[2], local_position));
        posed += sample_position * (float(skin_weights[i]) / 255.0);
    }
    local_position.xyz = posed;
#endif
    vec4 world_position = vec4(dot(model_row_0, local_position),
                               dot(model_row_1, local_position),
                               dot(model_row_2, local_position), 1.0);
#ifdef NATIVE_SCENE_PLANT_WIND
    world_position.xyz = bend_field_plant(world_position.xyz, plant_pivot_weight,
                                          model_row_0, model_row_1, model_row_2, plant_wind);
#endif
#if !defined(NATIVE_SCENE_FOLIAGE) && !defined(NATIVE_SCENE_SHADOW)
    light_position = world_position.xyz;
#endif
#ifdef NATIVE_SCENE_STANDALONE_DRUM
    world_position.xyz = deform_world(world_position.xyz, camera.wave, camera.drum);
#endif
    gl_Position = vec4(dot(camera.camera_rows[0], world_position),
                       dot(camera.camera_rows[1], world_position),
                       dot(camera.camera_rows[2], world_position),
                       dot(camera.camera_rows[3], world_position));
#ifndef NATIVE_SCENE_SHADOW
    instance_color = color;
#endif
#if !defined(NATIVE_SCENE_SHADOW) || defined(NATIVE_SCENE_MASK_ALPHA)
#ifdef NATIVE_SCENE_SHADOW
    uv = texcoord_coverage.xy * color.xy + color.zw;
#else
    uv = texcoord_coverage.xy;
#endif
#ifndef NATIVE_SCENE_FOLIAGE
    vertex_coverage = texcoord_coverage.z;
#endif
#endif
#ifdef NATIVE_SCENE_FOLIAGE
    foliage_v = atlas_v;
#endif
}
