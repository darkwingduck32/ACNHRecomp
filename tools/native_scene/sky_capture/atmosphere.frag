#version 450
#extension GL_GOOGLE_include_directive : require
#include "../display_color.glsl"
#include "park_sky.glsl"

layout(set = 0, binding = 1) uniform sampler2D atmosphere_atlas;
layout(set = 0, binding = 2, std140) uniform AtmosphereDraw {
    vec4 inverse_projection[4];
    vec4 atmosphere;
    vec4 sun;
    vec4 tint;
    vec4 lookup;
    vec4 light;
    vec4 light_direction;
    vec4 lobes;
    vec4 exposure;
    vec4 transition;
} sky;
layout(location = 0) in vec2 clip_xy;
layout(location = 0) out vec4 color;
layout(constant_id = 0) const bool linear_sky = false;

void main() {
    vec4 clip_near = vec4(clip_xy, 0.0, 1.0);
    vec4 clip_far = vec4(clip_xy, 1.0, 1.0);
    vec4 a = vec4(dot(sky.inverse_projection[0], clip_near), dot(sky.inverse_projection[1], clip_near),
                  dot(sky.inverse_projection[2], clip_near), dot(sky.inverse_projection[3], clip_near));
    vec4 b = vec4(dot(sky.inverse_projection[0], clip_far), dot(sky.inverse_projection[1], clip_far),
                  dot(sky.inverse_projection[2], clip_far), dot(sky.inverse_projection[3], clip_far));
    vec3 ray = normalize(b.xyz * a.w - a.xyz * b.w);

    // ParkVR's sphere is centered on the current perspective eye for the wider camera.
    // Its authored radius is 2000 and the evaluated model scale is 0.3.
    vec3 relative = ray * 600.0;
    relative.y += sky.lookup.y;
    float sine = sin(sky.lookup.x), cosine = cos(sky.lookup.x);
    vec3 view_ray = normalize(vec3(relative.x, fma(cosine, relative.y, sine * relative.z),
                                              fma(-sine, relative.y, cosine * relative.z)));
    vec2 angles = park_sky_angles(view_ray);
    float azimuth = angles.x * park_sky_inv_pi * .5;
    vec2 uv = vec2(view_ray.z > 0.0 ? azimuth : -azimuth, angles.y * park_sky_inv_pi);
    vec3 scatter = park_sky_scattered(texture(atmosphere_atlas, uv).rgb, view_ray, sky.sun.xyz,
                                      sky.tint.rgb, sky.atmosphere.yz);
    vec3 direct = park_sky_direct(view_ray, sky.light_direction.xyz, sky.light.rgb, sky.lobes, sky.exposure.xyz);
    vec3 radiance = scatter * (1.0 - sky.transition.x) + direct;
    color = vec4(linear_sky ? radiance : linear_to_display(radiance), 1.0);
}
