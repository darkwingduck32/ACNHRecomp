#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_INDEXED_SURFACE 1
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(set = 2, binding = 0) uniform sampler2D emission_map;
struct EmissionParameters {
    vec4 uv_transform;
    float intensity;
    float edge_sharpness;
    float edge_intensity;
    float alpha_cutoff;
    vec4 alpha_mask_color;
};
layout(set = 3, binding = 0, std430) readonly buffer EmissionMaterials {
    vec4 eye;
    layout(offset = 48)
    EmissionParameters materials[];
};

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_SURFACE_CUTOUT
layout(set = 2, binding = 1) uniform sampler2D opacity_map;
#endif

#ifdef NATIVE_SCENE_SURFACE_EDGE
layout(set = 2, binding = 1) uniform sampler2D normal_map;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;

float edge_emission(EmissionParameters emission, vec2 surface_uv) {
    // The signed BC5 map reconstructs positive Z.
    vec2 xy = texture(normal_map, surface_uv).xy;
    float z = sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0));
    vec3 mapped = normalize(normalize(tangent) * xy.x + normalize(bitangent) * xy.y + normalize(normal) * z);
    vec3 view = normalize(eye.xyz - eye.w * light_position);
    float grazing = 1.0 - clamp(dot(mapped, view), 0.0, 1.0);
    float curve = emission.edge_sharpness == 0.0 ? 1.0 : pow(grazing, emission.edge_sharpness);
    return 1.0 - clamp(curve, 0.0, emission.edge_intensity);
}
#endif

void main() {
    EmissionParameters emission = materials[material.surface_index];
    vec2 emission_uv = uv * emission.uv_transform.xy + emission.uv_transform.zw;
    vec2 surface_uv = uv;
#if defined(NATIVE_SCENE_SURFACE_EDGE) || defined(NATIVE_SCENE_SURFACE_CUTOUT)
    // These Park programs evaluate one TexCoord0 for their surface and emission maps.
    surface_uv = emission_uv;
#endif
#ifdef NATIVE_SCENE_SURFACE_CUTOUT
    if (texture(opacity_map, surface_uv).r < emission.alpha_cutoff) discard;
#endif
    vec3 albedo_color = texture(albedo, surface_uv).rgb * instance_color.rgb;
    vec3 surface = display_to_linear(light_surface(albedo_color, light_position));
    vec4 emission_sample = texture(emission_map, emission_uv);
    vec3 glow = (emission.alpha_mask_color.w != 0.0 ? emission_sample.a * emission.alpha_mask_color.rgb :
                                                      emission_sample.rgb) * emission.intensity;
#ifdef NATIVE_SCENE_SURFACE_EDGE
    glow *= edge_emission(emission, surface_uv);
#endif
    color = vec4(linear_to_display(surface + glow), 1.0);
}
