#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_proc_grass.glsl"
#include "../terrain_material/procedural_grass.glsl"

invariant gl_Position;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in float pin;

layout(push_constant) uniform ProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec2 normal_uv;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 to_eye;

float transform_direction(vec3 direction, vec3 row) {
    return fma(direction.z, row.z, fma(direction.y, row.y, direction.x * row.x));
}

float transform_point(vec3 point, vec4 row) {
    return transform_direction(point, row.xyz) + row.w;
}

void main() {
    vec3 world = vec3(transform_point(position, draw.world_from_model[0]),
                      transform_point(position, draw.world_from_model[1]),
                      transform_point(position, draw.world_from_model[2]));
    world = bend_procedural_grass(world, position.y, pin, room.wave.xyz, room.gust.xyz, room.phase.xyz);

    vec2 projected = vec2(transform_point(world, room.projection[0]), transform_point(world, room.projection[1]));
    normal_uv = fma(projected, material.normal_uv.xy, material.normal_uv.zw);
    world_normal = normalize(vec3(transform_direction(normal, draw.world_from_model[0].xyz),
                                  transform_direction(normal, draw.world_from_model[1].xyz),
                                  transform_direction(normal, draw.world_from_model[2].xyz)));
    to_eye = draw.probe_eye.xyz - world;
    gl_Position = vec4(transform_point(world, draw.clip_from_world[0]), transform_point(world, draw.clip_from_world[1]),
                       transform_point(world, draw.clip_from_world[2]), transform_point(world, draw.clip_from_world[3]));
}
