#version 450
#extension GL_GOOGLE_include_directive : require
#include "../display_color.glsl"
#include "park_cloud.glsl"
#include "park_cloud_uniform.glsl"

layout(set = 0, binding = 1) uniform sampler2D indirect_map;
layout(set = 0, binding = 2) uniform sampler2D cumulus_seed;
layout(set = 0, binding = 3) uniform sampler2D common_seed;
layout(set = 0, binding = 4) uniform sampler2D cloud_seed;

layout(location = 0) in vec2 cloud_uv;
layout(location = 1) in vec2 cumulus_uv;
layout(location = 2) in vec2 horizon_uv;
layout(location = 3) in vec3 world_position;
layout(location = 4) in float coverage;
layout(location = 0) out vec4 color;
layout(constant_id = 0) const bool linear_sky = false;

void main() {
    float distortion = texture(indirect_map, cumulus_uv).r - 0.5;
    vec2 moving_cloud_uv = fma(vec2(distortion) * cloud.indirect_alpha.xy, vec2(2.0), cloud_uv);
    vec2 cumulus = texture(cumulus_seed, cumulus_uv).ra;
    vec2 horizon_cloud = texture(common_seed, horizon_uv).ra;
    vec2 ordinary = texture(cloud_seed, moving_cloud_uv).ra;
    vec3 thresholds = vec3(cloud.coverage_thresholds.yw, -cloud.common_coverage.w);
    vec3 strengths = vec3(cloud.coverage_thresholds.xz, cloud.common_coverage.z);
    vec3 opacity = clamp((vec3(ordinary.y * coverage, cumulus.y * coverage, horizon_cloud.y) - thresholds)
                         * strengths, 0.0, 1.0);
    float background_opacity = clamp(fma(opacity.z, -opacity.y, opacity.z + opacity.y), 0.0, 1.0);
    float alpha = clamp(fma(background_opacity, -opacity.x, background_opacity + opacity.x), 0.0, 1.0);
    if (alpha <= cloud.indirect_alpha.w) discard;

    vec3 ray = normalize(world_position - cloud.eye.xyz);
    float edge = pow(clamp(dot(ray, cloud.edge_direction.xyz), 0.0, 1.0), cloud.edge_controls.z);
    vec3 edge_light = edge * cloud.edge_tint.rgb;
    vec2 shift = cloud.common_coverage.y * vec2(-cloud.sun_shift.x, cloud.sun_shift.z);
    float cumulus_shadow = clamp(cumulus.x - texture(cumulus_seed, cumulus_uv + shift).b, 0.0, 1.0)
                           * cloud.common_coverage.x;
    float ordinary_shadow = clamp(ordinary.x - texture(cloud_seed, moving_cloud_uv + shift).g, 0.0, 1.0)
                            * cloud.common_coverage.x;
    vec3 distant = max(vec3(0.0), (horizon_cloud.y * cloud.common_coverage.z) *
                       fma(vec3(horizon_cloud.x), cloud.common_tint.rgb, vec3(cloud.common_coverage.w)));
    vec3 puffy = cumulus.x * (edge_light * cloud.edge_controls.w * (1.0 - cumulus.x) +
                             fma(vec3(cumulus_shadow), cloud.cloud_light.rgb, cloud.cloud_dark.rgb));
    puffy = mix(puffy * cloud.cumulus_mix.rgb, cloud.cumulus_mix.rgb, cloud.cumulus_mix.w);
    vec3 base = mix(opacity.z * distant, puffy, opacity.y);
    vec3 front = ordinary.x * fma(vec3(ordinary_shadow), cloud.cloud_light.rgb, cloud.cloud_dark.rgb) +
                 (1.0 - ordinary.x) * edge_light * cloud.edge_controls.y;
    vec3 rgb = mix(base, front, opacity.x) / alpha +
               park_cloud_scatter(ray, cloud.light_direction.xyz, cloud.light.rgb,
                                  cloud.scatter_color, cloud.scatter_exposure.xyz);
    rgb = max(rgb, vec3(0.0));
    color = vec4(linear_sky ? rgb : linear_to_display(rgb), alpha);
}
