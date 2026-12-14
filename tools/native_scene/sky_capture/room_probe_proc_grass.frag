#version 450
#extension GL_GOOGLE_include_directive : require

#include "../park_surface_probe.glsl"
#include "room_probe_proc_grass.glsl"

layout(set = 0, binding = 0) uniform sampler2D normal_texture;
layout(set = 0, binding = 1) uniform sampler2D gradation_texture;
layout(set = 0, binding = 2) uniform sampler2D edge_texture;
layout(set = 0, binding = 6) uniform sampler2D prior_probe;

layout(location = 0) in vec2 normal_uv;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 to_eye;
layout(location = 0) out vec4 color;

void main() {
    vec2 detail = texture(normal_texture, normal_uv).rg;
    vec3 geom = normalize(world_normal);
    vec3 mapped = park_tangent_normal(detail, geom, vec3(1.0, 0.0, 0.0), vec3(0.0, geom.z, -geom.y));
    vec3 viewer = normalize(to_eye);
    float facing = park_saturate(dot(mapped, viewer));
    float feature = park_feature_amount(room.probe_controls.w, material.palette.w);
    vec3 light_normal = park_light_normal(mapped, geom, feature, room.diffuse_controls.x);
    float roughness = park_roughness(material.surface.x, 0.9, feature, room.diffuse_controls.z);
    float metalness = material.surface.z;

    float row = material.palette.x;
    vec3 edge = mix(texture(edge_texture, vec2(0.0, row)).rgb,
                    texture(edge_texture, vec2(1.0, room.season_edge.x)).rgb, room.season_edge.y);
    vec3 pigment = fma(edge, vec3(pow(1.0 - facing, material.palette.y)),
                      fma(vec3(detail.x), vec3(material.palette.z), texture(gradation_texture, vec2(0.0, row)).rgb));
    vec3 albedo = park_adjusted_albedo(pigment, feature, room.response_controls.x, 0.35);
    vec3 fresnel0 = park_fresnel0(pigment, metalness, material.surface.y, feature, room.diffuse_controls.y);
    // This room pass has a black ground texture, neutral comparison/projector, and dark local radiance.
    float world_occlusion = park_world_occlusion(feature, 0.95, room.diffuse_controls.w, 0.0);
    ParkOcclusion ao = park_occlusion(material.surface.w, world_occlusion, albedo, room.response_controls.y, 0.0);

    vec3 to_light = -room.light_travel.xyz;
    ParkDirectional direct = park_directional(mapped, light_normal, viewer, to_light, room.direct_radiance.rgb,
                                              fresnel0, roughness, ao);
    // Procedural grass uses a wrapped diffuse lobe. Its specular lobe uses the shared Park BRDF.
    float wrap = max(0.0, (dot(light_normal, to_light) + 0.3) * 0.769230782985687255859375);
    vec3 half_direction = normalize(viewer + to_light);
    vec3 light_fresnel = clamp(mix(fresnel0, vec3(1.0), pow(1.0 - park_saturate(dot(half_direction, to_light)), 5.0)),
                               0.0, 1.0);
    vec3 wrapped_diffuse = room.direct_radiance.rgb * ao.direct_color * ao.direct_visibility *
                           (1.0 - light_fresnel) * (wrap * wrap * 1.10253584384918212890625);

    vec3 diffuse_probe = park_sample_diffuse_probe(prior_probe, mapped);
    vec3 hemisphere = mix(room.hemi_lower.rgb, room.hemi_upper.rgb, fma(light_normal.y, 0.5, 0.5));
    vec3 ambient_diffuse = park_diffuse_environment(light_normal, diffuse_probe, vec3(0.0), hemisphere,
        fresnel0, wrapped_diffuse, ao, room.probe_controls.y, room.probe_controls.x, 1.0, 0.0);
    vec3 reflected = fma(vec3(2.0 * facing), mapped, -viewer);
    vec3 specular_probe = park_sample_specular_probe(prior_probe, reflected, roughness * 3.0);
    vec3 ambient_specular = park_specular_environment(specular_probe, fresnel0, facing, roughness,
        0.0, metalness, 0.0, 1.0, room.probe_controls.y, room.probe_controls.x, ao, vec3(0.0));
    vec3 diffuse = park_diffuse_radiance(wrapped_diffuse, ambient_diffuse, albedo, metalness);
    color = vec4((diffuse + direct.specular + ambient_specular) * room.probe_controls.z, 1.0);
}
