#version 450

invariant gl_Position;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 authored_uv0;
layout(location = 4) in vec2 authored_uv1;

layout(push_constant) uniform ProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 world_tangent;
layout(location = 3) out vec3 world_bitangent;
layout(location = 4) out vec3 eye_to_vertex;
layout(location = 5) out vec3 world_position;
layout(location = 6) out vec2 secondary_uv;

float transform_row(vec3 point, vec4 row) {
    return fma(point.z, row.z, fma(point.y, row.y, point.x * row.x)) + row.w;
}

vec3 rotate_world(vec3 direction) {
    return vec3(transform_row(direction, vec4(draw.world_from_model[0].xyz, 0.0)),
                transform_row(direction, vec4(draw.world_from_model[1].xyz, 0.0)),
                transform_row(direction, vec4(draw.world_from_model[2].xyz, 0.0)));
}

vec3 normalize_basis(vec3 value) {
    return value * inversesqrt(fma(value.z, value.z, fma(value.y, value.y, value.x * value.x)));
}

void main() {
    world_position = vec3(transform_row(position, draw.world_from_model[0]),
                          transform_row(position, draw.world_from_model[1]),
                          transform_row(position, draw.world_from_model[2]));
    gl_Position = vec4(transform_row(world_position, draw.clip_from_world[0]),
                       transform_row(world_position, draw.clip_from_world[1]),
                       transform_row(world_position, draw.clip_from_world[2]),
                       transform_row(world_position, draw.clip_from_world[3]));
    uv = authored_uv0;
    secondary_uv = authored_uv1;
    world_normal = normalize_basis(rotate_world(normal));
    world_tangent = normalize_basis(rotate_world(tangent.xyz));
    vec3 bitangent = fma(world_normal.yzx, world_tangent.zxy, -(world_normal.zxy * world_tangent.yzx));
    world_bitangent = bitangent * tangent.w;
    eye_to_vertex = world_position - draw.probe_eye.xyz;
}
