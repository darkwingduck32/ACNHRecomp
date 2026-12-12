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

void main() {
    if (gl_FragCoord.z > texture(opaque_depth, gl_FragCoord.xy * view.impact.xy).r) discard;
    vec2 extent = vec2(textureSize(impact_mask, 0));
    vec2 quadrant = 1.0 - abs(2.0 * uv - 1.0);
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
