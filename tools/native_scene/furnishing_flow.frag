#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SOFT_DEPTH 1
#include "outdoor_lighting.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(set = 0, binding = 0) uniform sampler2D flow_atlas;
layout(location = 0) flat in vec4 flow;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 7) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * world_position);
    vec3 lateral = cross(vec3(0.0, 1.0, 0.0), sight);
    vec3 right = dot(lateral, lateral) > 1e-6 ? normalize(lateral) : vec3(1.0, 0.0, 0.0);
    vec3 up = cross(sight, right);
    vec3 surface = normalize(normal);
    vec2 sphere_uv = vec2(dot(surface, right), -dot(surface, up)) * 0.5 + 0.5;
    vec2 extent = vec2(textureSize(flow_atlas, 0));
    vec4 sphere = texture(flow_atlas, (vec2(1.0) + clamp(sphere_uv, 0.0, 1.0) * 128.0) / extent);
    float alpha = clamp(sphere.a * flow.w * vertex_coverage, 0.0, 1.0);
    if (alpha <= material.alpha_reference) discard;

    vec2 noise_uv = fract(uv + flow.xy + 0.5);
    vec2 noise = (texture(flow_atlas, (vec2(131.0, 1.0) + noise_uv * 256.0) / extent).rg * 255.0 - 128.0) / 127.0;
    float slope = sqrt(max(1.0 - dot(noise, noise), 0.0));
    vec3 shading_normal = normalize(surface * slope + normalize(tangent) * noise.x + normalize(bitangent) * noise.y);
    vec3 pigment = sphere.rgb * flow.z + vec3(0.0313681, 0.0464674, 0.047619);
    // Park's indoor particle lighting has a strong warm directional lobe as well as the room bounce.
    vec3 indoor_direction = vec3(0.771786, 0.635882, -0.000213);
    vec3 indoor_diffuse = mix(vec3(0.472261, 0.240366, 0.094452), vec3(1.116483, 1.18552, 1.168577),
                              0.5 + 0.5 * shading_normal.y);
    indoor_diffuse += vec3(20.0, 17.25115, 7.753453) * max(dot(shading_normal, indoor_direction), 0.0);
    vec3 irradiance = material.lights.w == 0u ? indoor_diffuse : world_irradiance(shading_normal);
    vec3 glint = vec3(3.9, 1.95, 0.78) * max(dot(shading_normal, sight), 0.0);
    color = vec4(linear_to_display(pigment * (irradiance + glint)), alpha);
}
