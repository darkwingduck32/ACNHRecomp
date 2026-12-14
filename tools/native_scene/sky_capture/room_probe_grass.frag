#version 450
#extension GL_GOOGLE_include_directive : require

#include "../display_color.glsl"
#include "room_probe_grass_material.glsl"
#include "../park_surface_probe.glsl"

layout(set = 0, binding = 0) uniform sampler2D normal_texture;
layout(set = 0, binding = 1) uniform sampler2D mix_texture;
layout(set = 0, binding = 2) uniform sampler2D gradation_texture;
layout(set = 0, binding = 3) uniform sampler2D edge_texture;
#ifdef NATIVE_GRASS_ROOM_ATLAS
layout(set = 0, binding = 6) uniform sampler2D probe_texture;
#else
layout(set = 1, binding = 1) uniform sampler2D probe_texture;
#endif
#ifndef NATIVE_GRASS_PROBE_WRITER
layout(set = 1, binding = 2) uniform sampler2D shade_texture;
#ifdef NATIVE_GRASS_SCREEN_AO
layout(set = 1, binding = 3) uniform sampler2D ao_texture;
#endif
#ifdef NATIVE_GRASS_DEPTH_SHADOW
layout(set = 1, binding = 4) uniform sampler2DShadow depth_texture;
#endif
#endif

layout(location = 0) in vec4 grass_uv;
layout(location = 2) in vec3 world_normal;
#ifndef NATIVE_GRASS_PROBE_WRITER
layout(location = 1) in vec3 world_position;
layout(location = 3) in vec3 shade_position;
#ifdef NATIVE_GRASS_DEPTH_SHADOW
layout(location = 4) in vec4 depth_position;
#endif
#endif
layout(location = 5) in vec3 to_eye;
layout(location = 0) out vec4 color;

vec3 direction_or(vec3 vector, vec3 fallback) {
    float square_length = dot(vector, vector);
    return square_length > 1.0e-14 ? vector * inversesqrt(square_length) : fallback;
}

#ifndef NATIVE_GRASS_PROBE_WRITER
float shadow_strength() {
    float shade = 0.0;
    // The homogeneous W test is uniform for the observed parallel projector.
    if (room.shade_strength.x > 0.0 && shade_position.z != 0.0)
        shade = (1.0 - texture(shade_texture, shade_position.xy / shade_position.z).r) * room.shade_strength.x;
#ifdef NATIVE_GRASS_DEPTH_SHADOW
    if (depth_position.w != 0.0) {
        vec3 projected = depth_position.xyz / depth_position.w;
        float lit = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                lit += texture(depth_texture, vec3(projected.xy + vec2(x, y) * room.depth_texel.xy, projected.z));
        shade = max(shade, fma(lit, -0.1111111119389534, 1.0));
    }
#endif
    float radius = length(world_position.xz - room.shade_fade.xy);
    float fade = room.shade_fade.w > 0.0 ? park_saturate(1.0 - (radius - room.shade_fade.z) / room.shade_fade.w)
                                       : float(radius <= room.shade_fade.z);
    return shade * fade * room.shade_strength.y;
}
#endif

vec3 palette_color(float base_weight, float raw_ao, float grazing, vec2 detail, out float edge_red) {
    float season = room.grass_controls.x;
    vec3 painted = texture(gradation_texture, vec2(base_weight, season)).rgb;
    vec3 day = texture(edge_texture, vec2(0.0, season)).rgb;
    vec3 night = texture(edge_texture, vec2(1.0, season)).rgb;
    vec3 edge = mix(day, night, room.grass_controls.y) * pow(grazing, material.edge.x);
    edge_red = edge.r;
    return clamp(clamp(fma(vec3(detail.x), vec3(material.edge.y), painted), 0.0, 1.0) + raw_ao * edge, 0.0, 1.0);
}

ParkOcclusion indoor_occlusion(float raw_ao, float feature, float shade, vec3 albedo) {
    float sampled_loss = 0.0;
#if defined(NATIVE_GRASS_SCREEN_AO) && !defined(NATIVE_GRASS_PROBE_WRITER)
    sampled_loss = 1.0 - textureLod(ao_texture, gl_FragCoord.xy * room.screen_ao.xy, 1.0).r;
#endif
    float feature_loss = park_world_occlusion(feature, 0.95, room.feature_targets.w, 0.0);
    float baked_loss = 1.0 - raw_ao;
    float base_loss = max(baked_loss, park_saturate(feature_loss + sampled_loss));
    float combined_loss = mix(base_loss, feature_loss + max(baked_loss, sampled_loss), material.response.w);
    float ao = 1.0 - park_saturate(combined_loss);
    vec3 pigment = raw_ao * albedo * albedo;
    return ParkOcclusion(mix(pigment, vec3(1.0), raw_ao), mix(pigment, vec3(1.0), ao),
                         (1.0 - shade) * fma(ao - raw_ao, room.reflection_controls.y, 1.0));
}

ParkDirectional grass_directional(vec3 light_n, vec3 viewer, vec3 to_light, vec3 f0, float facing,
                                 float roughness, float leaf_response, ParkOcclusion ao) {
    vec3 half_vector = direction_or(viewer + to_light, viewer);
    float ndotl = dot(light_n, to_light);
    float lit = park_saturate(ndotl);
    float ndoth = park_saturate(dot(light_n, half_vector));
    float specular_grazing = pow(1.0 - park_saturate(dot(half_vector, to_light)), 5.0);
    vec3 fresnel = leaf_response * clamp(mix(f0, vec3(1.0), specular_grazing), 0.0, 1.0);
    float a = roughness * roughness;
    float a2 = a * a;
    float k = 0.5 * a;
    float base = fma(ndoth * ndoth, a2 - 1.0, 1.0);
    float visibility = 0.25 / ((k + facing * (1.0 - k)) * (k + lit * (1.0 - k)));
    float distribution = a2 / (base * base);
    float wrapped = max(0.0, (ndotl + 0.3) * 0.7692307829856873);
    vec3 direct = ao.direct_color * (ao.direct_visibility * room.light_rgb.rgb);
    return ParkDirectional(direct * (wrapped * wrapped * 1.102535843849182) * (1.0 - fresnel),
                           direct * fresnel * (lit * visibility * distribution / park_pi));
}

