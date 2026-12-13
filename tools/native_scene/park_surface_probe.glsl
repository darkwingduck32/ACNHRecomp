#ifndef NATIVE_SCENE_PARK_SURFACE_PROBE_GLSL
#define NATIVE_SCENE_PARK_SURFACE_PROBE_GLSL

#include "park_surface_brdf.glsl"

// c1[1].zw, c1[2].xy comprise the shipped angular polynomial and its Pi constant.
float park_probe_acos(float value) {
    const vec4 coefficients = vec4(-0.01872929931, -0.2121143937, 1.570728779, 3.141592741);
    float magnitude = min(abs(value), 1.0);
    float positive = fma(fma(fma(magnitude, coefficients.x, 0.07426100224),
                             magnitude, coefficients.y), magnitude, coefficients.z) * sqrt(1.0 - magnitude);
    float negative = float(value < 0.0);
    return fma(negative, coefficients.w, fma(negative * positive, -2.0, positive));
}

// The atlas sampler repeats U, clamps V, and interpolates between filtered levels.
vec2 park_probe_coordinates(vec3 direction) {
    const float axis_epsilon = 1e-7;
    float horizontal = length(direction.xz);
    float cosine = horizontal > axis_epsilon ? direction.x / horizontal : 0.0;
    float u = park_probe_acos(cosine) * (direction.z > 0.0 ? 0.15915493667 : -0.15915493667);
    return vec2(u, park_probe_acos(direction.y) * 0.31830987334);
}

vec3 park_reflected_probe_direction(vec3 mapped_normal, vec3 to_viewer, float unshifted_world_z, vec3 drum) {
    float ndotv = park_saturate(dot(mapped_normal, to_viewer));
    vec3 direction = fma(vec3(2.0 * ndotv), mapped_normal, -to_viewer);
    float angle = radians((unshifted_world_z + drum.y) * drum.x / 160.0);
    vec2 inverse_drum = vec2(fma(cos(angle), direction.y, sin(angle) * direction.z),
                             fma(cos(angle), direction.z, -sin(angle) * direction.y));
    direction.yz = mix(direction.yz, inverse_drum, drum.z);
    return direction;
}

vec3 park_sample_diffuse_probe(sampler2D atlas, vec3 mapped_normal) {
    vec3 direction = mapped_normal * vec3(1.0, 1.0, -1.0);
    return textureLod(atlas, park_probe_coordinates(direction), 4.0).rgb;
}

vec3 park_sample_specular_probe(sampler2D atlas, vec3 reflection, float lod) {
    return textureLod(atlas, park_probe_coordinates(reflection), lod).rgb;
}

vec3 park_specular_environment(vec3 probe_specular, vec3 fresnel0, float ndotv, float roughness,
                               float light_ndotl, float metalness, float shadow_strength, float ground_rejection,
                               float probe_saturation, float probe_gain, ParkOcclusion ao, vec3 edge_radiance) {
    vec3 probe = mix(vec3(dot(probe_specular, park_archive_luma)), probe_specular, probe_saturation) * probe_gain;
    float angular = fma(abs(light_ndotl), 0.75, 0.5);
    float shadow = shadow_strength * mix(0.7 * angular, 0.85, metalness) * (1.0 - ground_rejection);
    float grazing = pow(1.0 - ndotv, 5.0);
    vec3 fresnel = clamp(fma(vec3(grazing), 1.0 - fresnel0, fresnel0), 0.0, 1.0);
    float k = (roughness * 0.5) * roughness;
    float visibility = 1.0 / fma(ndotv, 1.0 - k, k);
    float projected_visibility = ndotv * visibility;
    return ao.environment_color * (edge_radiance + probe * (1.0 - shadow) * fresnel *
                                   projected_visibility * projected_visibility);
}

vec3 park_probe_edge_radiance(vec3 light_normal, vec3 to_viewer, float ndotv, vec3 direction,
                             vec3 view_axis, vec4 curve, float grazing_mix, vec3 color) {
    if (curve.w == 0.0)
        return vec3(0.0);
    float view = pow(park_saturate(dot(-to_viewer, view_axis)), curve.z);
    float normal = pow(abs(fma(dot(light_normal, -direction), 0.5, 0.5)), curve.y);
    float grazing = 1.0 - ndotv;
    return color * (view * normal * (1.0 - grazing * grazing * grazing_mix) * curve.w);
}

#endif
