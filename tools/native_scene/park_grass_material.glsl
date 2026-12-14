#ifndef NATIVE_SCENE_PARK_GRASS_MATERIAL_GLSL
#define NATIVE_SCENE_PARK_GRASS_MATERIAL_GLSL

layout(set = 0, binding = 4, std140) uniform ParkGrassMaterial {
    vec4 uv0;
    vec4 uv1;
    vec4 edge;      // Palette exponent, signed-normal bias, rim exponent, rim color exponent.
    vec4 response;  // Dielectric F0, metalness, environment response, indoor AO multiply.
    vec4 specular;  // Rim intensity in X.
} material;

#define NATIVE_SCENE_INDOOR_SET 1
#include "park_indoor_scene.glsl"

#endif
