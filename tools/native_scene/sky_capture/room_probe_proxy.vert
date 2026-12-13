#version 450

layout(location = 0) in vec3 position;
layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
} draw;

void main() {
    vec4 local = vec4(position, 1.0);
    vec4 world = vec4(dot(draw.world_from_model[0], local), dot(draw.world_from_model[1], local),
                     dot(draw.world_from_model[2], local), 1.0);
    gl_Position = vec4(dot(draw.clip_from_world[0], world), dot(draw.clip_from_world[1], world),
                       dot(draw.clip_from_world[2], world), dot(draw.clip_from_world[3], world));
}
