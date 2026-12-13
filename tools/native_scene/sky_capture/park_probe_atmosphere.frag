#version 450
#extension GL_GOOGLE_include_directive : require
#include "park_sky.glsl"

layout(set = 0, binding = 1) uniform sampler2D atmosphere_atlas;
layout(set = 0, binding = 2, std140) uniform ParkProbeAtmosphereDraw {
    vec4 atmosphere;
    vec4 sun;
    vec4 tint;
    vec4 lookup;
    vec4 light;
    vec4 light_direction;
    vec4 lobes;
    vec4 exposure;
    vec4 transition;
    vec4 eye_gain;
    vec4 scatter_origin_radius;
    vec4 axes[3];
} sky;

layout(location = 0) in vec2 clip_xy;
layout(location = 0) out vec4 color;

void main() {
    vec3 face_ray = normalize(sky.axes[2].xyz +
                              clip_xy.x * sky.axes[0].xyz + clip_xy.y * sky.axes[1].xyz);
    vec3 world = sky.eye_gain.xyz + sky.scatter_origin_radius.w * face_ray;
    // The probe positions the dome at the cube eye and uses the evaluated model
    // origin for its scatter ray. The main-view lookup tilt is a separate path.
    vec3 ray = normalize(world - sky.scatter_origin_radius.xyz + vec3(0.0, sky.lookup.y, 0.0));
    vec2 angles = park_sky_angles(ray);
    vec2 uv = vec2((ray.z > 0.0 ? 0.5 : -0.5) * angles.x, angles.y) * park_sky_inv_pi;
    vec3 scatter = park_sky_scattered(texture(atmosphere_atlas, uv).rgb, ray, sky.sun.xyz,
                                      sky.tint.rgb, sky.atmosphere.yz);
    vec3 direct = park_sky_direct(normalize(world), sky.light_direction.xyz, sky.light.rgb,
                                 sky.lobes, sky.exposure.xyz);
    color = vec4(scatter * sky.eye_gain.w + direct, 1.0);
}
