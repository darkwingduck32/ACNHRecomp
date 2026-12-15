#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SOFT_DEPTH 1
#include "outdoor_lighting.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(input_attachment_index = 0, set = 2, binding = 0) uniform subpassInput scene_depth;
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_HOUSE_ENTRANCE
layout(location = 0) in float vertex_red;
layout(location = 1) in float fog_amount;
layout(location = 2) in vec3 eye_ray;
layout(location = 3) in float view_depth;
#else
#include "furnishing_particle_lighting.glsl"
layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in float vertex_coverage;

#ifdef NATIVE_SCENE_MAPPED_PARTICLE
#include "drum.glsl"
layout(set = 3, binding = 0) uniform sampler2D secondary_map;
layout(set = 3, binding = 1) uniform sampler2D mask_map;

struct ParticleMaterialParameters {
    vec4 primary_uv;
    vec4 secondary_uv;
    vec4 mask_uv;
    vec4 opacity;
    vec4 texture_mix;
};

layout(set = 2, binding = 2, std430) readonly buffer ParticleMaterialBuffer {
    ParticleMaterialParameters materials[];
} particles;

vec2 particle_uv(vec4 transform) { return uv * transform.xy + transform.zw; }

bool leaf_particle_mode() { return material.color_mode == 30u || material.color_mode == 34u; }
bool swimming_splash_mode() { return material.color_mode == 39u || material.color_mode == 40u; }
bool lit_field_sprite() { return material.color_mode >= 41u && material.color_mode <= 44u; }
bool mapped_field_burst() { return material.color_mode == 50u; }
bool normal_mapped_particle() { return material.color_mode == 45u || material.color_mode == 46u || mapped_field_burst(); }
bool shovel_refill_contact_mode() { return material.color_mode == 47u; }
bool fire_ignition_mode() { return material.color_mode == 48u; }
bool watering_damp_mode() { return material.color_mode == 49u; }

vec3 damp_world_position(vec2 clip_xy, float depth) {
    vec4 clip = vec4(clip_xy, depth, 1.0);
    return vec3(dot(depth_view.clip_to_world_rows[0], clip), dot(depth_view.clip_to_world_rows[1], clip),
                dot(depth_view.clip_to_world_rows[2], clip)) / dot(depth_view.clip_to_world_w, clip);
}

vec4 watering_damp_surface(ParticleMaterialParameters p) {
    float depth = subpassLoad(scene_depth).r;
    if (depth >= 1.0 || depth_view.valid == 0u || p.primary_uv.w <= 0.0) return vec4(0.0);
    vec2 clip_xy = gl_FragCoord.xy * depth_view.inverse_extent * 2.0 - 1.0;
    vec3 receiver = damp_world_position(clip_xy, depth);
    vec3 front = damp_world_position(clip_xy, gl_FragCoord.z);
    vec3 center = bend_world(p.primary_uv.xyz, depth_view.drum);
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * front);
    float from_front = dot(front - receiver, sight);
    float from_back = from_front - 2.0 * dot(front - center, sight);
    float intersection = clamp(from_front, 0.0, 1.0) - clamp(from_back, 0.0, 1.0);
    float distance = 2.0 * length(receiver - center) / p.primary_uv.w;
    float radial = clamp((1.0 + p.opacity.y - smoothstep(0.0, 1.0, distance)) * p.opacity.x, 0.0, 1.0);
    return vec4(vec3(0.0), radial * intersection * instance_color.a * p.opacity.w);
}

vec4 ignition_silhouette(vec2 coords) {
    float lod = floor(textureQueryLod(albedo, coords).x * 256.0) / 256.0;
    return textureLod(albedo, coords, clamp(lod, 0.0, 2.0));
}

vec4 fire_ignition_surface(ParticleMaterialParameters p) {
    vec2 primary = particle_uv(p.primary_uv);
    vec2 distortion = texture(secondary_map, particle_uv(p.secondary_uv)).rg * p.texture_mix.y;
    vec2 displaced = primary + distortion * ignition_silhouette(primary).b;
    vec4 shape = ignition_silhouette(displaced);
    float mask = ignition_silhouette((primary + distortion + vec2(0.0, p.mask_uv.z)) * p.mask_uv.xy).g;
    float erosion = ignition_silhouette(displaced + vec2(0.0, p.mask_uv.w)).g;
    vec2 palette_uv = vec2(shape.r - erosion * p.texture_mix.w, p.texture_mix.x);
    vec3 radiance = texture(mask_map, palette_uv).rgb * instance_color.r;
    float opacity = shape.a * clamp(mask + p.opacity.y, 0.0, 1.0) * p.opacity.z;
    return vec4(radiance, opacity);
}

