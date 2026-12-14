#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SOFT_DEPTH 1
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D impact_mask;
layout(location = 0) flat in vec4 particle;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_FURNISHING_RING
#include "furnishing_water_view.glsl"
layout(location = 3) in vec3 light_position;
layout(location = 4) in float vertex_coverage;

void main() {
    if (gl_FragCoord.z > texture(opaque_depth, gl_FragCoord.xy * view.impact.xy).r) discard;
    if (material.color_mode == 36u || material.color_mode == 37u) {
        vec4 mask = texture(impact_mask, uv + particle.xy);
        float alpha = clamp(mask.a * vertex_coverage * particle.w, 0.0, 1.0);
        if (alpha <= material.alpha_reference) discard;
        float height = material.color_mode == 36u ? mask.r * particle.z : particle.z;
        color = vec4(height, 0.0, 0.0, alpha);
        return;
    }
    vec2 extent = vec2(textureSize(impact_mask, 0));
    vec2 quadrant = 1.0 - abs(2.0 * uv - 1.0);
    if (material.color_mode == 29u || material.color_mode == 30u || material.color_mode == 33u) {
        bool noisy = material.color_mode != 29u;
        float ring = texture(impact_mask, quadrant).a;
        float detail = 1.0;
        if (noisy) {
            bool spray = material.color_mode == 33u;
            float angle = particle.x * 6.2831855;
            mat2 rotation = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
            vec2 scroll = spray ? vec2(0.0, particle.z * 0.08) : vec2(0.0);
            vec2 noise_uv = fract((rotation * (uv - 0.5) + scroll) * (spray ? 3.0 : 1.0) + particle.xy);
            ring = texture(impact_mask, (vec2(1.0) + quadrant * 128.0) / extent).r;
            detail = texture(impact_mask, (vec2(1.0) + noise_uv * 128.0) / extent).g;
        }
        vec3 sight = normalize(view.eye.xyz - view.eye.w * light_position);
        float fade = 1.0 - smoothstep(0.3, 0.92, abs(sight.y));
        float alpha = clamp(ring * detail * particle.w, 0.0, 1.0) * fade;
        if (alpha <= material.alpha_reference) discard;
        color = vec4(ring, 0.0, 0.0, alpha);
        return;
    }
    uint seed = uint(particle.z);
    vec2 offset = vec2(uvec2(seed, seed >> 12) & 4095u) * (2.0 / 4095.0) - 1.0;
    vec2 moving_uv = fract((uv - 0.5) * particle.xy + offset);
    float ring = texture(impact_mask, (vec2(1.0) + quadrant * 128.0) / extent).r;
    float noise = texture(impact_mask, (vec2(1.0) + moving_uv * 128.0) / extent).g;
    float alpha = ring * noise;
    if (alpha <= material.alpha_reference) discard;
    color = vec4(alpha * particle.w, 0.0, 0.0, alpha);
}
#else
#include "house_capture/soft_depth_view.glsl"
#include "furnishing_particle_lighting.glsl"

layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 7) in float vertex_coverage;

vec3 unpack_pigment(float value) {
    uint bits = uint(value);
    return vec3(uvec3(bits, bits >> 8, bits >> 16) & 255u) / 255.0;
}

void main() {
    float mask = texture(impact_mask, uv).a;
    float alpha = clamp((mask * vertex_coverage - particle.z) * particle.w, 0.0, 1.0);
    if (alpha <= material.alpha_reference) discard;
    vec3 pigment = mix(unpack_pigment(particle.y), unpack_pigment(particle.x), mask);
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * world_position);
    color = vec4(linear_to_display(pigment * furnishing_particle_irradiance(normalize(normal), sight)), alpha);
}
#endif
