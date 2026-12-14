#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_vertex.glsl"

layout(location = 4) in vec4 color;
layout(location = 0) flat out vec4 instance_color;
#ifdef NATIVE_SCENE_STANDALONE_DRUM
layout(location = 3) out vec3 light_position;
#endif

void main() {
    vec3 world_position = vertex_world_position(vec4(position, 1.0));
#ifdef NATIVE_SCENE_STANDALONE_DRUM
    light_position = world_position;
#endif
    gl_Position = project_world_position(world_position);
    instance_color = color;
}