vec3 particle_tangent_normal(vec2 coordinates, vec2 tangent_normal) {
    vec2 uv_dx = dFdx(coordinates), uv_dy = dFdy(coordinates);
    vec3 position_dx = dFdx(light_position), position_dy = dFdy(light_position);
    vec3 normal = normalize(cross(position_dy, position_dx));
    float orientation = sign(uv_dx.x * uv_dy.y - uv_dx.y * uv_dy.x);
    if (orientation != 0.0) {
        vec3 tangent = normalize((position_dx * uv_dy.y - position_dy * uv_dx.y) * orientation);
        vec3 bitangent = normalize((position_dy * uv_dx.x - position_dx * uv_dy.x) * orientation);
        float z = sqrt(max(0.0, 1.0 - dot(tangent_normal, tangent_normal)));
        normal = normalize(mat3(tangent, bitangent, normal) * vec3(tangent_normal, z));
    }
    return normal;
}

vec4 leaf_particle_surface(ParticleMaterialParameters p) {
    vec2 leaf_uv = particle_uv(p.primary_uv);
    vec4 pigment = texture(albedo, leaf_uv);
    bool paletted = material.color_mode == 34u;
    vec2 tangent_normal = texture(secondary_map, paletted ? particle_uv(p.secondary_uv) : leaf_uv).xy;
    vec3 normal = particle_tangent_normal(leaf_uv, tangent_normal);
    vec3 base_color = paletted ? texture(mask_map, vec2(pigment.r + p.texture_mix.x, p.texture_mix.y)).rgb : pigment.rgb;
    vec3 rgb = base_color * instance_color.rgb * world_irradiance(normal) * particle_light_scale();
    float alpha = clamp(pigment.a * p.opacity.z, 0.0, 1.0) * p.opacity.w;
    return vec4(rgb, alpha);
}

vec4 normal_mapped_surface(ParticleMaterialParameters p) {
    vec4 shape = texture(albedo, particle_uv(p.primary_uv));
    vec2 normal_uv = particle_uv(p.secondary_uv);
    vec3 normal = particle_tangent_normal(mapped_field_burst() ? uv : normal_uv, texture(secondary_map, normal_uv).xy);
    bool paletted = material.color_mode == 46u;
    vec3 color = paletted ? texture(mask_map, vec2(shape.r + p.texture_mix.x, p.texture_mix.y)).rgb * instance_color.rgb :
                           mix(p.texture_mix.rgb, instance_color.rgb, shape.rgb);
    vec3 light = material.lights.w == 0u ? vec3(1.0) : world_irradiance(normal) * particle_light_scale();
    float alpha = clamp((paletted || mapped_field_burst() ? shape.a : 1.0) * p.opacity.z, 0.0, 1.0) * p.opacity.w;
    return vec4(color * light, alpha);
}

