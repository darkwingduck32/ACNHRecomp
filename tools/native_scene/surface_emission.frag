#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SURFACE_EMISSION 1
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(set = 2, binding = 0) uniform sampler2D emission_map;
struct EmissionParameters {
    vec4 uv_transform;
    float intensity;
};
layout(set = 3, binding = 0, std430) readonly buffer EmissionMaterials {
    EmissionParameters materials[];
};

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

void main() {
    EmissionParameters emission = materials[material.emission_index];
    vec3 albedo_color = texture(albedo, uv).rgb * instance_color.rgb;
    vec3 surface = display_to_linear(light_surface(albedo_color, light_position));
    vec2 emission_uv = uv * emission.uv_transform.xy + emission.uv_transform.zw;
    vec3 glow = texture(emission_map, emission_uv).rgb * emission.intensity;
    color = vec4(linear_to_display(surface + glow), 1.0);
}
