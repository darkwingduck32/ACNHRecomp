#version 450
#extension GL_GOOGLE_include_directive : require

#define NATIVE_HOME_PROBE_SHELL 1
#include "room_probe_finish_material.glsl"
#include "../park_surface_probe.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 0, binding = 1) uniform sampler2D normal_texture;
layout(set = 0, binding = 2) uniform sampler2D mix_texture;
layout(set = 0, binding = 3) uniform sampler2D backdrop_last_texture;
layout(set = 0, binding = 4) uniform sampler2D auxiliary_texture;
layout(set = 0, binding = 5) uniform sampler2D prior_room_atlas;
layout(set = 0, binding = 7, std140) uniform HomeProbeShellScene {
    vec4 cube_eye, hemisphere_top, hemisphere_bottom, light_rgb, light_travel, probe_controls;
    vec4 projected_uv_scale;
} scene;

layout(location = 0) in vec2 surface_uv;
layout(location = 1) in vec3 world_position;
layout(location = 2) in vec2 mix_uv;
layout(location = 3) in vec3 surface_tangent;
layout(location = 4) in vec3 surface_bitangent;
layout(location = 5) in vec3 surface_normal;
layout(location = 6) in vec3 pigment;
layout(location = 7) in vec2 ao_uv;
layout(location = 0) out vec4 color;

void main() {
    int profile = int(authored.shell_controls.x);
    if (profile == home_environment) {
        vec4 controls = authored.environment_controls;
        vec3 first = mix(texture(albedo_texture, surface_uv).rgb, texture(normal_texture, surface_uv).rgb, controls.x);
        vec3 second = mix(texture(mix_texture, surface_uv).rgb, texture(backdrop_last_texture, surface_uv).rgb, controls.y);
        color = vec4(mix(first, second, controls.z) * (controls.w * scene.probe_controls.w), 1.0);
        return;
    }
    bool glass = profile == home_window_glass;
    bool graded = profile == home_entrance_ceiling || profile == home_landing || profile == home_stairs;
    vec3 mapped_n = park_tangent_normal(texture(normal_texture, surface_uv).xy, surface_normal,
                                       surface_tangent, surface_bitangent);
    vec3 from_eye = world_position - scene.cube_eye.xyz;
    vec3 incident = from_eye * inversesqrt(max(dot(from_eye, from_eye), 1e-14));
    vec3 to_viewer = -incident;
    float ndotv = park_saturate(dot(mapped_n, to_viewer));
    float alpha = 1.0;
    if (glass) {
        float opacity = texture(auxiliary_texture, surface_uv).r;
        alpha = park_saturate(pow(1.0 - ndotv, authored.shell_controls.y) + opacity);
        if (alpha <= 0.0) discard;
    }

    vec4 surface = texture(mix_texture, mix_uv);
    vec3 albedo = texture(albedo_texture, surface_uv).rgb * pigment;
    float peak = max(albedo.r, max(albedo.g, albedo.b));
    albedo *= peak > 0.0 ? authored.surface_controls.y / peak : 0.0;
    float raw_ao = surface.g;
    if (profile == home_ceiling || profile == home_entrance_ceiling || profile == home_landing)
        raw_ao *= texture(auxiliary_texture, ao_uv).r;
    ParkOcclusion ao = park_occlusion(raw_ao, 0.0, albedo, 0.0, 0.0);
    float roughness = park_roughness(surface.b, authored.surface_controls.x, 0.0, 0.0);
    vec3 fresnel0 = park_fresnel0(albedo, surface.r, authored.floor_base_f0.w, 0.0, 0.0);
    float fresnel_weight = graded ? pigment.r : 1.0;
    vec3 to_light = -scene.light_travel.xyz;
    float ndotl = park_saturate(dot(mapped_n, to_light));
    ParkDirectional direct = ParkDirectional(vec3(0.0), vec3(0.0));
    if (ndotl > 0.0) {
        direct = park_directional(mapped_n, mapped_n, to_viewer, to_light, scene.light_rgb.rgb,
                                  fresnel0, roughness, ao);
        vec3 incoming = scene.light_rgb.rgb * ao.direct_color * (ao.direct_visibility * ndotl);
        direct.diffuse_weight = mix(incoming, direct.diffuse_weight, fresnel_weight);
        direct.specular *= fresnel_weight;
    }
    vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb, fma(mapped_n.y, 0.5, 0.5));
    vec3 probe_diffuse = vec3(0.0);
    vec3 reflected = vec3(0.0);
    vec3 transmission = vec3(0.0);
    if (scene.probe_controls.x != 0.0) {
        vec2 uv_probe = park_probe_coordinates(fma(vec3(2.0 * ndotv), mapped_n, incident));
        probe_diffuse = textureLod(prior_room_atlas, uv_probe, 4.0).rgb;
        vec3 specular = textureLod(prior_room_atlas, uv_probe, 3.0 * roughness).rgb;
        reflected = fresnel_weight * park_specular_environment(specular, fresnel0, ndotv, roughness,
            ndotl, surface.r, 0.0, 1.0, scene.probe_controls.y, scene.probe_controls.z, ao, vec3(0.0));
        if (profile == home_curtain)
            transmission = park_sample_diffuse_probe(prior_room_atlas, mapped_n) * surface.a;
    }
    vec3 ambient = park_diffuse_environment(mapped_n, probe_diffuse, probe_diffuse, hemisphere,
        fresnel_weight * fresnel0, direct.diffuse_weight, ao, scene.probe_controls.y,
        scene.probe_controls.z, 1.0, 0.0);
    vec3 reflection = direct.specular + reflected;
    if (glass) {
        float grazing = authored.shell_controls.z * pow(1.0 - ndotv, authored.shell_controls.w);
        reflection = (reflection + grazing * (ambient + direct.diffuse_weight)) / max(alpha, 1e-4);
    }
    vec3 diffuse = park_diffuse_radiance(direct.diffuse_weight, ambient, albedo, surface.r);
    color = vec4((diffuse + reflection + transmission) * scene.probe_controls.w, alpha);
}
