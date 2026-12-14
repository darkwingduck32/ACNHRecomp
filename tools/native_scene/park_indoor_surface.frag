#version 450
#extension GL_GOOGLE_include_directive : require

#include "display_color.glsl"
#include "park_surface_probe.glsl"
#include "scene_tone.glsl"

#include "room_shade.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 1, binding = 0) uniform sampler2D normal_texture;
layout(set = 1, binding = 1) uniform sampler2D mix_texture;
#ifdef NATIVE_SCENE_INDOOR_SKYLIGHT
layout(set = 3, binding = 0) uniform sampler2D skylight_texture;
layout(location = 6) in vec2 skylight_position;
layout(location = 7) in vec3 skylight_tint;
#endif

#define NATIVE_SCENE_INDOOR_SET 2
#include "park_indoor_scene.glsl"

layout(push_constant) uniform ParkIndoorSurfacePush {
#ifdef NATIVE_SCENE_INDOOR_SKYLIGHT
    layout(offset = 96) vec4 skylight_uv;
#endif
    layout(offset = 112) float dielectric_f0;
    float roughness_scale;
    float environment_intensity;
    uint directional_probe;
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_position;
layout(location = 3) in vec3 tangent;
layout(location = 4) in vec3 bitangent;
layout(location = 5) in vec3 normal;
layout(location = 0) out vec4 color;

void main() {
    bool directional_probe = material.directional_probe != 0u;
    vec3 source_albedo = texture(albedo_texture, uv).rgb;
#ifdef NATIVE_SCENE_INDOOR_SKYLIGHT
    // The stock projector adds its texture to the vertex-weighted base color before the BRDF.
    vec2 projected_uv = fma(skylight_position, material.skylight_uv.xy, material.skylight_uv.zw);
    vec3 skylight = texture(skylight_texture, projected_uv).rgb;
    source_albedo = clamp(fma(source_albedo, skylight_tint, skylight), 0.0, 1.0);
#endif
    vec3 surface = texture(mix_texture, uv).rgb;
    vec3 mapped_normal = park_tangent_normal(texture(normal_texture, uv).xy, normal, tangent, bitangent);
    float feature = directional_probe ? park_feature_amount(scene.grass_controls.w, material.environment_intensity) : 0.0;
    vec3 light_normal = park_light_normal(mapped_normal, normal, feature, scene.feature_targets.x);
    vec3 albedo = park_adjusted_albedo(source_albedo, feature, scene.grass_reflection_controls.z, 0.35);
    vec3 to_viewer = normalize(scene.eye.xyz - scene.eye.w * world_position);
    vec3 to_light = -scene.light_travel.xyz;
    vec3 fresnel0 = park_fresnel0(source_albedo, surface.r, material.dielectric_f0, feature, scene.feature_targets.y);
    float roughness = park_roughness(surface.b, material.roughness_scale, feature, scene.feature_targets.z);
    float world_occlusion = park_world_occlusion(feature, 0.95, scene.feature_targets.w, 0.0);
    ParkOcclusion ao = park_occlusion(surface.g, world_occlusion, albedo, scene.room_controls.x, 0.0);

    ParkDirectional primary = park_directional(mapped_normal, light_normal, to_viewer, to_light,
                                                scene.light_rgb.rgb, fresnel0, roughness, ao);
    // The DummyFloor and DummyWall shaders reserve half the Fresnel response for primary reflection.
    float reflection_weight = directional_probe ? 1.0 : 0.5;
    if (!directional_probe) {
        float ndotl = park_saturate(dot(light_normal, to_light));
        vec3 incoming = scene.light_rgb.rgb * ao.direct_color * (ao.direct_visibility * ndotl);
        primary.diffuse_weight = 0.5 * (incoming + primary.diffuse_weight);
        primary.specular *= 0.5;
    }

    vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb,
                          fma(light_normal.y, 0.5, 0.5));
    vec3 diffuse_probe = vec3(0.0);
    vec3 reflected_probe = vec3(0.0);
    if (scene.probe_controls.x != 0.0) {
        vec3 direction = mapped_normal;
        if (!directional_probe) {
            vec3 from_probe = world_position - scene.probe_eye_gain.xyz;
            vec3 offset = length(from_probe) > 1.e-7 ? normalize(from_probe) : vec3(0.0);
            direction = normalize(offset + sqrt(2.0) * mapped_normal);
        }
        diffuse_probe = park_sample_diffuse_probe(room_probe_atlas, direction);
        vec3 reflection = directional_probe
            ? park_reflected_probe_direction(mapped_normal, to_viewer, world_position.z, vec3(0.0))
            : direction * vec3(1.0, 1.0, -1.0);
        vec3 specular_probe = park_sample_specular_probe(room_probe_atlas, reflection, 3.0 * roughness);
        reflected_probe = reflection_weight * park_specular_environment(specular_probe,
            fresnel0, park_saturate(dot(mapped_normal, to_viewer)), roughness, dot(light_normal, to_light), surface.r, 0.0, 1.0,
            scene.probe_controls.y, scene.probe_eye_gain.w, ao, vec3(0.0));
    }
    vec3 ambient = park_diffuse_environment(light_normal, diffuse_probe, diffuse_probe, hemisphere,
        reflection_weight * fresnel0, primary.diffuse_weight, ao, scene.probe_controls.y, scene.probe_eye_gain.w,
        1.0, scene.room_controls.z);

    // Keep the depth term on the directional lobes. Ambient arrives independently of the light's depth test.
    float projected = park_room_projected_shadow(projected_shade, world_position, scene.shade_rows,
                                                 scene.shade_falloff, scene.shade_controls.xy);
    float visibility = min(park_saturate(scene.room_controls.y), 1.0 - projected);
    vec3 diffuse = park_diffuse_radiance(primary.diffuse_weight * visibility, ambient, albedo, surface.r);
    vec3 radiance = diffuse + primary.specular * visibility + reflected_probe;
    color = vec4(linear_to_display(apply_scene_tone(radiance, scene.room_controls.w, 1.0)), 1.0);
}
