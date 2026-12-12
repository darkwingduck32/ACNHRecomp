#version 450
#extension GL_GOOGLE_include_directive : require
#include "vertex_skinning.glsl"

void main() {
    gl_Position = project_world_position(vertex_world_position(local_vertex_position()));
}