vec4 swimming_splash_surface(ParticleMaterialParameters p) {
    bool detailed = material.color_mode == 39u;
    vec4 intensity = texture(albedo, particle_uv(p.primary_uv));
    vec3 dx = dFdx(light_position), dy = dFdy(light_position);
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
    vec3 normal = normalize(cross(dy, dx));
    if (dot(normal, sight) < 0.0) normal = -normal;
    vec3 specular = vec3(0.0);
    if (detailed) {
        vec2 normal_uv = particle_uv(p.secondary_uv);
        vec2 dU = dFdx(normal_uv), dV = dFdy(normal_uv);
        float orientation = sign(dU.x * dV.y - dU.y * dV.x);
        if (orientation != 0.0) {
            vec3 tangent = normalize((dx * dV.y - dy * dU.y) * orientation);
            vec3 bitangent = normalize((dy * dU.x - dx * dV.x) * orientation);
            vec2 bump = texture(secondary_map, normal_uv).xy;
            float z = sqrt(max(0.0, 1.0 - dot(bump, bump)));
            normal = normalize(mat3(tangent, bitangent, normal) * vec3(bump, z));
        }
        vec3 up = abs(sight.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
        vec3 right = normalize(cross(up, sight));
        vec2 sphere_uv = 0.5 + 0.5 * vec2(dot(normal, right), -dot(normal, cross(sight, right)));
        specular = texture(mask_map, clamp(sphere_uv, 0.0, 1.0)).rgb;
    }
    vec3 weight = detailed ? 1.0 - intensity.rgb * intensity.rgb : intensity.rgb;
    vec3 dye = mix(p.texture_mix.rgb, instance_color.rgb, weight);
    // The stock splash sheet and foam programs floor the sun incidence at the effect
    // lighting minimum (0.8), so sheets turned from the sun still read as bright foam.
    vec3 light = material.lights.w == 0u ? vec3(1.0) : effect_irradiance(normal) * particle_light_scale();
    float alpha = clamp((intensity.a - p.opacity.y) * p.opacity.z, 0.0, 1.0) * p.opacity.w;
    return vec4(dye * light + specular, alpha);
}

vec4 mapped_particle_surface() {
    ParticleMaterialParameters p = particles.materials[uint(material.effect_control)];
    if (leaf_particle_mode()) return leaf_particle_surface(p);
    if (swimming_splash_mode()) return swimming_splash_surface(p);
    if (normal_mapped_particle()) return normal_mapped_surface(p);
    if (watering_damp_mode()) return watering_damp_surface(p);
    if (fire_ignition_mode()) return fire_ignition_surface(p);
    if (lit_field_sprite() || shovel_refill_contact_mode()) {
        bool burst = material.color_mode == 42u;
        float angle = burst ? p.secondary_uv.x : 0.0;
        float cosine = cos(angle), sine = sin(angle);
        vec2 sprite_uv = burst ? mix(uv, 1.0 - uv, p.secondary_uv.yz) : uv;
        vec2 spun_uv = mat2(cosine, -sine, sine, cosine) * (sprite_uv - 0.5) + 0.5;
        vec4 spray = texture(albedo, spun_uv * p.primary_uv.xy + p.primary_uv.zw);
        vec3 right = normalize(dFdx(light_position));
        vec3 up = normalize(-dFdy(light_position));
        vec3 facing = normalize(cross(right, up));
        bool model = material.color_mode == 43u || material.color_mode == 44u || shovel_refill_contact_mode();
        vec3 normal = model ? facing : normalize(facing + (2.0 * uv.x - 1.0) * right + (1.0 - 2.0 * uv.y) * up);
        vec3 light = material.lights.w == 0u ? vec3(1.0) : world_irradiance(normal) * particle_light_scale();
        if (material.color_mode == 43u) {
            float c = cos(p.mask_uv.x), s = sin(p.mask_uv.x);
            vec2 detail_uv = mix(uv, 1.0 - uv, p.mask_uv.yz);
            detail_uv = mat2(c, s, -s, c) * (detail_uv - 0.5);
            float detail = texture(secondary_map, detail_uv * p.secondary_uv.xy + p.secondary_uv.zw).a;
            float coverage = clamp((spray.a * detail * vertex_coverage - p.opacity.y) * 4.0, 0.0, 1.0);
            vec3 pigment = mix(p.texture_mix.rgb, instance_color.rgb, spray.rgb * spray.rgb);
            return vec4(pigment * light, clamp(coverage * p.opacity.z, 0.0, 1.0) * p.opacity.w);
        }
        if (material.color_mode == 44u || shovel_refill_contact_mode()) {
            float coverage = shovel_refill_contact_mode() ? spray.a : 1.0;
            return vec4(mix(p.texture_mix.rgb, instance_color.rgb, spray.rgb) * light,
                        clamp(coverage * p.opacity.z, 0.0, 1.0) * p.opacity.w);
        }
        vec3 pigment = burst ? mix(p.texture_mix.rgb, instance_color.rgb, spray.rgb) :
                               spray.rgb * instance_color.rgb + p.texture_mix.rgb;
        float alpha = clamp((spray.a * p.opacity.x - p.opacity.y) * p.opacity.z, 0.0, 1.0) * p.opacity.w;
        return vec4(pigment * light, alpha);
    }
    if (material.color_mode == 35u) {
        float shape = texture(albedo, particle_uv(p.primary_uv)).a;
        float noise = texture(secondary_map, particle_uv(p.secondary_uv)).a;
        float opacity = clamp((shape * noise - p.opacity.y) * p.opacity.z, 0.0, 1.0) * p.opacity.w;
        vec3 facing = cross(dFdy(light_position), dFdx(light_position));
        facing *= inversesqrt(max(dot(facing, facing), 1e-20));
        vec3 pigment = instance_color.rgb * world_irradiance(facing) * particle_light_scale();
        return vec4(pigment, opacity);
    }
    if (material.color_mode == 31u) {
        // The authored sparkle texture mirrors while the noise or pattern repeats.
        vec2 coords = particle_uv(p.primary_uv);
        vec2 mirrored = 1.0 - abs(mod(coords, 2.0) - 1.0);
        vec4 primary = textureGrad(albedo, mirrored, dFdx(coords), dFdy(coords));
        vec4 detail = texture(secondary_map, particle_uv(p.secondary_uv));
        vec3 pigment = mix(p.texture_mix.rgb, instance_color.rgb, primary.rgb - detail.rgb * p.texture_mix.w);
        vec3 n = cross(dFdy(light_position), dFdx(light_position));
        n *= inversesqrt(max(dot(n, n), 1e-20));
        if (n.y < 0.0) n = -n;
        vec3 rgb = max(pigment, vec3(0.0)) * world_irradiance(n) * particle_light_scale();
        float alpha = clamp(fma(primary.a - detail.a, p.opacity.x, -p.opacity.y) * p.opacity.z, 0.0, 1.0);
        return vec4(rgb, alpha * p.opacity.w);
    }
    vec3 pigment = instance_color.rgb;
    float coverage;
    if (material.color_mode == 22u) {
        vec2 mask_uv = uv - 0.5;
        float c = cos(p.texture_mix.y), s = sin(p.texture_mix.y);
        mask_uv = mat2(c, s, -s, c) * mask_uv + 0.5;
        vec4 mask = texture(mask_map, mask_uv * p.mask_uv.xy + p.mask_uv.zw);
        float mix_weight = clamp((mask.r - p.texture_mix.x) * 3.0, 0.0, 1.0);
        vec3 primary = texture(albedo, particle_uv(p.primary_uv)).rgb;
        vec3 secondary = texture(secondary_map, particle_uv(p.secondary_uv)).rgb;
        pigment *= mix(primary, secondary, mix_weight);
        coverage = clamp((mask.a - p.opacity.y) * p.opacity.x, 0.0, 1.0);
    } else if (material.color_mode == 23u) {
        vec2 noise = texture(albedo, particle_uv(p.primary_uv)).rg * 2.0 - 1.0;
        vec2 warped = particle_uv(p.secondary_uv) + noise * p.texture_mix.zw;
        coverage = fma(texture(secondary_map, warped).r, p.opacity.x, -p.opacity.y);
    } else {
        coverage = texture(albedo, particle_uv(p.primary_uv)).a;
    }
    return vec4(pigment, clamp(coverage * p.opacity.z, 0.0, 1.0) * p.opacity.w);
}
#endif

vec2 chimney_rotate(vec2 p, float angle) {
    float c = cos(angle), s = sin(angle);
    return vec2(c * p.x - s * p.y, s * p.x + c * p.y);
}

vec4 chimney_smoke_surface() {
    vec2 extent = vec2(textureSize(albedo, 0));
    float progress = instance_color.x;
    float age = instance_color.y;
    float seed = instance_color.z;
    vec2 centered = uv - 0.5;
    vec2 noise_uv = centered * 0.3 + vec2(0.5 + seed * 0.3, 0.5 - age * 0.001);
    noise_uv = 1.0 - abs(mod(noise_uv, 2.0) - 1.0);
    float noise = texture(albedo, (vec2(1.0) + noise_uv * 128.0) / extent).r;
    float phase = age * 0.034906585 + seed * 6.2831855;
    vec2 smoke_uv = chimney_rotate(centered, -phase) + 0.5;
    vec2 warped_uv = smoke_uv + vec2((2.0 * noise - 1.0) * 0.2);
    vec4 source = texture(albedo, (vec2(131.0, 1.0) + clamp(smoke_uv, 0.0, 1.0) * 128.0) / extent);
    float warped = texture(albedo, (vec2(131.0, 1.0) + clamp(warped_uv, 0.0, 1.0) * 128.0) / extent).a;
    float fade_out = progress <= 0.77 ? 0.4206349 * clamp((progress - 0.62) / 0.15, 0.0, 1.0) :
                     mix(0.4206349, 0.7936508, (progress - 0.77) / 0.23);
    float gain = progress <= 0.12 ? progress / 0.12 :
                 progress <= 0.77 ? mix(1.0, 1.8, (progress - 0.12) / 0.65) :
                 progress <= 0.88 ? mix(1.8, 2.0, (progress - 0.77) / 0.11) :
                                    mix(2.0, 3.0, (progress - 0.88) / 0.12);
    float opacity = clamp((warped * source.a - fade_out) * gain, 0.0, 1.0) * instance_color.w;
    float pigment = mix(0.2936508, 1.0, clamp((progress - 0.07) / 0.09, 0.0, 1.0));
    vec3 rgb = mix(vec3(0.333333, 0.27861, 0.1455), vec3(pigment), source.r);
    return vec4(rgb, opacity);
}

vec4 flame_silhouette(vec2 position, vec2 extent) {
    return texture(albedo, (vec2(1.0) + fract(position) * 128.0) / extent);
}

vec4 flame_surface(bool outdoor, bool campfire) {
    vec2 extent = vec2(textureSize(albedo, 0));
    vec2 scroll = uv * (campfire ? vec2(1.5, 1.25) : vec2(1.0, 0.8)) + vec2(0.0, instance_color.z);
    vec2 noise = texture(albedo, (vec2(131.0, 1.0) + fract(scroll) * 256.0) / extent).rg;
    vec2 warp = clamp((noise * 255.0 - 128.0) / 127.0, -1.0, 1.0) * 0.4424;
    vec2 displaced = uv + warp * flame_silhouette(uv, extent).b;
    vec4 shape = flame_silhouette(displaced, extent);
    float mask_y = campfire ? 12.0 : 12.0 * instance_color.y;
    float mask = flame_silhouette((uv + warp + vec2(0.0, mask_y)) * vec2(1.5, 0.75), extent).g;
    float mask_bias = outdoor ? 0.225 : mix(2.475, 2.47619, instance_color.y);
    float alpha = clamp(shape.a * clamp(mask + mask_bias, 0.0, 1.0), 0.0, 1.0) * 3.0;
    float erosion = outdoor ? 0.1825397 : 0.183;
    float ramp = shape.r - flame_silhouette(displaced + vec2(0.0, 3.0 * instance_color.x), extent).g * erosion;
    float column = outdoor ? ramp : abs(ramp);
    vec2 palette = vec2(389.0, 1.0) + clamp(vec2(column, outdoor ? 0.29 : 0.44) * 5.0, 0.5, 4.5);
    vec3 rgb = texture(albedo, palette / extent).rgb * 3.0;
    return vec4(rgb, alpha);
}

vec4 furnishing_steam_surface() {
    vec2 extent = vec2(textureSize(albedo, 0));
    uint packed = uint(instance_color.z);
    vec2 offset = vec2(uvec2(packed, packed >> 12) & 4095u) * (2.0 / 4095.0) - 1.0;
    float age = instance_color.y;
    vec2 noise_uv = fract((uv - 0.5) * (0.1 + age * 0.01) + 0.5 + offset - vec2(0.0, age * 0.002));
    float shape = texture(albedo, (vec2(1.0) + uv * 128.0) / extent).r;
    float noise = texture(albedo, (vec2(1.0) + noise_uv * 128.0) / extent).g;
    float progress = instance_color.x;
    float cutoff = mix(0.025, 0.25, clamp((progress - 0.25) / 0.75, 0.0, 1.0));
    float envelope = min(progress / 0.26, (1.0 - progress) / 0.31);
    float opacity = max(shape * noise - cutoff, 0.0) * min(envelope, 1.0) * 0.1 * instance_color.w;
    vec3 right = normalize(dFdx(light_position));
    vec3 up = normalize(-dFdy(light_position));
    vec3 normal = normalize(cross(right, up));
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
    const float one_over_pi = 0.318309886;
    float pigment = mix(1.0, 0.9365079, progress);
    return vec4(furnishing_particle_irradiance(normal, sight) * (pigment * one_over_pi), opacity);
}

float reaction_wind_opacity() {
    float age = instance_color.x;
    if (material.effect_control == 0.0) {
        vec2 extent = vec2(textureSize(albedo, 0));
        vec2 scroll = (uv - 0.5) * 0.5 + vec2(0.05 * age, 0.5);
        float silhouette = texture(albedo, (vec2(1.0) + uv * vec2(512.0, 256.0)) / extent).a;
        float mask = texture(albedo, (vec2(515.0, 1.0) + clamp(scroll, 0.0, 1.0) * 256.0) / extent).a;
        return silhouette * mask;
    }
    // The embedded windline's UVs start at the authored edge. Its opacity mask
    // sweeps along Y while the silhouette samples the independent fixed scale.
    vec2 shape_uv = uv * vec2(2.0, 0.8);
    vec2 mask_uv = uv * vec2(1.5, 0.7) + vec2(0.0, 0.5 - 0.06 * age);
    return texture(albedo, shape_uv).a * texture(albedo, mask_uv).a;
}

vec4 oops_star_surface() {
    ivec2 extent = textureSize(albedo, 0);
    int tile = int(instance_color.x);
    vec2 noise_uv = fract(uv + (vec2(tile % 3, tile / 3) - 1.0) / 3.0);
    float noise = texture(albedo, (1.0 + noise_uv * 128.0) / vec2(extent)).g;
    vec2 shape_uv = (uv - 0.5) * 2.0 + 0.5 + (2.0 * noise - 1.0) * 0.02;
    float center = texture(albedo, (1.0 + clamp(shape_uv, 0.0, 1.0) * 128.0) / vec2(extent)).r;
    float shift = instance_color.y;
    vec2 rim_uv = shape_uv + vec2(-0.1 - shift, -0.1 + shift);
    float rim = texture(albedo, (1.0 + clamp(rim_uv, 0.0, 1.0) * 128.0) / vec2(extent)).r * (1.0 - center);
    vec3 main_tint = texelFetch(albedo, ivec2(0, extent.y - 1), 0).rgb;
    vec3 rim_tint = texelFetch(albedo, ivec2(1, extent.y - 1), 0).rgb;
    float alpha = clamp((center + rim - 0.7) * instance_color.a, 0.0, 1.0) * instance_color.z;
    return vec4(center * main_tint + rim * rim_tint, alpha);
}

vec4 love_glow_surface() {
    vec2 extent = vec2(textureSize(albedo, 0));
    float curve_u = 0.5 + 255.0 * instance_color.x;
    vec4 pigment = texture(albedo, vec2(curve_u, 258.5) / extent);
    vec4 controls = texture(albedo, vec2(curve_u, 259.5) / extent);
    vec2 noise_uv = fract((uv - 0.5) * 0.25 + instance_color.yz);
    vec2 directions = texture(albedo, (1.0 + 256.0 * noise_uv) / extent).rg;
    directions = clamp((directions * 255.0 - 128.0) / 127.0, -1.0, 1.0);
    vec2 mask_uv = clamp(uv + directions * (controls.x / 8.0), 0.0, 1.0);
    vec4 mask = texture(albedo, (vec2(259.0, 1.0) + mask_uv * 128.0) / extent);
    float blend = mix(mask.r, 1.0 - mask.r, controls.y);
    float coverage = clamp((mask.a - controls.z) * controls.w * 16.0, 0.0, 1.0);
    return vec4(pigment.rgb * 5.0, blend * coverage * (pigment.a / 16.0) * instance_color.a);
}

#ifdef NATIVE_SCENE_WISP_FLAME
layout(set = 3, binding = 0) uniform sampler2D wisp_pattern;
layout(set = 3, binding = 1) uniform sampler2D wisp_gradation;

vec4 wisp_flame_surface() {
    float pattern = texture(wisp_pattern, uv + vec2(0.0, instance_color.w)).r;
    // The coordinates reach the clamped corner while retaining the authored LOD gradients.
    float gradation = texture(wisp_gradation, uv + vec2(1.0, 2.34)).r;
    vec4 sprite = texture(albedo, uv + vec2(pattern * gradation * 0.15, 0.0));
    return vec4(sprite.rgb * instance_color.rgb, sprite.a);
}
#endif

vec4 display_optical_contribution(vec3 density, float opacity) {
    // Fade in HDR before converting the light contribution for display-space blending.
    vec3 contribution = clamp(linear_to_display(density * opacity), 0.0, 1.0);
    float coverage = max(contribution.r, max(contribution.g, contribution.b));
    if (coverage <= 0.0)
        discard;
    return vec4(contribution / coverage, coverage);
}

float sleep_bubble_opacity() {
    vec2 extent = vec2(textureSize(albedo, 0));
    vec2 centered = uv - 0.5;
    vec2 noise_uv = fract(centered * 0.05 + 0.5 + vec2(-0.005, 0.005) * instance_color.x);
    float noise = texture(albedo, (1.0 + noise_uv * 128.0) / extent).a;
    float warp = material.effect_control;
    vec2 mask_uv;
    if (warp > 0.0) {
        mask_uv = centered * 1.5 + 0.5 + (2.0 * noise - 1.0) * vec2(warp, warp / 3.0);
    } else {
        uint cell = uint(instance_color.z);
        mask_uv = (uv + vec2(cell % 2u, cell / 2u)) * 0.5;
    }
    float mask = texture(albedo, (vec2(131.0, 1.0) + clamp(mask_uv, 0.0, 1.0) * (extent.x - 132.0)) / extent).a;
    return warp > 0.0 ? mask : mask * noise;
}
#endif

float intersection_fade() {
    float background = subpassLoad(scene_depth).r;
    bool near_surface = material.color_mode == 7u || material.color_mode == 8u || material.color_mode == 11u;
    float fade_range = material.fade_range;
#ifdef NATIVE_SCENE_MAPPED_PARTICLE
    if (fire_ignition_mode()) fade_range = particles.materials[uint(material.effect_control)].texture_mix.z;
#endif
    if (background >= 1.0 || depth_view.valid == 0u || fade_range == 0.0)
        return near_surface ? 0.0 : 1.0;
    float distance_behind;
    if (depth_view.orthographic_scale > 0.0) {
        distance_behind = (background - gl_FragCoord.z) * depth_view.orthographic_scale;
    } else {
        vec2 ndc = gl_FragCoord.xy * depth_view.inverse_extent * 2.0 - 1.0;
        float back_w = dot(depth_view.clip_to_world_w, vec4(ndc, background, 1.0));
        float particle_w = material.color_mode == 17u ?
            dot(depth_view.clip_to_world_w, vec4(ndc, gl_FragCoord.z, 1.0)) : gl_FragCoord.w;
        if (back_w <= 0.0 || particle_w <= 0.0)
            return near_surface ? 0.0 : 1.0;
        // The depth-biased vertex keeps the original clip W and supplies the biased depth as Z.
        distance_behind = 1.0 / back_w - 1.0 / particle_w;
    }
    if (material.color_mode == 7u && material.effect_control > 0.0)
        return distance_behind < material.effect_control ? clamp(distance_behind / fade_range, 0.0, 1.0) : 0.0;
    if (near_surface)
        return abs(distance_behind) < fade_range ? 1.0 : 0.0;
#ifdef NATIVE_SCENE_MAPPED_PARTICLE
    if (material.color_mode == 42u) {
        float range = particles.materials[uint(material.effect_control)].texture_mix.w;
        if (range > 0.0 && abs(distance_behind) >= range) return 0.0;
    }
#endif
    float fade_start = (material.color_mode == 2u || material.color_mode == 5u) ? material.effect_control : 0.0;
    return clamp((distance_behind - fade_start) / fade_range, 0.0, 1.0);
}

void main() {
#ifdef NATIVE_SCENE_HOUSE_ENTRANCE
    const vec4 properties = depth_view.entrance_controls;
    float alpha = properties.z * properties.w * depth_view.entrance_colors[0].a * intersection_fade();
    if (alpha <= 0.0)
        discard;

    vec3 day = mix(depth_view.entrance_colors[1].rgb, depth_view.entrance_colors[2].rgb, vertex_red);
    vec3 night = mix(depth_view.entrance_colors[3].rgb, depth_view.entrance_colors[4].rgb, vertex_red);
    vec3 base = mix(depth_view.entrance_colors[0].rgb, depth_view.entrance_fill_color.rgb, properties.x);
    vec3 rgb = mix(base, depth_view.dark_fog_color.rgb, fog_amount);
    rgb += mix(day, night, depth_view.fog_controls.y) * properties.y;

    // Park UBER's authored environment lobes are shared with the outdoor sky.
    float angle = dot(normalize(eye_ray), -depth_view.sun_direction.xyz);
    float angle_squared = angle * angle;
    float sun_lobe = (0.9 * angle_squared + 0.05038761) / pow(abs(angle + 1.9024999), 1.5);
    float color_lobe = 0.75 * (1.0 + angle_squared);
    float range = depth_view.scatter_range.x;
    float dist = clamp(view_depth - depth_view.scatter_range.y, 0.0, range);
    vec3 scatter = (depth_view.scatter_controls.x * depth_view.scatter_color.rgb * color_lobe +
                    depth_view.scatter_controls.y * sun_lobe) * depth_view.sun_color.rgb *
                   (dist * depth_view.scatter_controls.z);
    rgb += scatter * (clamp(dot(scatter, vec3(0.29891199, 0.35, 0.95)), 0.0, 1.0) / range);
    color = vec4(linear_to_display(rgb), alpha);
#else
#ifdef NATIVE_SCENE_MAPPED_PARTICLE
    vec4 particle = mapped_particle_surface();
    float particle_alpha = clamp(particle.a * intersection_fade(), 0.0, 1.0);
    if (fire_ignition_mode()) particle_alpha *= instance_color.a;
    if (particle_alpha <= material.alpha_reference) discard;
    if (leaf_particle_mode() || swimming_splash_mode() || material.color_mode == 31u || material.color_mode == 35u ||
        lit_field_sprite() || normal_mapped_particle() || shovel_refill_contact_mode() || fire_ignition_mode()) {
        color = vec4(fire_ignition_mode() ? linear_to_display(particle.rgb) : scene_display(particle.rgb), particle_alpha);
        return;
    }
    vec3 density = clamp(-log(max(1.0 - particle.rgb, vec3(exp(-5.0)))), 0.0, 5.0);
    color = vec4(linear_to_display(density), particle_alpha);
    return;
#endif
    if (material.color_mode == 20u) {
        float opacity = clamp(sleep_bubble_opacity() * instance_color.a, 0.0, 1.0) * intersection_fade();
        if (opacity <= material.alpha_reference) discard;
        float density = clamp(-log(max(1.0 - instance_color.y, 0.001)), 0.0, 5.0);
        color = vec4(linear_to_display(vec3(density)), opacity);
        return;
    }
#ifdef NATIVE_SCENE_WISP_FLAME
    if (material.color_mode == 21u) {
        vec4 flame = wisp_flame_surface();
        flame.a *= intersection_fade();
        if (flame.a <= material.alpha_reference) discard;
        color = display_optical_contribution(flame.rgb, flame.a);
        return;
    }
#endif
    if (material.color_mode == 19u) {
        vec4 glow = love_glow_surface();
        glow.a *= intersection_fade();
        if (glow.a <= material.alpha_reference) discard;
        color = display_optical_contribution(glow.rgb, glow.a);
        return;
    }
    if (material.color_mode == 17u) {
        vec4 star = oops_star_surface();
        float alpha = star.a * intersection_fade();
        if (alpha <= material.alpha_reference) discard;
        vec3 density = clamp(-log(max(1.0 - star.rgb, vec3(exp(-5.0)))), 0.0, 5.0);
        color = vec4(linear_to_display(density), alpha);
        return;
    }
    if (material.color_mode == 15u) {
        float alpha = reaction_wind_opacity() * vertex_coverage * instance_color.a * intersection_fade();
        if (alpha <= material.alpha_reference) discard;
        vec3 density = -log(vec3(0.15, 0.05, 0.05));
        vec3 display_density = linear_to_display(density);
        float peak = max(1.0, max(display_density.r, max(display_density.g, display_density.b)));
        color = vec4(display_density / peak, alpha);
        return;
    }
    if (material.color_mode == 14u) {
        vec4 steam = furnishing_steam_surface();
        steam.a *= intersection_fade();
        if (steam.a <= material.alpha_reference) discard;
        color = vec4(linear_to_display(steam.rgb), steam.a);
        return;
    }
    if (material.color_mode == 9u) {
        vec4 smoke = chimney_smoke_surface();
        vec3 right = normalize(dFdx(light_position));
        vec3 up = normalize(-dFdy(light_position));
        vec3 normal = normalize(cross(right, up) + right * (uv.x - 0.5) + up * (0.5 - uv.y));
        float alpha = smoke.a * intersection_fade();
        if (alpha <= material.alpha_reference) discard;
        if (material.lights.w != 0u) {
            vec3 sun = unpack_light_color(material.lights.x);
            vec3 direction = unpack_light_vector(material.lights.w) - 1.0;
            // This effect uses HDR sunlight and a diffuse floor on the rounded billboard.
            float incidence = max(dot(normal, direction), 0.2);
            vec3 indirect = mix(unpack_light_color(material.lights.z), unpack_light_color(material.lights.y),
                                0.5 + 0.5 * normal.y);
            smoke.rgb = scene_output(smoke.rgb * (indirect + sun * (incidence * material.effect_control)));
        }
        color = vec4(linear_to_display(smoke.rgb), alpha);
        return;
    }
    if (material.color_mode == 6u || material.color_mode == 25u || material.color_mode == 26u) {
        bool outdoor = material.color_mode != 6u;
        vec4 flame = flame_surface(outdoor, material.color_mode == 25u);
        float flicker = outdoor ? instance_color.w : 1.0 - 0.05 * (1.0 + cos(instance_color.w * 6.2831855));
        float alpha = clamp(flame.a * intersection_fade(), 0.0, 1.0) * flicker;
        if (outdoor) {
            vec3 normal = normalize(cross(dFdx(light_position), dFdy(light_position)));
            vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
            alpha *= smoothstep(0.5, 0.6, abs(dot(normal, sight)));
        }
        if (alpha <= material.alpha_reference)
            discard;
        color = vec4(linear_to_display(flame.rgb), alpha);
        return;
    }
    vec4 texel = texture(albedo, uv);
    if (material.color_mode == 38u) {
        // The stock billboard bends its lighting normal outward from the sprite center.
        vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
        vec2 radial = uv * 2.0 - 1.0;
        vec3 normal = normalize(sight + radial.x * normalize(dFdx(light_position)) +
                               radial.y * normalize(dFdy(light_position)));
        float alpha = clamp(texel.a * instance_color.a, 0.0, 1.0);
        if (alpha <= material.alpha_reference) discard;
        vec3 pigment = texel.rgb * texel.rgb * instance_color.rgb;
        vec3 light = material.lights.w == 0u ? vec3(1.0) : world_irradiance(normal) * particle_light_scale();
        color = vec4(scene_display(pigment * light), alpha);
        return;
    }
    vec4 surface = texel * instance_color;
    if (material.color_mode == 10u || material.color_mode == 11u) {
        float alpha = clamp(surface.a, 0.0, 1.0) * intersection_fade();
        if (alpha <= material.alpha_reference)
            discard;
        // The stock white base is neutral under multiplicative compositing.
        color = vec4(mix(vec3(1.0), clamp(surface.rgb, vec3(0.0), vec3(1.0)), alpha), 1.0);
        return;
    }
    vec3 display;
    float opacity = surface.a;
    if (material.color_mode == 1u || material.color_mode == 7u || material.color_mode == 12u || material.color_mode == 13u) {
        if (material.color_mode == 13u) {
            const uint packed = floatBitsToUint(material.effect_control);
            vec3 shadow = vec3(uvec3(packed, packed >> 10u, packed >> 20u) & 1023u) / 1023.0;
            vec2 normal_xy = clamp((texel.gb * 255.0 - 128.0) / 127.0, -1.0, 1.0);
            float normal_z = sqrt(max(0.0, 1.0 - dot(normal_xy, normal_xy)));
            // The stock camera-relative light has no horizontal component.
            vec2 up_uv = vec2(normalize(vec2(dFdx(uv.x), -dFdy(uv.x))).y,
                              normalize(vec2(-dFdx(uv.y), dFdy(uv.y))).y);
            float lighting = clamp(dot(up_uv, normal_xy) * 0.8944272 + normal_z * 0.4472136, 0.0, 1.0);
            surface.rgb = mix(shadow, instance_color.rgb, mix(texel.r, 1.0, lighting));
        } else if (material.color_mode != 7u && material.effect_control >= 0.0) {
            surface.rgb += material.effect_control * (vec3(1.0) - instance_color.rgb);
        }
        // Clamp the logarithmic optical density as in the particle fragment program.
        vec3 density = clamp(-log(max(vec3(1.0) - surface.rgb, vec3(exp(-5.0)))), 0.0, 5.0);
        if (material.color_mode == 12u) {
            float alpha = clamp(opacity, 0.0, 1.0) * intersection_fade();
            if (alpha <= material.alpha_reference)
                discard;
            color = display_optical_contribution(density, alpha);
            return;
        }
        display = linear_to_display(density);
    } else if (material.color_mode == 2u || material.color_mode == 5u || material.color_mode == 8u) {
        display = linear_to_display(surface.rgb);
    } else if (material.color_mode == 4u) {
        // The authored front glass adds cubic grazing opacity to its texture mask.
        vec3 view = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
        vec3 normal = cross(dFdy(light_position), dFdx(light_position));
        normal *= inversesqrt(max(dot(normal, normal), 1e-20));
        float grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
        opacity = instance_color.a * clamp(texel.a + max(grazing * grazing * grazing - material.effect_control, 0.0), 0.0, 1.0);
        display = light_surface(surface.rgb, light_position);
    } else {
        display = light_surface(surface.rgb, light_position);
    }
    float alpha = clamp(opacity, 0.0, 1.0) * intersection_fade();
    if (material.color_mode == 5u)
        alpha *= alpha;
    if (alpha <= material.alpha_reference)
        discard;
    color = vec4(display, alpha);
#endif
}
