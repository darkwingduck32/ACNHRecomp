#version 450
#extension GL_GOOGLE_include_directive : require

#include "display_color.glsl"
#include "park_surface_probe.glsl"
#include "scene_tone.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 1, binding = 0) uniform sampler2D normal_texture;
layout(set = 1, binding = 1) uniform sampler2D mix_texture;

layout(set = 2, binding = 0, std140) uniform ParkIndoorSurfaceScene {
    vec4 eye;
    vec4 hemisphere_top;
    vec4 hemisphere_bottom;
    vec4 light_rgb;
    vec4 light_travel;
    // Common[18].z, directional visibility, Common[17].x, and log exposure.
    vec4 room_controls;
    vec4 probe_eye_gain;
    vec4 probe_controls; // Atlas availability and authored saturation.
} scene;
layout(set = 2, binding = 1) uniform sampler2D room_probe_atlas;

layout(push_constant) uniform ParkIndoorSurfacePush {
    layout(offset = 112) float dielectric_f0;
    float roughness_scale;
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_position;
layout(location = 3) in vec3 tangent;
layout(location = 4) in vec3 bitangent;
layout(location = 5) in vec3 normal;
layout(location = 0) out vec4 color;

void main() {
    vec3 albedo = texture(albedo_texture, uv).rgb;
    vec3 surface = texture(mix_texture, uv).rgb;
    vec3 mapped_normal = park_tangent_normal(texture(normal_texture, uv).xy, normal, tangent, bitangent);
    vec3 to_viewer = normalize(scene.eye.xyz - scene.eye.w * world_position);
    vec3 to_light = -scene.light_travel.xyz;
    vec3 fresnel0 = park_fresnel0(albedo, surface.r, material.dielectric_f0, 0.0, 0.0);
    float roughness = park_roughness(surface.b, material.roughness_scale, 0.0, 0.0);
    ParkOcclusion ao = park_occlusion(surface.g, 0.0, albedo, scene.room_controls.x, 0.0);

    // Both stock room programs reserve half of Schlick Fresnel for the primary reflection.
    ParkDirectional primary = park_directional(mapped_normal, mapped_normal, to_viewer, to_light,
                                                scene.light_rgb.rgb, fresnel0, roughness, ao);
    float ndotl = park_saturate(dot(mapped_normal, to_light));
    vec3 incoming = scene.light_rgb.rgb * ao.direct_color * (ao.direct_visibility * ndotl);
    primary.diffuse_weight = 0.5 * (incoming + primary.diffuse_weight);
    primary.specular *= 0.5;

    vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb,
                          fma(mapped_normal.y, 0.5, 0.5));
    vec3 diffuse_probe = vec3(0.0);
    vec3 reflected_probe = vec3(0.0);
    if (scene.probe_controls.x != 0.0) {
        vec3 from_probe = world_position - scene.probe_eye_gain.xyz;
        vec3 offset = length(from_probe) > 1.e-7 ? normalize(from_probe) : vec3(0.0);
        vec3 direction = normalize(offset + sqrt(2.0) * mapped_normal);
        vec2 coordinates = park_probe_coordinates(direction * vec3(1.0, 1.0, -1.0));
        diffuse_probe = textureLod(room_probe_atlas, coordinates, 4.0).rgb;
        float ndotv = park_saturate(dot(mapped_normal, to_viewer));
        reflected_probe = 0.5 * park_specular_environment(textureLod(room_probe_atlas, coordinates, 3.0 * roughness).rgb,
            fresnel0, ndotv, roughness, dot(mapped_normal, to_light), surface.r, 0.0, 1.0,
            scene.probe_controls.y, scene.probe_eye_gain.w, ao, vec3(0.0));
    }
    vec3 ambient = park_diffuse_environment(mapped_normal, diffuse_probe, diffuse_probe, hemisphere,
        0.5 * fresnel0, primary.diffuse_weight, ao, scene.probe_controls.y, scene.probe_eye_gain.w,
        1.0, scene.room_controls.z);

    // Keep the depth term on the directional lobes. Ambient arrives independently of the light's depth test.
    float visibility = park_saturate(scene.room_controls.y);
    vec3 diffuse = park_diffuse_radiance(primary.diffuse_weight * visibility, ambient, albedo, surface.r);
    vec3 radiance = diffuse + primary.specular * visibility + reflected_probe;
    color = vec4(linear_to_display(apply_scene_tone(radiance, scene.room_controls.w, 1.0)), 1.0);
}
