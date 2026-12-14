#version 450

invariant gl_Position;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 authored_uv;
#ifdef ROOM_PROBE_WALL
layout(location = 4) in vec4 authored_color;
layout(location = 6) out vec4 vertex_color;
#endif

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

float transform_row(vec3 point, vec4 row) {
    return fma(point.z, row.z, fma(point.y, row.y, point.x * row.x)) + row.w;
}

vec3 rotate_world(vec3 direction) {
    return vec3(transform_row(direction, vec4(draw.world_from_model[0].xyz, 0.0)),
                transform_row(direction, vec4(draw.world_from_model[1].xyz, 0.0)),
                transform_row(direction, vec4(draw.world_from_model[2].xyz, 0.0)));
}

void main() {
    world_position = vec3(transform_row(position, draw.world_from_model[0]),
                          transform_row(position, draw.world_from_model[1]),
                          transform_row(position, draw.world_from_model[2]));
    gl_Position = vec4(transform_row(world_position, draw.clip_from_world[0]),
                       transform_row(world_position, draw.clip_from_world[1]),
                       transform_row(world_position, draw.clip_from_world[2]),
                       transform_row(world_position, draw.clip_from_world[3]));
    uv = authored_uv;
    world_normal = normalize(rotate_world(normal));
    world_tangent = normalize(rotate_world(tangent.xyz));
    world_bitangent = cross(world_normal, world_tangent) * tangent.w;
    eye_to_vertex = world_position - draw.probe_eye.xyz;
#ifdef ROOM_PROBE_WALL
    vertex_color = authored_color;
#endif
}
