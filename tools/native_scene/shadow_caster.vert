#version 450
#extension GL_GOOGLE_include_directive : require
#include "vertex_skinning.glsl"

#ifdef NATIVE_SCENE_MASK_ALPHA
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 1) out vec2 uv;
layout(location = 4) out float vertex_coverage;
#endif

void main() {
    vec3 world_position = vertex_world_position(local_vertex_position());
    gl_Position = project_world_position(world_position);
#ifdef NATIVE_SCENE_MASK_ALPHA
    uv = texcoord_coverage.xy;
    vertex_coverage = texcoord_coverage.z;
#endif
}
