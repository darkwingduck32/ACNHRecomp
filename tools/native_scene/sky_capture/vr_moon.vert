#version 450
#extension GL_GOOGLE_include_directive : require
#include "vr_moon_uniform.glsl"

layout(location = 0) in vec3 local_position;
layout(location = 1) in vec2 local_uv;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec3 ray;
layout(location = 2) out float view_depth;

void main() {
    vec4 local = vec4(local_position, 1.0);
    vec4 world = vec4(dot(moon.model[0], local), dot(moon.model[1], local), dot(moon.model[2], local), 1.0);
    gl_Position = vec4(dot(moon.camera[0], world), dot(moon.camera[1], world),
                       dot(moon.camera[2], world), dot(moon.camera[3], world));
    vec3 texture_uv = vec3(local_uv, 1.0);
    uv = vec2(dot(moon.uv[0].xyz, texture_uv), dot(moon.uv[1].xyz, texture_uv));
    ray = world.xyz - moon.eye.xyz;
    view_depth = gl_Position.w;
}
