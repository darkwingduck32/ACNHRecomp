#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_soil_road.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec4 terrain_uv;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 eye_to_vertex;
layout(location = 3) out vec3 world_position;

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
    // The stock field writer projects unbent world position before applying two Maya SRTs.
    vec3 uv = vec3(dot(room.grass_projection[0], world), dot(room.grass_projection[1], world), 1.0);
    terrain_uv = vec4(dot(material.uv_rows[0].xyz, uv), dot(material.uv_rows[1].xyz, uv),
                      dot(material.uv_rows[2].xyz, uv), dot(material.uv_rows[3].xyz, uv));
}
