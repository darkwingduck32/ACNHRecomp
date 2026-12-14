#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(location = 3) in float opacity;

layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    vec4 probe_eye;
} draw;

layout(location = 0) out vec2 cliff_uv;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out vec3 eye_to_vertex;
layout(location = 3) out vec3 world_position;
layout(location = 4) out float vertex_opacity;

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
    // Both original sections bind identity UV0 SRT and forward authored vertex alpha.
    cliff_uv = uv;
    vertex_opacity = opacity;
}
