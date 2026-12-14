#version 450
#extension GL_GOOGLE_include_directive : require

#include "../park_surface_probe.glsl"
#include "room_probe_finish_material.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 0, binding = 1) uniform sampler2D normal_texture;
layout(set = 0, binding = 2) uniform sampler2D mix_texture;
layout(set = 0, binding = 3) uniform sampler2D ao_texture;
// Exactly one auxiliary input per admitted material pipeline.
layout(set = 0, binding = 4) uniform sampler2D profile_texture;

layout(set = 0, binding = 7, std140) uniform RoomProbeFinishScene {
    vec4 cube_eye;
    vec4 hemisphere_top;
    vec4 hemisphere_bottom;
    vec4 light_rgb;
    vec4 light_travel;
    vec4 probe_controls; // Valid prior atlas, saturation, atlas gain, cube output gain.
    vec4 projected_uv_scale; // Scale after any render-resolution adjustment.
} scene;
layout(set = 0, binding = 5) uniform sampler2D prior_room_atlas;

layout(location = 0) in vec2 surface_uv;
layout(location = 1) in vec3 world_position;
layout(location = 3) in vec3 surface_tangent;
layout(location = 4) in vec3 surface_bitangent;
layout(location = 5) in vec3 surface_normal;
layout(location = 7) in vec2 ao_uv;
layout(location = 0) out vec4 color;

void main() {
    vec3 from_eye = world_position - scene.cube_eye.xyz;
    vec3 incident = from_eye * inversesqrt(max(dot(from_eye, from_eye), 1e-14));
    vec2 uv = surface_uv;
    float ao_sample = texture(ao_texture, ao_uv).r;
#ifdef NATIVE_HOME_CUBE_FLOOR
    vec4 base = texture(albedo_texture, uv);
    vec3 albedo = mix(authored.floor_base_f0.rgb, base.rgb, base.a);
    vec2 projected = gl_FragCoord.xy * scene.projected_uv_scale.xy;
    vec2 gradation_uv = room_probe_uv(projected, authored.gradation_transform,
                                    authored.gradation_translation_height_scale.xy);
    float gradation_sample = texture(profile_texture, gradation_uv).r;
    albedo *= mix(vec3(1.0), authored.floor_tint_ao_bias.rgb,
                  gradation_sample * (ao_sample + authored.floor_tint_ao_bias.w));
    vec3 mapped_n = park_tangent_normal(texture(normal_texture, uv).xy, surface_normal,
                                        surface_tangent, surface_bitangent);
#else
    // The wall profile authors its depth axis along the stock bitangent.
    float height = texture(profile_texture, uv).r;
    vec2 view_offset = vec2(-dot(incident, normalize(surface_normal)),
                            dot(incident, normalize(surface_tangent)));
    uv += height * view_offset * authored.gradation_translation_height_scale.zw;
    vec3 albedo = texture(albedo_texture, uv).rgb;
    vec3 mapped_n = park_tangent_normal(texture(normal_texture, uv).xy, surface_bitangent,
                                        surface_normal, surface_tangent);
#endif
    float peak = max(albedo.r, max(albedo.g, albedo.b));
    albedo *= peak > 0.0 ? authored.surface_controls.y / peak : 0.0;
    vec3 surface = texture(mix_texture, uv).rgb;
    float roughness = park_roughness(surface.b, authored.surface_controls.x, 0.0, 0.0);
    vec3 fresnel0 = park_fresnel0(albedo, surface.r, authored.floor_base_f0.w, 0.0, 0.0);
    ParkOcclusion ao = park_occlusion(surface.g * ao_sample, 0.0, albedo, 0.0, 0.0);

    vec3 to_viewer = -incident;
    vec3 to_light = -scene.light_travel.xyz;
    float ndotl = park_saturate(dot(mapped_n, to_light));
    float ndotv = park_saturate(dot(mapped_n, to_viewer));
    ParkDirectional direct = ParkDirectional(vec3(0.0), vec3(0.0));
    if (ndotl > 0.0) {
        direct = park_directional(mapped_n, mapped_n, to_viewer, to_light, scene.light_rgb.rgb,
                                  fresnel0, roughness, ao);
        vec3 incoming = scene.light_rgb.rgb * ao.direct_color * (ao.direct_visibility * ndotl);
        direct.diffuse_weight = 0.5 * (incoming + direct.diffuse_weight);
        direct.specular *= 0.5;
    }
    vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb,
                         fma(mapped_n.y, 0.5, 0.5));
    vec3 probe_diffuse = vec3(0.0);
    vec3 probe_reflected = vec3(0.0);
    if (scene.probe_controls.x != 0.0) {
        vec3 reflected = fma(vec3(2.0 * ndotv), mapped_n, incident);
        vec2 uv_probe = park_probe_coordinates(reflected);
        probe_diffuse = textureLod(prior_room_atlas, uv_probe, 4.0).rgb;
        vec3 specular = textureLod(prior_room_atlas, uv_probe, 3.0 * roughness).rgb;
        probe_reflected = 0.5 * park_specular_environment(specular, fresnel0, ndotv, roughness,
            ndotl, surface.r, 0.0, 1.0, scene.probe_controls.y, scene.probe_controls.z, ao, vec3(0.0));
    }
    vec3 ambient = park_diffuse_environment(mapped_n, probe_diffuse, probe_diffuse, hemisphere,
        0.5 * fresnel0, direct.diffuse_weight, ao, scene.probe_controls.y, scene.probe_controls.z, 1.0, 0.0);
    vec3 radiance = park_diffuse_radiance(direct.diffuse_weight, ambient, albedo, surface.r)
                  + direct.specular + probe_reflected;
    color = vec4(radiance * scene.probe_controls.w, 1.0);
}
