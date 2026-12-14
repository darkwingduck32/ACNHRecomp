#version 450

invariant gl_Position;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 authored_uv;

layout(push_constant) uniform ProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec2 uv;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 world_tangent;
layout(location = 3) out vec3 world_bitangent;
layout(location = 4) out vec4 eye_to_vertex_and_world_z;

vec3 rotate_world(vec3 direction) {
    return vec3(dot(draw.world_from_model[0].xyz, direction), dot(draw.world_from_model[1].xyz, direction),
                dot(draw.world_from_model[2].xyz, direction));
}

void main() {
    vec4 local = vec4(position, 1);
    vec4 world = vec4(dot(draw.world_from_model[0], local), dot(draw.world_from_model[1], local),
                      dot(draw.world_from_model[2], local), 1.0);
    gl_Position = vec4(dot(draw.clip_from_world[0], world), dot(draw.clip_from_world[1], world),
                       dot(draw.clip_from_world[2], world), dot(draw.clip_from_world[3], world));
    uv = authored_uv;
    world_normal = normalize(rotate_world(normal));
    world_tangent = normalize(rotate_world(tangent.xyz));
    world_bitangent = cross(world_normal, world_tangent) * tangent.w;
    eye_to_vertex_and_world_z = vec4(world.xyz - draw.probe_eye.xyz, world.z);
}
