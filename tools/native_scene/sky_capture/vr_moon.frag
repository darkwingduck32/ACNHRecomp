#version 450
#extension GL_GOOGLE_include_directive : require
#include "../display_color.glsl"
#include "park_sky.glsl"
#include "vr_moon_uniform.glsl"

layout(set = 0, binding = 1) uniform sampler2D albedo;
layout(set = 0, binding = 2) uniform sampler2D opacity;
layout(set = 0, binding = 3) uniform sampler2D emission;
layout(set = 0, binding = 4) uniform sampler2D phase_mask;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 ray;
layout(location = 2) in float view_depth;
layout(location = 0) out vec4 color;
layout(constant_id = 0) const bool linear_sky = false;

void main() {
    // Park_UBER_All park_uber/v06464 (aa6d37f1bfe3ad07).
    float alpha = (moon.material.y * moon.material.z) * texture(opacity, uv).r;
    if (alpha <= 0.0) discard;
    vec3 base = fma(texture(emission, uv).rgb * texture(phase_mask, uv).r,
                    vec3(moon.material.x), texture(albedo, uv).rgb);
    float cosine = -dot(normalize(ray), moon.light_direction.xyz);
    vec3 light = moon.lobes.rgb * moon.light.rgb;
    float depth = clamp(view_depth - moon.scatter.z, 0.0, moon.scatter.w);
    vec3 scattered = depth * moon.scatter.y * fma(moon.lobes.w * light, vec3(park_sky_rayleigh(cosine)),
                                                 (moon.scatter.x * light) * park_sky_mie(cosine));
    const vec3 luminance = vec3(.298911988735199, .5866109728813171, .11447799950838089);
    vec3 rgb = mix(base, moon.fill_color.rgb, moon.material.w) +
               (scattered / moon.scatter.w) * clamp(dot(scattered, luminance), 0.0, 1.0);
    color = vec4(linear_sky ? rgb : linear_to_display(rgb), alpha);
}