vec3 room_probe_radiance(vec3 sample_rgb) {
    return mix(vec3(dot(sample_rgb, park_archive_luma)), sample_rgb, room.grass_controls.z) * room.probe_eye_gain.w;
}

void main() {
    // Both normal and detail use derivative filtering through the original authored mip chains.
    vec4 maps = texture(mix_texture, grass_uv.xy);
    float detail_weight = texture(mix_texture, grass_uv.zw).r;
    vec2 detail = texture(normal_texture, grass_uv.zw).rg;
    vec3 geometric_normal = normalize(world_normal);
    vec3 bitangent = direction_or(vec3(0.0, geometric_normal.z, -geometric_normal.y), vec3(0.0, 0.0, -1.0));
    vec3 n = park_tangent_normal(detail, geometric_normal, vec3(1.0, 0.0, 0.0), bitangent);
    vec3 viewer = normalize(to_eye);
    vec3 to_light = -room.light_travel.xyz;
    float facing = park_saturate(dot(n, viewer));
    float grazing = 1.0 - facing;
    float edge_red;
    vec3 source = palette_color(maps.a * detail_weight, maps.g, grazing, detail, edge_red);
    float feature = park_feature_amount(room.grass_controls.w, material.response.z);
    vec3 light_n = park_light_normal(n, geometric_normal, feature, room.feature_targets.x);
    vec3 albedo = park_adjusted_albedo(source, feature, room.reflection_controls.z, 0.35);
    vec3 f0 = park_fresnel0(source, material.response.y, material.response.x, feature, room.feature_targets.y);
    float roughness = park_roughness(maps.b, 0.9, feature, room.feature_targets.z);
    float ao_squared = maps.g * maps.g;
    float leaf_response = fma(edge_red, maps.g * (1.0 - ao_squared), maps.g * ao_squared);

    // The stock cube read White2D for AO, disabled its projector, and compared depth with ALWAYS.
#ifdef NATIVE_GRASS_PROBE_WRITER
    float shade = 0.0;
#else
    float shade = shadow_strength();
#endif
    ParkOcclusion ao = indoor_occlusion(maps.g, feature, shade, albedo);
    ParkDirectional direct = grass_directional(light_n, viewer, to_light, f0, facing, roughness, leaf_response, ao);

#ifdef NATIVE_GRASS_PROBE_WRITER
    // 082720ed56e45344 uses the per-fragment view reflection for both atlas LODs.
    vec2 probe_uv = park_probe_coordinates(fma(vec3(2.0 * facing), n, -viewer));
#else
    // The main program uses one room-relative direction for both atlas LODs.
    vec3 from_probe = direction_or(world_position - room.probe_eye_gain.xyz, vec3(0.0));
    vec3 axis = direction_or(from_probe + light_n * 1.4142135381698608, light_n);
    vec2 probe_uv = park_probe_coordinates(vec3(axis.x, axis.y, -axis.z));
#endif
    vec3 diffuse_probe = room_probe_radiance(textureLod(probe_texture, probe_uv, 4.0).rgb);
    vec3 specular_probe = room_probe_radiance(textureLod(probe_texture, probe_uv, roughness * 3.0).rgb);

    vec3 hemisphere = mix(room.hemisphere_bottom.rgb, room.hemisphere_top.rgb, fma(light_n.y, 0.5, 0.5));
    float compensating_light = 1.0 + room.reflection_controls.x *
        (1.0 - park_saturate(dot(direct.diffuse_weight, park_archive_luma)));
    vec3 ambient = compensating_light * (diffuse_probe * (park_pi * 0.9523809552) * (1.0 - f0) +
                                          hemisphere * (1.0 - leaf_response * f0));
    vec3 diffuse = park_diffuse_radiance(direct.diffuse_weight, ambient * ao.environment_color, albedo, material.response.y);

    float k = roughness * roughness * 0.5;
    float projected_visibility = facing / fma(facing, 1.0 - k, k);
    vec3 probe_fresnel = clamp(mix(f0, vec3(1.0), pow(grazing, 5.0)), 0.0, 1.0);
    vec3 probe_sheen = specular_probe * probe_fresnel * (projected_visibility * projected_visibility);
    // The greenhouse's observed User0[55].x = 1 cancels the probe ground override,
    // directional view-plane rim, and projected dimming of the specular atlas.
    float rim_weight = pow(grazing, material.edge.z) * dot(ambient, park_archive_luma) * material.specular.x;
    vec3 rim_color = mix(albedo, vec3(1.0), pow(grazing, material.edge.w));
    vec3 environment_specular = ao.environment_color * leaf_response * (probe_sheen + rim_color * ambient * rim_weight);
    vec3 radiance = diffuse + direct.specular + environment_specular;
#if defined(NATIVE_GRASS_LINEAR_TARGET) || defined(NATIVE_GRASS_PROBE_WRITER)
    color = vec4(radiance, 1.0);
#else
    color = vec4(linear_to_display(radiance), 1.0);
#endif
}
