#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_grass_xlu.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec3 tint;

layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec2 base_uv;
layout(location = 1) out vec4 detail_and_authored_uv;
layout(location = 2) out vec3 world_normal;
layout(location = 3) out vec3 eye_to_vertex;
layout(location = 4) out vec3 world_position;
layout(location = 5) out vec3 vertex_tint;

void main() {
    vec4 p = vec4(position, 1.0);
    vec4 world = vec4(dot(draw.world_from_model[0], p), dot(draw.world_from_model[1], p),
                      dot(draw.world_from_model[2], p), 1.0);
    gl_Position = vec4(dot(draw.clip_from_world[0], world), dot(draw.clip_from_world[1], world),
                       dot(draw.clip_from_world[2], world), dot(draw.clip_from_world[3], world));
    world_position = world.xyz;
    eye_to_vertex = world.xyz - draw.probe_eye.xyz;
    world_normal = normalize(vec3(dot(draw.world_from_model[0].xyz, normal),
                                  dot(draw.world_from_model[1].xyz, normal),
                                  dot(draw.world_from_model[2].xyz, normal)));
    vec2 projected_uv = vec2(dot(room.grass_projection[0], world), dot(room.grass_projection[1], world));
    base_uv = fma(projected_uv, material.uv[0].xy, material.uv[0].zw);
    detail_and_authored_uv = vec4(fma(projected_uv, material.uv[1].xy, material.uv[1].zw),
                                 fma(uv, material.uv[2].xy, material.uv[2].zw));
    vertex_tint = tint;
}
