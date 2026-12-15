#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SOFT_DEPTH 1
#include "outdoor_lighting.glsl"
#include "house_capture/soft_depth_view.glsl"
#include "furnishing_particle_lighting.glsl"
#include "fountain_jet.glsl"

layout(set = 0, binding = 0) uniform sampler2D flow_atlas;
layout(location = 0) flat in vec4 flow;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 7) in float vertex_coverage;
layout(location = 0) out vec4 color;

vec3 fountain_sky_scatter(vec3 sight) {
    if (material.lights.w == 0u) return vec3(0.0);
    vec3 sunlight_direction = unpack_light_vector(material.lights.w) - 1.0;
    float cosine = dot(sight, sunlight_direction);
    return legacy_light_color(material.lights.y, false) * (0.75 * (1.0 + cosine * cosine));
}

void main() {
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * world_position);
    vec3 lateral = cross(vec3(0.0, 1.0, 0.0), sight);
    vec3 right = dot(lateral, lateral) > 1e-6 ? normalize(lateral) : vec3(1.0, 0.0, 0.0);
    vec3 up = cross(sight, right);
    vec3 surface = normalize(normal);
    if (material.color_mode == 27u || material.color_mode == 28u || material.color_mode == 31u) {
        bool sheet = material.color_mode != 27u;
        float mask = fountain_water_mask(flow_atlas, uv, flow.xy);
        vec3 reflected = reflect(-sight, surface);
        vec3 view_reflection = vec3(dot(reflected, right), dot(reflected, up), dot(reflected, sight));
        float sphere_scale = 0.5 / max(length(view_reflection + vec3(0.0, 0.0, 1.0)), 0.001);
        vec2 sphere_uv = 0.5 + vec2(view_reflection.x, -view_reflection.y) * sphere_scale;
        float warp = material.color_mode == 31u ? 1.132 : sheet ? 0.403 : 0.36971;
        sphere_uv += vec2(2.0 * mask * warp);
        vec4 sphere = fountain_atlas_sample(flow_atlas, sphere_uv, 132.0 + fountain_detail_size(flow_atlas), 128.0);
        float alpha = clamp(flow.w * clamp((mask + sphere.a) * vertex_coverage - flow.z, 0.0, 1.0), 0.0, 1.0);
        alpha *= smoothstep(0.1, sheet ? 0.6 : 1.1, abs(dot(surface, sight)));
        if (alpha <= material.alpha_reference) discard;
        vec3 lit = sphere.rgb * furnishing_particle_irradiance(surface, sight) + fountain_sky_scatter(sight);
        color = vec4(linear_to_display(lit), alpha);
        return;
    }
    vec2 sphere_uv = vec2(dot(surface, right), -dot(surface, up)) * 0.5 + 0.5;
    bool column = material.color_mode == 32u;
    if (column) sphere_uv.x = fract((sphere_uv.x - 0.5) * 6.0 + 0.5);
    vec2 extent = vec2(textureSize(flow_atlas, 0));
    vec4 sphere = texture(flow_atlas, (vec2(1.0) + clamp(sphere_uv, 0.0, 1.0) * 128.0) / extent);
    float mask = 1.0;
    float gain = column ? 3.0 : flow.z;
    if (material.color_mode == 16u) {
        // The BC4 gradation uses mirror-clamp addressing in the authored particle program.
        vec2 phase_uv = vec2(1.0 - uv.x, 1.0 - uv.y + flow.z * 0.18 - 0.75);
        mask = texture(flow_atlas, (vec2(1.0, 131.0) + min(abs(phase_uv), 1.0) * 64.0) / extent).r;
        gain = 1.0;
    }
    float alpha = clamp(sphere.a * flow.w * vertex_coverage * mask, 0.0, 1.0);
    if (alpha <= material.alpha_reference) discard;

    vec2 noise_uv = fract(uv + flow.xy + 0.5);
    vec2 noise = (texture(flow_atlas, (vec2(131.0, 1.0) + noise_uv * 256.0) / extent).rg * 255.0 - 128.0) / 127.0;
    float slope = sqrt(max(1.0 - dot(noise, noise), 0.0));
    vec3 shading_normal = normalize(surface * slope + normalize(tangent) * noise.x + normalize(bitangent) * noise.y);
    vec3 pigment = sphere.rgb * gain + vec3(0.0313681, 0.0464674, 0.047619);
    vec3 lit = pigment * furnishing_particle_irradiance(shading_normal, sight);
    if (column) lit += fountain_sky_scatter(sight);
    color = vec4(linear_to_display(lit), alpha);
}
