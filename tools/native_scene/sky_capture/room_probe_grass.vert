#version 450
#extension GL_GOOGLE_include_directive : require

#include "room_probe_grass_material.glsl"

invariant gl_Position;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

layout(push_constant) uniform ProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec4 grass_uv;
layout(location = 2) out vec3 world_normal;
layout(location = 5) out vec3 to_eye;

float transform_row(vec3 value, vec3 row) {
    return fma(value.z, row.z, fma(value.y, row.y, value.x * row.x));
}

float transform_point(vec3 point, vec4 row) {
    return transform_row(point, row.xyz) + row.w;
}

void main() {
    vec3 world = vec3(transform_point(position, draw.world_from_model[0]),
                      transform_point(position, draw.world_from_model[1]),
                      transform_point(position, draw.world_from_model[2]));
    vec2 projected_uv = vec2(transform_point(world, room.grass_projection[0]),
                             transform_point(world, room.grass_projection[1]));
    grass_uv = vec4(fma(projected_uv, material.uv0.xy, material.uv0.zw),
                    fma(projected_uv, material.uv1.xy, material.uv1.zw));
    vec3 basis = vec3(transform_row(normal, draw.world_from_model[0].xyz),
                      transform_row(normal, draw.world_from_model[1].xyz),
                      transform_row(normal, draw.world_from_model[2].xyz));
    world_normal = basis * inversesqrt(fma(basis.z, basis.z, fma(basis.y, basis.y, basis.x * basis.x)));
    to_eye = draw.probe_eye.xyz - world;
    gl_Position = vec4(transform_point(world, draw.clip_from_world[0]),
                       transform_point(world, draw.clip_from_world[1]),
                       transform_point(world, draw.clip_from_world[2]),
                       transform_point(world, draw.clip_from_world[3]));
}
