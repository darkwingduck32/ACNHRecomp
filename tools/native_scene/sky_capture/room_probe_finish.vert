#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_finish_material.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 uv0;
layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
} draw;

layout(location = 0) out vec2 surface_uv;
layout(location = 1) out vec3 world_position;
layout(location = 3) out vec3 surface_tangent;
layout(location = 4) out vec3 surface_bitangent;
layout(location = 5) out vec3 surface_normal;
layout(location = 7) out vec2 ao_uv;

vec3 transform_world(vec3 local, float w) {
    vec4 point = vec4(local, w);
    return vec3(dot(draw.world_from_model[0], point), dot(draw.world_from_model[1], point),
                dot(draw.world_from_model[2], point));
}

void main() {
    world_position = transform_world(position, 1.0);
    vec4 world = vec4(world_position, 1.0);
    gl_Position = vec4(dot(draw.clip_from_world[0], world), dot(draw.clip_from_world[1], world),
                       dot(draw.clip_from_world[2], world), dot(draw.clip_from_world[3], world));
    surface_tangent = normalize(transform_world(tangent.xyz, 0.0));
    surface_normal = normalize(transform_world(normal, 0.0));
    surface_bitangent = cross(surface_normal, surface_tangent) * tangent.w;
    surface_uv = room_probe_uv(uv0, authored.base_transform, authored.base_ao_translation.xy);
    ao_uv = room_probe_uv(uv0, authored.ao_transform, authored.base_ao_translation.zw);
}
