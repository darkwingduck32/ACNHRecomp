#ifndef NATIVE_SCENE_PARK_WEARABLE_EDGE_GLSL
#define NATIVE_SCENE_PARK_WEARABLE_EDGE_GLSL

#include "park_surface_brdf.glsl"

float park_wearable_grazing(float grazing, float width) {
    return width == 0.0 ? 1.0 : pow(grazing, width);
}

float park_wearable_edge_mask(float grazing, float alpha, float width) {
    return park_saturate(park_wearable_grazing(grazing, width) + 2.0 * alpha - 1.0);
}

vec3 park_wearable_diffuse_albedo(vec3 adjusted_albedo, float coordinate, float mask, float brightness) {
    float lo = min(adjusted_albedo.r, min(adjusted_albedo.g, adjusted_albedo.b));
    float hi = max(adjusted_albedo.r, max(adjusted_albedo.g, adjusted_albedo.b));
    float span = hi > lo ? hi - lo : hi > 0.0 ? hi : 1.0;
    vec3 low = mix(vec3(1.0), adjusted_albedo, park_saturate(2.0 * coordinate));
    vec3 high = mix(adjusted_albedo, (adjusted_albedo - lo) / span, park_saturate(2.0 * coordinate - 1.0));
    return clamp(adjusted_albedo + mask * brightness * mix(low, high, coordinate), 0.0, 1.0);
}

float park_wearable_screen_facing(vec3 light_normal, vec3 to_light, vec3 view_axis) {
    vec3 projected_normal = light_normal - dot(light_normal, view_axis) * view_axis;
    vec3 projected_light = to_light - dot(to_light, view_axis) * view_axis;
    float length_squared = dot(projected_normal, projected_normal) * dot(projected_light, projected_light);
    return park_saturate(dot(projected_normal, projected_light) * inversesqrt(max(length_squared, 1e-20)));
}

vec3 park_wearable_edge_specular(vec3 environment_diffuse, vec3 diffuse_albedo, float direct_edge_luma,
                                float mask, float grazing, float width, float intensity) {
    float edge_light = dot(environment_diffuse, park_archive_luma) + direct_edge_luma;
    vec3 tint = mix(diffuse_albedo, vec3(1.0), park_wearable_grazing(grazing, width));
    return environment_diffuse * (mask * intensity * edge_light) * tint;
}

#endif
